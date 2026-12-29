#pragma once

#include "switchport/host/pixel_size.h"

#include <volk.h>

#include <span>

namespace switchport::host {

/// The place on the host where presented pictures appear.
class PictureSurface {
public:
  using Size = PixelSize;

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
