#pragma once

#include "switchport/nvn/frame.h"
#include "switchport/nvn/renderer.h"
#include "switchport/nvn/swapchain.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>

namespace switchport::nvn {

/// Times presented textures like the console's display and shows them.
class Presenter {
public:
  /// `surface` is where pictures are shown, if anywhere.
  Presenter(const GpuDevice &device, Renderer &renderer, const host::PictureSurface *surface)
      : renderer_(renderer), swapchain_(surface == nullptr ? nullptr : std::make_unique<Swapchain>(device, *surface)) {}

  using Clock = std::chrono::steady_clock;
  /// The program presented texture `index`; it stays on screen for `interval` refreshes at least.
  void schedule(std::uint32_t index, std::uint32_t interval);
  /// When a texture is off the screen again.
  [[nodiscard]] Clock::time_point free_at(std::uint32_t index) const;

  /// On the renderer's thread: shows a texture.
  void show(TextureInfo &texture, bool upper_left);

  /// Waits for the next presented picture; nothing when none comes in time.
  [[nodiscard]] std::optional<Frame> capture(std::chrono::milliseconds timeout);
  /// Waits for the texels at a place in the program's memory as they are after the next frame.
  [[nodiscard]] std::optional<RawPicture> capture_texture(std::uint64_t storage, std::chrono::milliseconds timeout);
  [[nodiscard]] std::uint64_t presented() const {
    return presented_;
  }

private:
  static constexpr std::chrono::nanoseconds kRefresh{16'666'667};
  struct Showing {
    std::uint32_t index = 0;
    Clock::time_point from;
  };

  void record_capture(TextureInfo &texture, bool upper_left);
  void record_texture(std::uint64_t storage);

  Renderer &renderer_;
  std::unique_ptr<Swapchain> swapchain_;
  mutable std::mutex schedule_mutex_;
  std::deque<Showing> shown_;
  Clock::time_point next_slot_{};

  std::atomic<std::uint64_t> presented_{0};
  std::mutex capture_mutex_;
  std::condition_variable captured_;
  bool capture_wanted_ = false;
  std::optional<Frame> capture_;
  std::optional<std::uint64_t> wanted_texture_;
  std::optional<RawPicture> texture_;
};

} // namespace switchport::nvn
