// Textures of several shapes in the same memory, on the real graphics card.

#include "switchport/nvn/image_addresses.h"
#include "switchport/nvn/images.h"
#include "switchport/timeline/timeline.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <memory>
#include <string>
#include <vector>

namespace switchport::nvn {

namespace {

struct alignas(4096) PoolMemory {
  std::array<std::uint8_t, 1U << 20U> bytes{};
};

bool holds(bool result, const char *what) {
  std::printf("%s: %s\n", result ? "holds" : "FAILS", what);
  return result;
}

TextureShape square(std::uint32_t side) {
  return {.format = NVN_FORMAT_RGBA8, .width = side, .height = side, .depth = 1};
}

/// A texture that shaders write gets another image; the one it had may not stand for the memory any more.
bool replaced_image_is_not_found(const GpuDevice &device) {
  constexpr Swizzle kPlain{};
  Timeline timeline;
  GpuStream stream(device,
                   timeline,
                   {.address =
                        [](VkDeviceAddress) {
                          return std::string();
                        },
                    .written =
                        [] {
                          return std::vector<std::string>{};
                        }});
  const auto memory = std::make_unique<PoolMemory>();
  PoolStore pools(device);
  ImageAddresses addresses(device);
  ImageStore images(device, stream, pools, addresses, [] {});
  Pool *pool = pools.create(memory->bytes.data(),
                            memory->bytes.size(),
                            NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_GPU_CACHED);
  TextureInfo *large = images.intern(square(128), kPlain, 0, *pool, 0);
  TextureInfo *small = images.intern(square(64), kPlain, 0, *pool, 0);
  using Intent = ImageStore::Intent;
  const Image *first = &images.use(*large, Intent::Write);
  const Image *written = &images.use(*large, Intent::Write, true);
  const Image *other = &images.use(*small, Intent::Write);
  const bool apart = written != first && other != written && other != first && images.at(pool->identity) != first;
  const bool kept = &images.use(*large, Intent::Read) == written;
  stream.submit();
  images.next_frame();
  device.wait_idle();
  return holds(apart && kept, "an image that was replaced is not found by a texture of another size");
}

} // namespace

} // namespace switchport::nvn

int main() {
  constexpr std::array kExtensions = {VK_KHR_SURFACE_EXTENSION_NAME};
  try {
    const switchport::nvn::GpuDevice device(kExtensions);
    return switchport::nvn::replaced_image_is_not_found(device) ? 0 : 1;
  } catch (const std::exception &error) {
    std::printf("no graphics card to test with: %s\n", error.what());
    return 1;
  }
}
