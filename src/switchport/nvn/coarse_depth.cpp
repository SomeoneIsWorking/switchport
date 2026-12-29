#include "switchport/nvn/coarse_depth.h"

#include "switchport/memory/content_hash.h"
#include "switchport/nvn/images.h"

#include <array>

namespace switchport::nvn {

bool CoarseDepth::applies(const TextureUse &depth) {
  return depth.texture != nullptr && (depth.texture->shape.format == NVN_FORMAT_DEPTH24 ||
                                      depth.texture->shape.format == NVN_FORMAT_DEPTH24_STENCIL8);
}

void CoarseDepth::laid_down(const TextureUse &depth, std::uint64_t mesh, DepthOrder order) {
  targets_[depth.texture].insert_or_assign(mesh, order);
}

std::optional<DepthOrder> CoarseDepth::find(const TextureUse &depth, std::uint64_t mesh) const {
  const auto meshes = targets_.find(depth.texture);
  if (meshes == targets_.end()) {
    return std::nullopt;
  }
  const auto found = meshes->second.find(mesh);
  return found == meshes->second.end() ? std::nullopt : std::optional(found->second);
}

void CoarseDepth::cleared(const TextureUse &depth) {
  if (const auto meshes = targets_.find(depth.texture); meshes != targets_.end()) {
    meshes->second.clear();
  }
}

void CoarseDepth::next_frame() {
  targets_.clear();
}

std::uint64_t mesh_of(const Draw &command, std::uint64_t vertices) {
  const std::array<std::uint64_t, 6> parts{vertices,
                                           command.indices,
                                           std::uint64_t{command.index_type} << 32 | command.primitive,
                                           std::uint64_t{command.first} << 32 | command.count,
                                           std::uint64_t{command.base_instance} << 32 | command.instances,
                                           static_cast<std::uint32_t>(command.base_vertex)};
  return memory::content_hash(parts.data(), sizeof(parts));
}

std::uint64_t mesh_of(const DrawIndirect &command, std::uint64_t vertices) {
  const std::array<std::uint64_t, 6> parts{vertices,
                                           command.indices,
                                           command.arguments,
                                           command.draw_count,
                                           std::uint64_t{command.index_type} << 32 | command.primitive,
                                           std::uint64_t{command.max_draws} << 32 | command.stride};
  return memory::content_hash(parts.data(), sizeof(parts));
}

} // namespace switchport::nvn
