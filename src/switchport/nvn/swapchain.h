#pragma once

#include "switchport/host/picture_surface.h"
#include "switchport/nvn/gpu_device.h"
#include "switchport/nvn/gpu_stream.h"
#include "switchport/nvn/images.h"

#include <optional>
#include <vector>

namespace switchport::nvn {

/// Shows pictures on a surface, as large as they fit. All of it belongs to the renderer's thread.
class Swapchain {
public:
  Swapchain(const GpuDevice &device, const host::PictureSurface &surface);
  ~Swapchain();
  Swapchain(const Swapchain &) = delete;
  Swapchain &operator=(const Swapchain &) = delete;

  /// Records the picture for the surface. Submit with what this returns, then call `present`; nothing when the surface
  /// takes no picture now.
  [[nodiscard]] std::optional<PresentSync> draw(VkCommandBuffer commands, const Image &picture, bool upper_left);
  void present();

private:
  struct Target {
    VkImage image = VK_NULL_HANDLE;
    VkSemaphore drawn = VK_NULL_HANDLE;
  };

  [[nodiscard]] bool prepare(bool is_srgb);
  void create(host::PictureSurface::Size size, bool is_srgb);
  void destroy();
  [[nodiscard]] VkSurfaceFormatKHR choose_format(bool is_srgb) const;
  [[nodiscard]] VkPresentModeKHR choose_mode() const;
  void copy(VkCommandBuffer commands, const Image &picture, bool upper_left) const;

  const GpuDevice &device_;
  const host::PictureSurface &window_;
  VkSurfaceKHR surface_ = VK_NULL_HANDLE;
  VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
  host::PictureSurface::Size size_{};
  bool is_srgb_ = false;
  bool outdated_ = true;
  std::vector<Target> targets_;
  /// One more than there are targets, so the next one is never still waited on.
  std::vector<VkSemaphore> acquired_;
  std::size_t next_acquired_ = 0;
  std::uint32_t current_ = 0;
};

} // namespace switchport::nvn
