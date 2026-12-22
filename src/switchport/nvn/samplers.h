#pragma once

#include "switchport/nvn/gpu_device.h"
#include "switchport/nvn/objects.h"

#include <memory>
#include <mutex>
#include <unordered_map>

namespace switchport::nvn {

struct SamplerInfo {
    SamplerState state;
    VkSampler handle = VK_NULL_HANDLE;
};

/// Every different sampler once; they are few and stay.
class SamplerStore {
public:
    explicit SamplerStore(const GpuDevice& device) : device_(device) {}
    ~SamplerStore();
    SamplerStore(const SamplerStore&) = delete;
    SamplerStore& operator=(const SamplerStore&) = delete;

    const SamplerInfo* intern(const SamplerState& state);

private:
    struct Hash {
        std::size_t operator()(const SamplerState& state) const;
    };
    [[nodiscard]] VkSampler create(const SamplerState& state) const;

    const GpuDevice& device_;
    std::mutex mutex_;
    std::unordered_map<SamplerState, std::unique_ptr<SamplerInfo>, Hash> samplers_;
};

/// What a slot of the program's descriptor pools holds. The console keeps its own 32 bytes there.
struct TextureDescriptor {
    TextureInfo* texture;
    TextureViewRecord view;
    std::uint64_t reserved;
    bool operator==(const TextureDescriptor&) const = default;
};
struct SamplerDescriptor {
    const SamplerInfo* sampler;
    std::uint64_t reserved[3];
};
static_assert(sizeof(TextureDescriptor) == 32 && sizeof(SamplerDescriptor) == 32);

VkCompareOp compare_op(std::uint32_t function);

} // namespace switchport::nvn
