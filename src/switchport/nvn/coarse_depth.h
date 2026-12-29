#pragma once

#include "switchport/nvn/commands.h"

#include <cstdint>
#include <optional>
#include <unordered_map>

namespace switchport::nvn {

/// Which depths are in front.
enum class DepthOrder : std::uint8_t { Smaller, Larger };

/// Programs draw a mesh for its depth and then in colour where the depth is equal. With the console's 24 bits two
/// shaders that round differently still meet; here such a depth is a float, which is finer far away. This knows the
/// meshes that laid down all of their depth, so that their second draw can be given a tolerance. See docs/nvn.md.
class CoarseDepth {
public:
  /// True for a target whose depth has 24 bits on the console.
  [[nodiscard]] static bool applies(const TextureUse &depth);

  /// The mesh is in the target with every pixel that is not behind something.
  void laid_down(const TextureUse &depth, std::uint64_t mesh, DepthOrder order);
  /// Nothing when the mesh did not lay down its depth there.
  [[nodiscard]] std::optional<DepthOrder> find(const TextureUse &depth, std::uint64_t mesh) const;
  void cleared(const TextureUse &depth);
  void next_frame();

private:
  using Meshes = std::unordered_map<std::uint64_t, DepthOrder>;
  std::unordered_map<const TextureInfo *, Meshes> targets_;
};

/// The same for two draws of one mesh.
[[nodiscard]] std::uint64_t mesh_of(const Draw &command, std::uint64_t vertices);
[[nodiscard]] std::uint64_t mesh_of(const DrawIndirect &command, std::uint64_t vertices);

} // namespace switchport::nvn
