#include "switchport/nvn/gpu_device.h"

#include "switchport/nvn/plain_card.h"

#include <lucent/log.h>

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace switchport::nvn {

namespace {

constexpr std::array kDeviceExtensions = {
    VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME,
    VK_EXT_INDEX_TYPE_UINT8_EXTENSION_NAME,
    VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME,
    VK_KHR_SWAPCHAIN_EXTENSION_NAME,
};
/// What every way but `ShaderUse::Narrow` has as well.
constexpr std::array kFullExtensions = {
    VK_EXT_ROBUSTNESS_2_EXTENSION_NAME,
    VK_EXT_DEPTH_CLIP_ENABLE_EXTENSION_NAME,
    VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME,
    VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME,
    VK_EXT_PRIMITIVE_TOPOLOGY_LIST_RESTART_EXTENSION_NAME,
};
/// `ShaderUse` says for what; the last group is all that `ShaderUse::Plain` asks for beyond the others.
constexpr std::array kObjectsExtensions = {VK_EXT_SHADER_OBJECT_EXTENSION_NAME};
constexpr std::array kDescriptorBufferExtensions = {VK_EXT_DESCRIPTOR_BUFFER_EXTENSION_NAME};
constexpr std::array kPipelinesExtensions = {VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME};
constexpr std::array kPlainExtensions = {VK_EXT_VERTEX_INPUT_DYNAMIC_STATE_EXTENSION_NAME};
/// `SharedPages` says for what; a way that `is_plain` needs neither.
constexpr std::array kPlacedPagesExtensions = {VK_KHR_MAP_MEMORY_2_EXTENSION_NAME,
                                               VK_EXT_MAP_MEMORY_PLACED_EXTENSION_NAME};
constexpr std::array kFaultExtensions = {VK_EXT_DEVICE_FAULT_EXTENSION_NAME};
constexpr std::array kMarkExtensions = {VK_NV_DEVICE_DIAGNOSTIC_CHECKPOINTS_EXTENSION_NAME};
constexpr std::array kImportedPagesExtensions = {VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME};

/// The optional features asked for, as one chain.
struct FeatureChain {
  VkPhysicalDeviceFeatures2 base{
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &vulkan11, .features = {}};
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
  VkPhysicalDeviceMapMemoryPlacedFeaturesEXT placed_maps{};
  VkPhysicalDeviceFaultFeaturesEXT fault{};
  VkPhysicalDeviceExtendedDynamicState3FeaturesEXT dynamic3{};
  VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT dynamic_vertices{};

  FeatureChain() {
    void **tail = &base.pNext;
    const auto link = [&tail](auto &structure, VkStructureType type) {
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
    link(placed_maps, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAP_MEMORY_PLACED_FEATURES_EXT);
    link(fault, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT);
    link(dynamic3, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT);
    link(dynamic_vertices, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT);
  }
  FeatureChain(const FeatureChain &) = delete;
  FeatureChain &operator=(const FeatureChain &) = delete;

  /// The state that `ShaderUse::Pipelines` and `Plain` leave out of their pipelines.
  [[nodiscard]] bool has_plain_state() const {
    return dynamic_vertices.vertexInputDynamicState != VK_FALSE;
  }
  /// The state that only `ShaderUse::Pipelines` leaves out as well: `FixedState`.
  [[nodiscard]] bool has_all_state() const {
    const std::array needed{dynamic3.extendedDynamicState3DepthClampEnable,
                            dynamic3.extendedDynamicState3PolygonMode,
                            dynamic3.extendedDynamicState3RasterizationSamples,
                            dynamic3.extendedDynamicState3SampleMask,
                            dynamic3.extendedDynamicState3AlphaToCoverageEnable,
                            dynamic3.extendedDynamicState3LogicOpEnable,
                            dynamic3.extendedDynamicState3ColorBlendEnable,
                            dynamic3.extendedDynamicState3ColorBlendEquation,
                            dynamic3.extendedDynamicState3ColorWriteMask,
                            dynamic3.extendedDynamicState3DepthClipEnable,
                            dynamic3.extendedDynamicState3DepthClipNegativeOneToOne};
    return std::ranges::all_of(needed, [](VkBool32 feature) {
      return feature != VK_FALSE;
    });
  }
  /// A device opened without an extension must not be asked for its features.
  template <typename Structure> void leave_out(const Structure &structure) {
    auto *before = reinterpret_cast<VkBaseOutStructure *>(&base);
    while (before->pNext != reinterpret_cast<const VkBaseOutStructure *>(&structure)) {
      before = before->pNext;
    }
    before->pNext = static_cast<VkBaseOutStructure *>(structure.pNext);
  }
};

std::vector<VkExtensionProperties> extensions_of(VkPhysicalDevice device) {
  std::uint32_t count = 0;
  vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);
  std::vector<VkExtensionProperties> found(count);
  vkEnumerateDeviceExtensionProperties(device, nullptr, &count, found.data());
  return found;
}

bool has(std::span<const VkExtensionProperties> extensions, std::string_view name) {
  return std::ranges::any_of(extensions, [name](const VkExtensionProperties &extension) {
    return name == extension.extensionName;
  });
}

bool has_all(std::span<const VkExtensionProperties> extensions, std::span<const char *const> names) {
  return std::ranges::all_of(names, [extensions](const char *name) {
    return has(extensions, name);
  });
}

/// Takes the features of extensions that a driver does not have out of the chain; a trial goes on without them.
void leave_out_missing(FeatureChain &features, std::span<const VkExtensionProperties> found) {
  const auto keep = [&](const auto &structure, const char *extension) {
    if (!has(found, extension)) {
      features.leave_out(structure);
    }
  };
  keep(features.robustness, VK_EXT_ROBUSTNESS_2_EXTENSION_NAME);
  keep(features.depth_clip_control, VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME);
  keep(features.depth_clip_enable, VK_EXT_DEPTH_CLIP_ENABLE_EXTENSION_NAME);
  keep(features.border_color, VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME);
  keep(features.provoking_vertex, VK_EXT_PROVOKING_VERTEX_EXTENSION_NAME);
  keep(features.list_restart, VK_EXT_PRIMITIVE_TOPOLOGY_LIST_RESTART_EXTENSION_NAME);
  keep(features.small_indices, VK_EXT_INDEX_TYPE_UINT8_EXTENSION_NAME);
  keep(features.divisors, VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME);
}

bool has_extensions(VkPhysicalDevice device) {
  const std::vector<VkExtensionProperties> found = extensions_of(device);
  std::string missing;
  for (const std::string_view name : kDeviceExtensions) {
    if (!has(found, name)) {
      missing.append(" ").append(name);
    }
  }
  if (!missing.empty()) {
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(device, &properties);
    lucent::info("gpu", "{} lacks{}", properties.deviceName, missing);
  }
  return missing.empty();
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

void check(VkResult result, const char *what) {
  if (result < 0) {
    throw std::runtime_error(std::format("{}: VkResult {}", what, static_cast<int>(result)));
  }
}

GpuDevice::GpuDevice(std::span<const char *const> instance_extensions,
                     std::optional<ShaderUse> wish,
                     DriverNeeds needs) {
  check(volkInitialize(), "find the Vulkan driver");
  create_instance(instance_extensions);
  pick_physical_device(wish, needs);
  create_device(needs);
  create_allocator();
}

GpuDevice::~GpuDevice() {
  vmaDestroyAllocator(allocator_);
  vkDestroyDevice(device_, nullptr);
  vkDestroyInstance(instance_, nullptr);
}

void GpuDevice::create_instance(std::span<const char *const> extensions) {
  const VkApplicationInfo application{.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                                      .pNext = nullptr,
                                      .pApplicationName = "switchport",
                                      .applicationVersion = 1,
                                      .pEngineName = "switchport",
                                      .engineVersion = 1,
                                      .apiVersion = VK_API_VERSION_1_3};
  std::uint32_t count = 0;
  vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr);
  std::vector<VkExtensionProperties> found(count);
  vkEnumerateInstanceExtensionProperties(nullptr, &count, found.data());
  std::vector<const char *> wanted(extensions.begin(), extensions.end());
  VkInstanceCreateFlags flags = 0;
  // The cards of a driver on top of another interface, as on a Mac, are only listed when asked for.
  if (has(found, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
    wanted.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
  }
  const VkInstanceCreateInfo info{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                                  .pNext = nullptr,
                                  .flags = flags,
                                  .pApplicationInfo = &application,
                                  .enabledLayerCount = 0,
                                  .ppEnabledLayerNames = nullptr,
                                  .enabledExtensionCount = static_cast<std::uint32_t>(wanted.size()),
                                  .ppEnabledExtensionNames = wanted.data()};
  check(vkCreateInstance(&info, nullptr, &instance_), "create the Vulkan instance");
  volkLoadInstanceOnly(instance_);
}

void GpuDevice::pick_physical_device(std::optional<ShaderUse> wish, DriverNeeds needs) {
  std::uint32_t count = 0;
  vkEnumeratePhysicalDevices(instance_, &count, nullptr);
  std::vector<VkPhysicalDevice> devices(count);
  vkEnumeratePhysicalDevices(instance_, &count, devices.data());
  int best = 0;
  for (VkPhysicalDevice device : devices) {
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(device, &properties);
    if (preference(properties.deviceType) > best && properties.apiVersion >= VK_API_VERSION_1_3 &&
        (needs == DriverNeeds::Trial || has_extensions(device))) {
      best = preference(properties.deviceType);
      physical_ = device;
    }
  }
  if (physical_ == VK_NULL_HANDLE) {
    throw std::runtime_error("no graphics card with a driver new enough was found: update the graphics driver");
  }
  descriptor_.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_PROPERTIES_EXT;
  VkPhysicalDeviceVulkan11Properties vulkan11{};
  vulkan11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_PROPERTIES;
  VkPhysicalDeviceFloatControlsProperties floats{};
  floats.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES;
  floats.pNext = &descriptor_;
  vulkan11.pNext = &floats;
  VkPhysicalDeviceDriverProperties driver{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES,
                                          .pNext = &vulkan11,
                                          .driverID = VK_DRIVER_ID_MAX_ENUM,
                                          .driverName = {},
                                          .driverInfo = {},
                                          .conformanceVersion = {}};
  VkPhysicalDeviceProperties2 properties{};
  properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
  properties.pNext = &driver;
  vkGetPhysicalDeviceProperties2(physical_, &properties);
  limits_ = properties.properties.limits;
  constexpr std::uint32_t kAmd = 0x1002;
  // AMD's cards keep in their cache what they read from the CPU's memory. Asked for pipelines, they do as NVIDIA's.
  rereads_shared_memory_ = properties.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU &&
                           (properties.properties.vendorID != kAmd || wish == ShaderUse::Pipelines);
  subgroup_size_ = vulkan11.subgroupSize;
  preserves_nan_ = floats.shaderSignedZeroInfNanPreserveFloat32 != VK_FALSE;
  const bool nvidia = driver.driverID == VK_DRIVER_ID_NVIDIA_PROPRIETARY;
  // A trial finds out whether a driver still fails.
  avoids_object_buffers_ = nvidia && needs != DriverNeeds::Trial;
  // Shader objects have drawn right with Mesa's driver for AMD cards only; with NVIDIA's they gave black pictures.
  shader_use_ = wish.value_or(driver.driverID == VK_DRIVER_ID_MESA_RADV ? ShaderUse::Objects : ShaderUse::Pipelines);
  lucent::info("gpu", "{}, driver {} {}", properties.properties.deviceName, driver.driverName, driver.driverInfo);

  std::uint32_t families = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(physical_, &families, nullptr);
  std::vector<VkQueueFamilyProperties> family(families);
  vkGetPhysicalDeviceQueueFamilyProperties(physical_, &families, family.data());
  constexpr VkQueueFlags kWanted = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
  const auto found = std::ranges::find_if(family, [](const VkQueueFamilyProperties &each) {
    return (each.queueFlags & kWanted) == kWanted;
  });
  if (found == family.end()) {
    throw std::runtime_error("the graphics card has no queue that draws and computes");
  }
  queue_family_ = static_cast<std::uint32_t>(found - family.begin());
}

void GpuDevice::create_device(DriverNeeds needs) {
  // Everything these structures name is wanted wherever the driver has it.
  FeatureChain features;
  vkGetPhysicalDeviceFeatures2(physical_, &features.base);
  std::vector<VkExtensionProperties> found = extensions_of(physical_);
  const bool objects = has_all(found, kObjectsExtensions) && features.shader_object.shaderObject != VK_FALSE;
  const bool descriptor_buffers =
      has_all(found, kDescriptorBufferExtensions) && features.descriptor_buffer.descriptorBuffer != VK_FALSE;
  const bool trial = needs == DriverNeeds::Trial;
  const bool places = has_all(found, kPlacedPagesExtensions) && features.placed_maps.memoryMapPlaced != VK_FALSE &&
                      features.placed_maps.memoryUnmapReserve != VK_FALSE;
  const bool shares = places || has_all(found, kImportedPagesExtensions);
  const bool full = has_all(found, kFullExtensions) && features.robustness.nullDescriptor != VK_FALSE;
  const bool plain = full && has_all(found, kPlainExtensions) && features.has_plain_state();
  // The pipelines a trial makes for these ways hold all state themselves.
  const bool own_state = trial && !is_plain(shader_use_);
  const auto can = [&](ShaderUse use) {
    switch (use) {
    case ShaderUse::Objects:
      return objects && descriptor_buffers && ((shares && full) || trial);
    case ShaderUse::ObjectsAndSets:
      return objects && ((shares && full) || trial);
    case ShaderUse::Pipelines:
      return trial || (plain && shares && has_all(found, kPipelinesExtensions) && features.has_all_state());
    case ShaderUse::Plain:
      return plain;
    default:
      return true;
    }
  };
  if (!can(shader_use_)) {
    shader_use_ = can(ShaderUse::Plain)     ? ShaderUse::Plain
                  : can(ShaderUse::Objects) ? ShaderUse::Objects
                                            : ShaderUse::Narrow;
  }
  if (shader_use_ == ShaderUse::Objects && avoids_object_buffers_) {
    shader_use_ = ShaderUse::ObjectsAndSets;
  }
  if (shader_use_ == ShaderUse::Narrow) {
    // Nor does it use them where the driver has them.
    std::erase_if(found, [](const VkExtensionProperties &extension) {
      return std::ranges::any_of(kFullExtensions, [&extension](std::string_view name) {
        return name == extension.extensionName;
      });
    });
  }
  std::vector<const char *> extensions;
  for (const std::span<const char *const> names :
       {std::span<const char *const>(kDeviceExtensions), std::span<const char *const>(kFullExtensions)}) {
    std::ranges::copy_if(names, std::back_inserter(extensions), [&found](const char *name) {
      return has(found, name);
    });
  }
  leave_out_missing(features, found);
  const auto add = [&extensions](std::span<const char *const> names) {
    extensions.insert(extensions.end(), names.begin(), names.end());
  };
  if (uses_pipelines(shader_use_)) {
    features.leave_out(features.shader_object);
  } else {
    add(kObjectsExtensions);
  }
  if (uses_descriptor_buffers(shader_use_)) {
    add(kDescriptorBufferExtensions);
  } else {
    features.leave_out(features.descriptor_buffer);
  }
  if (uses_pipelines(shader_use_) && shader_use_ != ShaderUse::Narrow && !own_state) {
    add(kPlainExtensions);
  } else {
    features.leave_out(features.dynamic_vertices);
  }
  if (shader_use_ == ShaderUse::Pipelines && !own_state) {
    add(kPipelinesExtensions);
  } else {
    features.leave_out(features.dynamic3);
  }
  lucent::info("gpu", "shaders are used as {}", name_of(shader_use_));
  if (is_plain(shader_use_) || !shares) {
    shared_pages_ = SharedPages::None;
  } else if (places) {
    shared_pages_ = SharedPages::Placed;
    add(kPlacedPagesExtensions);
  } else {
    shared_pages_ = SharedPages::Imported;
    add(kImportedPagesExtensions);
  }
  if (shared_pages_ != SharedPages::Placed) {
    features.leave_out(features.placed_maps);
  }
  explains_faults_ = has_all(found, kFaultExtensions) && features.fault.deviceFault != VK_FALSE;
  if (explains_faults_) {
    add(kFaultExtensions);
    features.fault.deviceFaultVendorBinary = VK_FALSE;
  } else {
    features.leave_out(features.fault);
  }
  marks_commands_ = !is_plain(shader_use_) && has_all(found, kMarkExtensions);
  if (marks_commands_) {
    add(kMarkExtensions);
  }
  lucent::info("gpu",
               "the program's memory is {}",
               shared_pages_ == SharedPages::Placed     ? "placed"
               : shared_pages_ == SharedPages::Imported ? "imported"
                                                        : "copied");
  features.base.features.robustBufferAccess = VK_TRUE;
  features.descriptor_buffer.descriptorBufferCaptureReplay = VK_FALSE;
  features.vulkan12.bufferDeviceAddressCaptureReplay = VK_FALSE;
  features.vulkan12.bufferDeviceAddressMultiDevice = VK_FALSE;
  // Such a driver wants its limits acknowledged; the name is only declared with the interface's unfinished parts.
  if (constexpr std::array kPortability{"VK_KHR_portability_subset"}; has_all(found, kPortability)) {
    add(kPortability);
  }
  if (is_plain(shader_use_)) {
    PlainCard::limit(features.base.features);
    PlainCard::limit(features.vulkan11);
    PlainCard::limit(features.vulkan12);
    PlainCard::limit(limits_);
  }
  computes_doubles_ = features.base.features.shaderFloat64 != VK_FALSE;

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
                                .enabledExtensionCount = static_cast<std::uint32_t>(extensions.size()),
                                .ppEnabledExtensionNames = extensions.data(),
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

std::vector<DriverExtension> GpuDevice::extensions() const {
  const std::vector<VkExtensionProperties> found = extensions_of(physical_);
  std::vector<DriverExtension> all;
  const auto add = [&](std::span<const char *const> names, std::string_view use) {
    for (const char *name : names) {
      all.push_back({.name = name, .use = use, .present = has(found, name)});
    }
  };
  add(kObjectsExtensions, "for shader objects");
  add(kDescriptorBufferExtensions, "for descriptor buffers");
  add(kPlainExtensions, "for the renderer's pipelines");
  add(kPipelinesExtensions, "for pipelines that hold little state");
  add(kPlacedPagesExtensions, "one way to share the program's memory");
  add(kImportedPagesExtensions, "the other way to share the program's memory");
  add(kDeviceExtensions, "always needed");
  add(kFullExtensions, "for every way but the narrow one");
  add(kFaultExtensions, "says why a card was lost");
  return all;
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

GpuBuffer::GpuBuffer(const GpuDevice &device, std::uint64_t size, VkBufferUsageFlags usage, Access access)
    : device_(&device), size_(size) {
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
  // A shader takes what a storage buffer's address is past the driver's alignment from the address itself, so memory
  // pools begin where a page does.
  constexpr VkDeviceSize kPage = 0x1000;
  check(vmaCreateBufferWithAlignment(device.allocator(),
                                     &info,
                                     &allocation,
                                     access == Access::Device ? kPage : 1,
                                     &buffer_,
                                     &allocation_,
                                     &placed),
        "create a buffer");
  mapped_ = static_cast<std::uint8_t *>(placed.pMappedData);
  const VkBufferDeviceAddressInfo address{
      .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .pNext = nullptr, .buffer = buffer_};
  address_ = vkGetBufferDeviceAddress(device.handle(), &address);
}

GpuBuffer::~GpuBuffer() {
  if (buffer_ != VK_NULL_HANDLE) {
    vmaDestroyBuffer(device_->allocator(), buffer_, allocation_);
  }
}

} // namespace switchport::nvn
