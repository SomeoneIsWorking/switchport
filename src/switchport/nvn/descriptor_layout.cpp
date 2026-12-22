#include "switchport/nvn/descriptor_layout.h"

#include <vector>

namespace switchport::nvn {

DescriptorLayout::DescriptorLayout(const GpuDevice& device) : device_(device) {
    sets_[0] = create_set(0, 1);
    const VkDescriptorSetLayout stage = create_set(1, kBindings - 1);
    for (std::size_t set = 1; set < sets_.size(); ++set) {
        sets_.at(set) = stage;
    }
    const VkPipelineLayoutCreateInfo info{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                          .pNext = nullptr,
                                          .flags = 0,
                                          .setLayoutCount = kSets,
                                          .pSetLayouts = sets_.data(),
                                          .pushConstantRangeCount = 0,
                                          .pPushConstantRanges = nullptr};
    check(vkCreatePipelineLayout(device.handle(), &info, nullptr, &pipeline_), "create the pipeline layout");
    for (std::uint32_t binding = 1; binding < kBindings; ++binding) {
        VkDeviceSize offset = 0;
        vkGetDescriptorSetLayoutBindingOffsetEXT(device.handle(), stage, binding, &offset);
        offsets_.at(binding) = static_cast<std::uint32_t>(offset);
    }
}

DescriptorLayout::~DescriptorLayout() {
    vkDestroyPipelineLayout(device_.handle(), pipeline_, nullptr);
    vkDestroyDescriptorSetLayout(device_.handle(), sets_[0], nullptr);
    vkDestroyDescriptorSetLayout(device_.handle(), sets_[1], nullptr);
}

VkDescriptorType DescriptorLayout::type(std::uint32_t binding) {
    if (binding < 19) {
        return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    }
    if (binding < 35) {
        return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    }
    if (binding < 51) {
        return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    }
    if (binding < 59) {
        return VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER;
    }
    if (binding < 75) {
        return VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
    }
    return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
}

std::uint32_t DescriptorLayout::descriptor_bytes(std::uint32_t binding) const {
    const auto& sizes = device_.descriptor_sizes();
    const auto bytes = [&]() -> std::size_t {
        // Buffers are always robust: `robustBufferAccess` is on.
        switch (type(binding)) {
        case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
            return sizes.robustUniformBufferDescriptorSize;
        case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
            return sizes.robustStorageBufferDescriptorSize;
        case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:
            return sizes.storageImageDescriptorSize;
        case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
            return sizes.robustStorageTexelBufferDescriptorSize;
        case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
            return sizes.robustUniformTexelBufferDescriptorSize;
        default:
            return sizes.combinedImageSamplerDescriptorSize;
        }
    }();
    return static_cast<std::uint32_t>(bytes);
}

VkDescriptorSetLayout DescriptorLayout::create_set(std::uint32_t first, std::uint32_t count) const {
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    for (std::uint32_t binding = first; binding < first + count; ++binding) {
        bindings.push_back(
            {.binding = binding, .descriptorType = type(binding), .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_ALL, .pImmutableSamplers = nullptr});
    }
    const VkDescriptorSetLayoutCreateInfo info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                               .pNext = nullptr,
                                               .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT,
                                               .bindingCount = count,
                                               .pBindings = bindings.data()};
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    check(vkCreateDescriptorSetLayout(device_.handle(), &info, nullptr, &layout), "create a descriptor layout");
    return layout;
}

} // namespace switchport::nvn
