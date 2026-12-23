#pragma once

#include <volk.h>

#include <cstdint>
#include <span>

namespace switchport::host {

/// The place on the host where presented pictures appear.
class PictureSurface {
public:
  struct Size {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
  };

  PictureSurface() = default;
  virtual ~PictureSurface() = default;
  PictureSurface(const PictureSurface &) = delete;
  PictureSurface &operator=(const PictureSurface &) = delete;

  [[nodiscard]] virtual std::span<const char *const> instance_extensions() const = 0;
  /// The caller owns the surface. Throws `std::runtime_error` when there can be none.
  [[nodiscard]] virtual VkSurfaceKHR create(VkInstance instance) const = 0;
  /// In pixels, nothing while it cannot be seen. Any thread may ask.
  [[nodiscard]] virtual Size size() const = 0;
  /// False for a hidden window, which gets no signal from the display.
  [[nodiscard]] virtual bool follows_display() const = 0;
};

} // namespace switchport::host
