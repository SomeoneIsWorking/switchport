#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <span>
#include <utility>
#include <vector>

namespace switchport::nvn {

struct FormatInfo;

/// One of the program's ASTC pictures that the port draws on before the graphics card gets it.
struct RedrawnPicture {
  /// The size of its blocks, which names the format.
  std::uint32_t block_width = 0;
  std::uint32_t block_height = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  /// `content_hash` of the blocks of its first level, row after row.
  std::uint64_t content = 0;
  /// Gets the RGBA texels of each level, on the renderer's thread.
  std::function<void(std::span<std::uint8_t> texels, std::uint32_t width, std::uint32_t height)> redraw;
};

/// The pictures the port redraws. They are added before the program starts.
class RedrawnPictures {
public:
  void add(RedrawnPicture picture) {
    pictures_.push_back(std::move(picture));
  }
  /// The pictures have to be redrawn from the program's own; from any thread.
  void redraw() {
    ++revision_;
  }

  [[nodiscard]] std::uint32_t revision() const {
    return revision_;
  }
  [[nodiscard]] bool has(const FormatInfo &format) const;
  /// `blocks` are those of a picture's first level.
  [[nodiscard]] const RedrawnPicture *
  find(const FormatInfo &format, std::uint32_t width, std::uint32_t height, std::span<const std::uint8_t> blocks) const;

private:
  std::vector<RedrawnPicture> pictures_;
  std::atomic<std::uint32_t> revision_{0};
};

} // namespace switchport::nvn
