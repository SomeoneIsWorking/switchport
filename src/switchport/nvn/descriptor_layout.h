#pragma once

#include "switchport/nvn/gpu_device.h"

#include <array>
#include <cstdint>

namespace switchport::nvn {

/// The one shape of descriptor sets all shaders share: set 0 is the translator's support buffer, each stage has a
/// set of its own after it. The shader library's `BindingRanges` holds the same numbers.
class DescriptorLayout {
public:
    static constexpr std::uint32_t kSets = 6;
    static constexpr std::uint32_t kBindings = 139;

    explicit DescriptorLayout(const GpuDevice& device);
    ~DescriptorLayout();
    DescriptorLayout(const DescriptorLayout&) = delete;
    DescriptorLayout& operator=(const DescriptorLayout&) = delete;

    [[nodiscard]] const std::array<VkDescriptorSetLayout, kSets>& sets() const {
        return sets_;
    }
    [[nodiscard]] VkPipelineLayout pipeline() const {
        return pipeline_;
    }
    [[nodiscard]] std::uint32_t offset(std::uint32_t binding) const {
        return offsets_.at(binding);
    }
    [[nodiscard]] static VkDescriptorType type(std::uint32_t binding);
    [[nodiscard]] std::uint32_t descriptor_bytes(std::uint32_t binding) const;

private:
    [[nodiscard]] VkDescriptorSetLayout create_set(std::uint32_t first, std::uint32_t count) const;

    const GpuDevice& device_;
    std::array<VkDescriptorSetLayout, kSets> sets_{};
    VkPipelineLayout pipeline_ = VK_NULL_HANDLE;
    std::array<std::uint32_t, kBindings> offsets_{};
};

} // namespace switchport::nvn
