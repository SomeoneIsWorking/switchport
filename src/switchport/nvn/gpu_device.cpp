#include "switchport/nvn/gpu_device.h"

#include <lucent/log.h>

#include <vulkan/vk_enum_string_helper.h>

#include <algorithm>
#include <array>
#include <format>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace switchport::nvn {

namespace {

constexpr std::array kDeviceExtensions = {
    VK_EXT_SHADER_OBJECT_EXTENSION_NAME,
    VK_EXT_DESCRIPTOR_BUFFER_EXTENSION_NAME,
    VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME,
    VK_EXT_ROBUSTNESS_2_EXTENSION_NAME,
    VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME,
    VK_EXT_DEPTH_CLIP_ENABLE_EXTENSION_NAME,
    VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME,
    VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME,
    VK_EXT_PRIMITIVE_TOPOLOGY_LIST_RESTART_EXTENSION_NAME,
    VK_EXT_INDEX_TYPE_UINT8_EXTENSION_NAME,
    VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME,
    VK_KHR_SWAPCHAIN_EXTENSION_NAME,
};

/// The optional features asked for, as one chain.
struct FeatureChain {
    VkPhysicalDeviceFeatures2 base{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &vulkan11, .features = {}};
    VkPhysicalDeviceVulkan11Features vulkan11{};
    VkPhysicalDeviceVulkan12Features vulkan12{};
    VkPhysicalDeviceVulkan13Features vulkan13{};
    VkPhysicalDeviceShaderObjectFeaturesEXT shader_object{};
    VkPhysicalDeviceDescriptorBufferFeaturesEXT descriptor_buffer{};
    VkPhysicalDeviceRobustness2FeaturesEXT robustness{};
    VkPhysicalDeviceDepthClipControlFeaturesEXT depth_clip_control{};
    VkPhysicalDeviceDepthClipEnableFeaturesEXT depth_clip_enable{};
    VkPhysicalDeviceCustomBorderColorFeaturesEXT border_color{};
    VkPhysicalDeviceProvokingVertexFeaturesEXT provoking_vertex{};
    VkPhysicalDevicePrimitiveTopologyListRestartFeaturesEXT list_restart{};
    VkPhysicalDeviceIndexTypeUint8FeaturesEXT small_indices{};
    VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT divisors{};

    FeatureChain() {
        void** tail = &base.pNext;
        const auto link = [&tail](auto& structure, VkStructureType type) {
            structure.sType = type;
            *tail = &structure;
            tail = &structure.pNext;
        };
        link(vulkan11, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES);
        link(vulkan12, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
        link(vulkan13, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES);
        link(shader_object, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_OBJECT_FEATURES_EXT);
        link(descriptor_buffer, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_FEATURES_EXT);
        link(robustness, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT);
        link(depth_clip_control, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_CONTROL_FEATURES_EXT);
        link(depth_clip_enable, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_ENABLE_FEATURES_EXT);
        link(border_color, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT);
        link(provoking_vertex, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROVOKING_VERTEX_FEATURES_EXT);
        link(list_restart, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRIMITIVE_TOPOLOGY_LIST_RESTART_FEATURES_EXT);
        link(divisors, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT);
        link(small_indices, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_INDEX_TYPE_UINT8_FEATURES_EXT);
    }
    FeatureChain(const FeatureChain&) = delete;
    FeatureChain& operator=(const FeatureChain&) = delete;
};

bool has_extensions(VkPhysicalDevice device) {
    std::uint32_t count = 0;
    vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> found(count);
    vkEnumerateDeviceExtensionProperties(device, nullptr, &count, found.data());
    bool complete = true;
    for (const std::string_view name : kDeviceExtensions) {
        if (std::ranges::none_of(found, [name](const VkExtensionProperties& extension) { return name == extension.extensionName; })) {
            VkPhysicalDeviceProperties properties;
            vkGetPhysicalDeviceProperties(device, &properties);
            lucent::info("gpu", "{} lacks {}", properties.deviceName, name);
            complete = false;
        }
    }
    return complete;
}

int preference(VkPhysicalDeviceType type) {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
        return 3;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
        return 2;
    default:
        return 1;
    }
}

} // namespace

void check(VkResult result, const char* what) {
    if (result < 0) {
        throw std::runtime_error(std::format("{}: {}", what, string_VkResult(result)));
    }
}

GpuDevice::GpuDevice(std::span<const char* const> instance_extensions) {
    check(volkInitialize(), "find the Vulkan driver");
    create_instance(instance_extensions);
    pick_physical_device();
    create_device();
    create_allocator();
}

GpuDevice::~GpuDevice() {
    vmaDestroyAllocator(allocator_);
    vkDestroyDevice(device_, nullptr);
    vkDestroyInstance(instance_, nullptr);
}

void GpuDevice::create_instance(std::span<const char* const> extensions) {
    const VkApplicationInfo application{.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                                        .pNext = nullptr,
                                        .pApplicationName = "switchport",
                                        .applicationVersion = 1,
                                        .pEngineName = "switchport",
                                        .engineVersion = 1,
                                        .apiVersion = VK_API_VERSION_1_3};
    const VkInstanceCreateInfo info{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                                    .pNext = nullptr,
                                    .flags = 0,
                                    .pApplicationInfo = &application,
                                    .enabledLayerCount = 0,
                                    .ppEnabledLayerNames = nullptr,
                                    .enabledExtensionCount = static_cast<std::uint32_t>(extensions.size()),
                                    .ppEnabledExtensionNames = extensions.data()};
    check(vkCreateInstance(&info, nullptr, &instance_), "create the Vulkan instance");
    volkLoadInstanceOnly(instance_);
}

void GpuDevice::pick_physical_device() {
    std::uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance_, &count, nullptr);
    std::vector<VkPhysicalDevice> devices(count);
    vkEnumeratePhysicalDevices(instance_, &count, devices.data());
    int best = 0;
    for (VkPhysicalDevice device : devices) {
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(device, &properties);
        if (preference(properties.deviceType) > best && properties.apiVersion >= VK_API_VERSION_1_3 && has_extensions(device)) {
            best = preference(properties.deviceType);
            physical_ = device;
        }
    }
    if (physical_ == VK_NULL_HANDLE) {
        throw std::runtime_error("no graphics card with a driver new enough was found: update the graphics driver");
    }
    VkPhysicalDeviceExternalMemoryHostPropertiesEXT host{};
    host.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT;
    descriptor_.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_PROPERTIES_EXT;
    descriptor_.pNext = &host;
    VkPhysicalDeviceVulkan11Properties vulkan11{};
    vulkan11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES;
    vulkan11.pNext = &descriptor_;
    VkPhysicalDeviceProperties2 properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties.pNext = &vulkan11;
    vkGetPhysicalDeviceProperties2(physical_, &properties);
    descriptor_.pNext = nullptr;
    limits_ = properties.properties.limits;
    subgroup_size_ = vulkan11.subgroupSize;
    host_import_alignment_ = host.minImportedHostPointerAlignment;
    lucent::info("gpu", "{}", properties.properties.deviceName);

    std::uint32_t families = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &families, nullptr);
    std::vector<VkQueueFamilyProperties> family(families);
    vkGetPhysicalDeviceQueueFamilyProperties(physical_, &families, family.data());
    constexpr VkQueueFlags kWanted = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    const auto found = std::ranges::find_if(family, [](const VkQueueFamilyProperties& each) { return (each.queueFlags & kWanted) == kWanted; });
    if (found == family.end()) {
        throw std::runtime_error("the graphics card has no queue that draws and computes");
    }
    queue_family_ = static_cast<std::uint32_t>(found - family.begin());
}

void GpuDevice::create_device() {
    // Everything these structures name is wanted wherever the driver has it.
    FeatureChain features;
    vkGetPhysicalDeviceFeatures2(physical_, &features.base);
    if (features.shader_object.shaderObject == VK_FALSE || features.descriptor_buffer.descriptorBuffer == VK_FALSE ||
        features.robustness.nullDescriptor == VK_FALSE) {
        throw std::runtime_error("the graphics driver lacks shader objects, descriptor buffers or null descriptors: update it");
    }
    features.base.features.robustBufferAccess = VK_TRUE;
    features.descriptor_buffer.descriptorBufferCaptureReplay = VK_FALSE;
    features.vulkan12.bufferDeviceAddressCaptureReplay = VK_FALSE;
    features.vulkan12.bufferDeviceAddressMultiDevice = VK_FALSE;

    const float priority = 1;
    const VkDeviceQueueCreateInfo queue{.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                        .pNext = nullptr,
                                        .flags = 0,
                                        .queueFamilyIndex = queue_family_,
                                        .queueCount = 1,
                                        .pQueuePriorities = &priority};
    const VkDeviceCreateInfo info{.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                                  .pNext = &features.base,
                                  .flags = 0,
                                  .queueCreateInfoCount = 1,
                                  .pQueueCreateInfos = &queue,
                                  .enabledLayerCount = 0,
                                  .ppEnabledLayerNames = nullptr,
                                  .enabledExtensionCount = static_cast<std::uint32_t>(kDeviceExtensions.size()),
                                  .ppEnabledExtensionNames = kDeviceExtensions.data(),
                                  .pEnabledFeatures = nullptr};
    check(vkCreateDevice(physical_, &info, nullptr, &device_), "open the graphics card");
    volkLoadDevice(device_);
    vkGetDeviceQueue(device_, queue_family_, 0, &queue_);
}

void GpuDevice::create_allocator() {
    VmaAllocatorCreateInfo info{};
    info.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
    info.physicalDevice = physical_;
    info.device = device_;
    info.instance = instance_;
    info.vulkanApiVersion = VK_API_VERSION_1_3;
    VmaVulkanFunctions functions{};
    functions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    functions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    info.pVulkanFunctions = &functions;
    check(vmaCreateAllocator(&info, &allocator_), "create the memory allocator");
}

VkFormatProperties3 GpuDevice::format_properties(VkFormat format) const {
    VkFormatProperties3 extended{};
    extended.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3;
    VkFormatProperties2 properties{};
    properties.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2;
    properties.pNext = &extended;
    vkGetPhysicalDeviceFormatProperties2(physical_, format, &properties);
    return extended;
}

GpuBuffer::GpuBuffer(const GpuDevice& device, std::uint64_t size, VkBufferUsageFlags usage, Access access) : device_(&device), size_(size) {
    const VkBufferCreateInfo info{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                  .pNext = nullptr,
                                  .flags = 0,
                                  .size = size,
                                  .usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                                  .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                                  .queueFamilyIndexCount = 0,
                                  .pQueueFamilyIndices = nullptr};
    VmaAllocationCreateInfo allocation{};
    allocation.usage = VMA_MEMORY_USAGE_AUTO;
    if (access == Access::Upload) {
        allocation.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        allocation.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    } else if (access == Access::Readback) {
        allocation.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        allocation.requiredFlags = VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    }
    VmaAllocationInfo placed{};
    check(vmaCreateBuffer(device.allocator(), &info, &allocation, &buffer_, &allocation_, &placed), "create a buffer");
    mapped_ = static_cast<std::uint8_t*>(placed.pMappedData);
    const VkBufferDeviceAddressInfo address{.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .pNext = nullptr, .buffer = buffer_};
    address_ = vkGetBufferDeviceAddress(device.handle(), &address);
}

GpuBuffer::~GpuBuffer() {
    if (buffer_ != VK_NULL_HANDLE) {
        vmaDestroyBuffer(device_->allocator(), buffer_, allocation_);
    }
}

} // namespace switchport::nvn
