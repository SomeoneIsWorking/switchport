#pragma once

#include "switchport/nvn/commands.h"
#include "switchport/nvn/images.h"

namespace switchport::nvn {

/// Copies, fills and clears. The caller has closed rendering and ordered what came before.
class Transfers {
public:
  Transfers(GpuStream &stream, PoolStore &pools, ImageStore &images)
      : stream_(stream), pools_(pools), images_(images) {}

  void run(const CopyBuffer &command);
  void run(const CopyBufferTexture &command);
  void run(const CopyTexture &command);
  void run(const ClearBuffer &command);
  void run(const ClearTexture &command);
  void run(const UpdateBuffer &command);
  void run(const ReportValue &command);

private:
  struct Place {
    VkImage image = VK_NULL_HANDLE;
    VkImageSubresourceLayers layers{};
    VkOffset3D offset{};
    VkExtent3D extent{};
  };
  /// A region of a texture as Vulkan names it: `z` counts layers or slices.
  Place place(const TextureUse &use, const NVNcopyRegion &region, ImageStore::Intent intent);

  /// A copy to a texture whose image holds other texels than the program's.
  void copy_unpacked(const CopyBufferTexture &command,
                     const Place &where,
                     const PoolPlace &buffer,
                     std::uint64_t row_bytes,
                     std::uint64_t slice_bytes);

  GpuStream &stream_;
  PoolStore &pools_;
  ImageStore &images_;
};

} // namespace switchport::nvn
