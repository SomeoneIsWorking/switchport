#include "switchport/nvn/samplers.h"

#include "switchport/memory/content_hash.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace switchport::nvn {

namespace {

VkSamplerAddressMode address_mode(std::uint8_t wrap) {
  switch (wrap) {
  case NVN_WRAP_MODE_REPEAT:
    return VK_SAMPLER_ADDRESS_MODE_REPEAT;
  case NVN_WRAP_MODE_MIRRORED_REPEAT:
    return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
  case NVN_WRAP_MODE_CLAMP_TO_BORDER:
    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
  case NVN_WRAP_MODE_MIRROR_CLAMP:
  case NVN_WRAP_MODE_MIRROR_CLAMP_TO_EDGE:
  case NVN_WRAP_MODE_MIRROR_CLAMP_TO_BORDER:
    return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
  default:
    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  }
}

/// The nearest of the three every driver has.
VkBorderColor plain_border(const SamplerState &state) {
  constexpr float kHalf = 0.5F;
  std::array<float, 4> color{};
  std::memcpy(color.data(), state.border.data(), sizeof(color));
  // A comparison only looks at the first.
  const bool compares = state.compare_mode == NVN_COMPARE_MODE_COMPARE_R_TO_TEXTURE;
  if (!compares && color[3] < kHalf) {
    return VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
  }
  const float light = compares ? color[0] : (color[0] + color[1] + color[2]) / 3;
  return light < kHalf ? VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK : VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
}

} // namespace

VkCompareOp compare_op(std::uint32_t function) {
  // NVN counts from 1 in the same order.
  return static_cast<VkCompareOp>(std::clamp(function, 1U, 8U) - 1);
}

std::size_t SamplerStore::Hash::operator()(const SamplerState &state) const {
  return memory::content_hash(&state, sizeof(state));
}

SamplerStore::~SamplerStore() {
  for (const auto &[state, sampler] : samplers_) {
    vkDestroySampler(device_.handle(), sampler->handle, nullptr);
  }
}

const SamplerInfo *SamplerStore::intern(const SamplerState &state) {
  const std::lock_guard lock(mutex_);
  auto &sampler = samplers_[state];
  if (sampler == nullptr) {
    sampler = std::make_unique<SamplerInfo>(SamplerInfo{.state = state, .handle = create(state)});
  }
  return sampler.get();
}

VkSampler SamplerStore::create(const SamplerState &state) const {
  const bool between_levels = state.min_filter == NVN_MIN_FILTER_NEAREST_MIPMAP_LINEAR ||
                              state.min_filter == NVN_MIN_FILTER_LINEAR_MIPMAP_LINEAR;
  const bool uses_levels = state.min_filter >= NVN_MIN_FILTER_NEAREST_MIPMAP_NEAREST;
  const bool smooth = state.min_filter == NVN_MIN_FILTER_LINEAR ||
                      state.min_filter == NVN_MIN_FILTER_LINEAR_MIPMAP_NEAREST ||
                      state.min_filter == NVN_MIN_FILTER_LINEAR_MIPMAP_LINEAR;
  VkSamplerCustomBorderColorCreateInfoEXT border{.sType = VK_STRUCTURE_TYPE_SAMPLER_CUSTOM_BORDER_COLOR_CREATE_INFO_EXT,
                                                 .pNext = nullptr,
                                                 .customBorderColor = {},
                                                 .format = VK_FORMAT_UNDEFINED};
  std::ranges::copy(state.border, border.customBorderColor.uint32);
  const VkSamplerReductionModeCreateInfo reduction{.sType = VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO,
                                                   .pNext = nullptr,
                                                   .reductionMode =
                                                       static_cast<VkSamplerReductionMode>(state.reduction)};
  const bool reaches_border = std::ranges::find(state.wrap, NVN_WRAP_MODE_CLAMP_TO_BORDER) != state.wrap.end();
  const bool has_border = reaches_border && device_.shader_use() != ShaderUse::Narrow;
  if (has_border && state.reduction != NVN_SAMPLER_REDUCTION_AVERAGE) {
    border.pNext = &reduction;
  }
  VkSamplerCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  if (has_border) {
    info.pNext = &border;
    info.borderColor = VK_BORDER_COLOR_FLOAT_CUSTOM_EXT;
  } else if (state.reduction != NVN_SAMPLER_REDUCTION_AVERAGE) {
    info.pNext = &reduction;
  }
  if (reaches_border && !has_border) {
    info.borderColor = plain_border(state);
  }
  info.magFilter = state.mag_filter == NVN_MAG_FILTER_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
  info.minFilter = smooth ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
  info.mipmapMode = between_levels ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
  info.addressModeU = address_mode(state.wrap[0]);
  info.addressModeV = address_mode(state.wrap[1]);
  info.addressModeW = address_mode(state.wrap[2]);
  info.mipLodBias = std::clamp(state.lod_bias, -device_.limits().maxSamplerLodBias, device_.limits().maxSamplerLodBias);
  info.anisotropyEnable = state.anisotropy > 1 ? VK_TRUE : VK_FALSE;
  info.maxAnisotropy = std::min(state.anisotropy, device_.limits().maxSamplerAnisotropy);
  info.compareEnable = state.compare_mode == NVN_COMPARE_MODE_COMPARE_R_TO_TEXTURE ? VK_TRUE : VK_FALSE;
  info.compareOp = compare_op(state.compare_function);
  // Without level filtering only the base level is read; 0.25 still tells minified from magnified.
  info.minLod = uses_levels ? state.min_lod : 0;
  info.maxLod = uses_levels ? std::max(state.max_lod, state.min_lod) : 0.25F;
  VkSampler sampler = VK_NULL_HANDLE;
  check(vkCreateSampler(device_.handle(), &info, nullptr, &sampler), "create a sampler");
  return sampler;
}

} // namespace switchport::nvn
