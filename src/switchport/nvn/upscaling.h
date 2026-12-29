#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <utility>

namespace switchport::nvn {

/// How large a texture is; one that is not bound has no width.
struct TextureSize {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::uint32_t depth = 0;
};

/// Whether the program's scene is enlarged with FSR 1 where the program itself only stretches it.
class Upscaling {
public:
  /// Finds the scene among the textures of a draw of three vertices to a target; nothing for any other draw.
  using FindScene =
      std::function<std::optional<std::size_t>(const TextureSize &target, std::span<const TextureSize> textures)>;

  /// Before the program starts.
  void find_scene(FindScene find) {
    find_ = std::move(find);
  }
  /// From one of the next pictures on; from any thread.
  void turn(bool on) {
    on_ = on;
  }

  [[nodiscard]] bool on() const {
    return on_ && find_ != nullptr;
  }
  [[nodiscard]] std::optional<std::size_t> scene(const TextureSize &target,
                                                 std::span<const TextureSize> textures) const {
    return find_(target, textures);
  }

private:
  std::atomic<bool> on_ = false;
  FindScene find_;
};

} // namespace switchport::nvn
