#include "switchport/nvn/shader_foresight.h"

#include <algorithm>

namespace switchport::nvn {

void ShaderForesight::learn(const ShaderCode &code, const ShaderState &state) {
  if (code.stage != NVN_SHADER_STAGE_VERTEX) {
    return;
  }
  const std::lock_guard lock(mutex_);
  ++attributes_[code.reads][state.attributes];
}

ShaderState ShaderForesight::state(const ShaderCode &code, const ShaderCode *next) const {
  ShaderState state{.flags = ShaderState::kOriginUpperLeft, .topology = 3};
  state.unwritten = unwritten_outputs(code, next);
  if (code.stage == NVN_SHADER_STAGE_VERTEX) {
    const std::lock_guard lock(mutex_);
    if (const auto found = attributes_.find(code.reads); found != attributes_.end()) {
      state.attributes = std::ranges::max_element(found->second, {}, [](const auto &each) {
                           return each.second;
                         })->first;
    }
  }
  return state;
}

SlotKinds ShaderForesight::slots(std::span<const ShaderResource> resources) {
  SlotKinds slots;
  for (const ShaderResource &resource : resources) {
    if (resource.kind == ResourceKind::Texture && resource.bound_slot) {
      // What only asks for a texture's size says nothing of its kind, so another use of the slot decides.
      std::uint16_t &kind = slots.textures.at(*resource.bound_slot);
      if (kind == kSamplerNone || kind == kSamplerBuffer) {
        kind = resource.read_kind == kSampler1D ? kSamplerBuffer : resource.read_kind;
      }
    }
  }
  return slots;
}

} // namespace switchport::nvn
