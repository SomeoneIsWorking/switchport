#include "vulkan_layer.h"

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace try_mac {

namespace {

class Instance {
public:
  Instance() {
    const VkApplicationInfo application{.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                                        .pNext = nullptr,
                                        .pApplicationName = "try_mac",
                                        .applicationVersion = 1,
                                        .pEngineName = nullptr,
                                        .engineVersion = 0,
                                        .apiVersion = VK_API_VERSION_1_3};
    constexpr std::array kExtensions{VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME};
    const VkInstanceCreateInfo info{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                                    .pNext = nullptr,
                                    .flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR,
                                    .pApplicationInfo = &application,
                                    .enabledLayerCount = 0,
                                    .ppEnabledLayerNames = nullptr,
                                    .enabledExtensionCount = kExtensions.size(),
                                    .ppEnabledExtensionNames = kExtensions.data()};
    result_ = vkCreateInstance(&info, nullptr, &instance_);
  }
  ~Instance() {
    vkDestroyInstance(instance_, nullptr);
  }
  Instance(const Instance &) = delete;
  Instance &operator=(const Instance &) = delete;

  [[nodiscard]] VkResult result() const {
    return result_;
  }
  [[nodiscard]] std::vector<VkPhysicalDevice> cards() const {
    std::uint32_t count = 0;
    vkEnumeratePhysicalDevices(instance_, &count, nullptr);
    std::vector<VkPhysicalDevice> cards(count);
    vkEnumeratePhysicalDevices(instance_, &count, cards.data());
    return cards;
  }

private:
  VkInstance instance_ = VK_NULL_HANDLE;
  VkResult result_ = VK_SUCCESS;
};

void show_extensions(VkPhysicalDevice card) {
  std::uint32_t count = 0;
  vkEnumerateDeviceExtensionProperties(card, nullptr, &count, nullptr);
  std::vector<VkExtensionProperties> extensions(count);
  vkEnumerateDeviceExtensionProperties(card, nullptr, &count, extensions.data());
  for (const VkExtensionProperties &extension : extensions) {
    std::printf("  %s\n", extension.extensionName);
  }
}

void show_feature(const char *name, VkBool32 there) {
  std::printf("  %s %s\n", there != VK_FALSE ? "yes" : "NO ", name);
}

void show_features(VkPhysicalDevice card) {
  VkPhysicalDeviceVertexInputDynamicStateFeaturesEXT vertices{};
  vertices.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_INPUT_DYNAMIC_STATE_FEATURES_EXT;
  VkPhysicalDeviceRobustness2FeaturesEXT robustness{};
  robustness.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT;
  robustness.pNext = &vertices;
  VkPhysicalDeviceVulkan13Features vulkan13{};
  vulkan13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
  vulkan13.pNext = &robustness;
  VkPhysicalDeviceVulkan12Features vulkan12{};
  vulkan12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
  vulkan12.pNext = &vulkan13;
  VkPhysicalDeviceFeatures2 all{};
  all.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
  all.pNext = &vulkan12;
  vkGetPhysicalDeviceFeatures2(card, &all);
  const VkPhysicalDeviceFeatures &base = all.features;
  show_feature("vertexInputDynamicState", vertices.vertexInputDynamicState);
  show_feature("nullDescriptor", robustness.nullDescriptor);
  show_feature("robustBufferAccess2", robustness.robustBufferAccess2);
  show_feature("bufferDeviceAddress", vulkan12.bufferDeviceAddress);
  show_feature("timelineSemaphore", vulkan12.timelineSemaphore);
  show_feature("shaderOutputLayer", vulkan12.shaderOutputLayer);
  show_feature("shaderOutputViewportIndex", vulkan12.shaderOutputViewportIndex);
  show_feature("samplerMirrorClampToEdge", vulkan12.samplerMirrorClampToEdge);
  show_feature("descriptorBindingPartiallyBound", vulkan12.descriptorBindingPartiallyBound);
  show_feature("synchronization2", vulkan13.synchronization2);
  show_feature("dynamicRendering", vulkan13.dynamicRendering);
  show_feature("maintenance4", vulkan13.maintenance4);
  show_feature("shaderDemoteToHelperInvocation", vulkan13.shaderDemoteToHelperInvocation);
  show_feature("textureCompressionASTC_HDR", vulkan13.textureCompressionASTC_HDR);
  show_feature("textureCompressionBC", base.textureCompressionBC);
  show_feature("textureCompressionASTC_LDR", base.textureCompressionASTC_LDR);
  show_feature("geometryShader", base.geometryShader);
  show_feature("tessellationShader", base.tessellationShader);
  show_feature("dualSrcBlend", base.dualSrcBlend);
  show_feature("logicOp", base.logicOp);
  show_feature("independentBlend", base.independentBlend);
  show_feature("depthClamp", base.depthClamp);
  show_feature("depthBounds", base.depthBounds);
  show_feature("fillModeNonSolid", base.fillModeNonSolid);
  show_feature("multiViewport", base.multiViewport);
  show_feature("samplerAnisotropy", base.samplerAnisotropy);
  show_feature("imageCubeArray", base.imageCubeArray);
  show_feature("shaderFloat64", base.shaderFloat64);
  show_feature("shaderInt64", base.shaderInt64);
  show_feature("shaderInt16", base.shaderInt16);
  show_feature("shaderStorageImageReadWithoutFormat", base.shaderStorageImageReadWithoutFormat);
  show_feature("shaderStorageImageWriteWithoutFormat", base.shaderStorageImageWriteWithoutFormat);
  show_feature("vertexPipelineStoresAndAtomics", base.vertexPipelineStoresAndAtomics);
  show_feature("fragmentStoresAndAtomics", base.fragmentStoresAndAtomics);
  show_feature("occlusionQueryPrecise", base.occlusionQueryPrecise);
}

void show_card(VkPhysicalDevice card) {
  VkPhysicalDeviceDriverProperties driver{};
  driver.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
  VkPhysicalDeviceProperties2 properties{};
  properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
  properties.pNext = &driver;
  vkGetPhysicalDeviceProperties2(card, &properties);
  const VkPhysicalDeviceLimits &limits = properties.properties.limits;
  const std::uint32_t version = properties.properties.apiVersion;
  std::printf("%s, %s %s, Vulkan %u.%u.%u\n",
              properties.properties.deviceName,
              driver.driverName,
              driver.driverInfo,
              VK_API_VERSION_MAJOR(version),
              VK_API_VERSION_MINOR(version),
              VK_API_VERSION_PATCH(version));
  std::printf("  per stage: %u uniform buffers, %u storage buffers, %u textures, %u images, %u samplers\n",
              limits.maxPerStageDescriptorUniformBuffers,
              limits.maxPerStageDescriptorStorageBuffers,
              limits.maxPerStageDescriptorSampledImages,
              limits.maxPerStageDescriptorStorageImages,
              limits.maxPerStageDescriptorSamplers);
  std::printf("  %u vertex attributes, %u bindings, %u sets, uniform range %u\n",
              limits.maxVertexInputAttributes,
              limits.maxVertexInputBindings,
              limits.maxBoundDescriptorSets,
              limits.maxUniformBufferRange);
  show_features(card);
  show_extensions(card);
}

} // namespace

void show_vulkan_layer() {
  const Instance instance;
  if (instance.result() != VK_SUCCESS) {
    std::printf("no Vulkan: VkResult %d\n", instance.result());
    return;
  }
  for (VkPhysicalDevice card : instance.cards()) {
    show_card(card);
  }
}

} // namespace try_mac
