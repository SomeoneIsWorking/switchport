#pragma once

#include "switchport/nvn/astc_decoder.h"
#include "switchport/nvn/gpu_stream.h"
#include "switchport/nvn/image_addresses.h"
#include "switchport/nvn/pools.h"
#include "switchport/nvn/redrawn_pictures.h"
#include "switchport/nvn/texture_layout.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace switchport::nvn {

struct Image;

/// A texture by what it is and where it is stored. The program's texture objects point to one of these, which is
/// never freed: recorded commands may name a texture after the program finalized it.
struct TextureInfo {
  TextureInfo(TextureShape texture_shape, std::uint64_t texture_storage)
      : shape(texture_shape), layout(texture_shape), storage(texture_storage) {}

  TextureShape shape;
  TextureLayout layout;
  /// Pool identity and offset.
  std::uint64_t storage;
  Swizzle swizzle = kIdentitySwizzle;
  std::uint8_t reads_stencil = 0;
  /// The pool it was last initialized in, null once it is finalized.
  std::atomic<Pool *> pool{nullptr};
  std::atomic<std::uint64_t> offset{0};
  /// Grows when the program may have put new texels in the storage.
  std::atomic<std::uint32_t> revision{0};
  /// The renderer's image and the revision it last looked at; only its thread uses them.
  Image *image = nullptr;
  std::uint32_t seen_revision = 0;
};

/// What a view of an image is for.
enum class ViewUse : std::uint8_t {
  Sampled,
  Storage,
  Target,
  /// Only the levels and layers; copies need no view.
  Copy
};

struct ViewKey {
  TextureViewRecord view;
  Swizzle swizzle{};
  std::uint8_t reads_stencil = 0;
  ViewUse use = ViewUse::Sampled;
  NVNtextureTarget target = NVN_TEXTURE_TARGET_2D;
  NVNformat format = NVN_FORMAT_NONE;

  bool operator==(const ViewKey &) const = default;
};

/// Texels on the graphics card. Textures that only read the same storage differently share one.
struct Image {
  VkImage handle = VK_NULL_HANDLE;
  /// Tells images apart for good: a freed handle can come back.
  std::uint64_t serial = 0;
  VmaAllocation allocation = VK_NULL_HANDLE;
  VkFormat format = VK_FORMAT_UNDEFINED;
  VkExtent3D extent{};
  std::uint32_t levels = 1;
  std::uint32_t layers = 1;
  VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
  bool volume = false;
  bool is_storage = false;
  std::uint64_t storage = 0;
  std::uint64_t bytes = 0;
  std::uint64_t memory_bytes = 0;

  std::atomic<std::uint64_t> content{0};
  /// The ticket after which the program's memory holds what the GPU wrote.
  std::uint64_t returning = 0;
  std::uint64_t used = 0;
  std::uint64_t written = 0;
  /// The frame, or the flushes, at which the program's memory was last looked at.
  std::uint64_t checked = 0;
  /// Where the last write by the GPU, and the last one these texels show, stand among all writes.
  std::uint64_t last_write = 0;
  std::uint64_t shown_write = 0;
  bool in_main = false;
  /// Set when the port draws on this picture, with the revision the texels show.
  const RedrawnPicture *redrawn = nullptr;
  std::uint32_t redrawn_revision = 0;
  std::vector<std::pair<ViewKey, VkImageView>> views;
  std::vector<TextureInfo *> textures;
};

struct ResolvedView {
  VkImageView view = VK_NULL_HANDLE;
  VkExtent3D extent{};
  std::uint32_t first_level = 0;
  std::uint32_t first_layer = 0;
  std::uint32_t layers = 1;
};

/// All textures and the images behind them. Textures are named from any thread, images belong to the renderer's.
class ImageStore {
public:
  /// `leave_rendering` is called before commands that a render pass may not contain.
  ImageStore(const GpuDevice &device,
             GpuStream &stream,
             PoolStore &pools,
             ImageAddresses &addresses,
             std::function<void()> leave_rendering);
  ~ImageStore();
  ImageStore(const ImageStore &) = delete;
  ImageStore &operator=(const ImageStore &) = delete;

  /// The texture of a shape at a place in a pool; its texels count as new.
  TextureInfo *
  intern(const TextureShape &shape, Swizzle swizzle, std::uint8_t reads_stencil, Pool &pool, std::uint64_t offset);
  /// Physical pages changed under a virtual pool.
  void storage_changed(std::uint64_t storage, std::uint64_t size);
  /// The program gave a pool's memory back.
  void pool_gone(const Pool &pool);

  enum class Intent : std::uint8_t { Read, Write };
  /// The image of a texture, up to date and ready to be used by the next command.
  Image &use(TextureInfo &texture, Intent intent, bool as_storage = false);
  [[nodiscard]] ResolvedView view(TextureInfo &texture, const TextureViewRecord &view, ViewUse use);

  [[nodiscard]] RedrawnPictures &redrawn() {
    return redrawn_;
  }

  /// The format of a texture's image: plain RGBA for ASTC where the graphics card has none or the port redraws.
  [[nodiscard]] const FormatInfo &held_format(NVNformat format) const;
  [[nodiscard]] bool is_unpacked(NVNformat format) const {
    return &held_format(format) != &format_info(format);
  }
  /// The picture made of rows of ASTC blocks, ready for a copy to its image; rows of blocks are `row_bytes` apart.
  Transient unpack(NVNformat format,
                   const std::uint8_t *blocks,
                   std::size_t row_bytes,
                   std::size_t slice_bytes,
                   VkExtent3D extent,
                   const RedrawnPicture *redrawn = nullptr);

  /// Records what has to follow the batch's own commands: texels the program will read.
  void finish_batch();
  /// Once a frame: frees images nothing uses any more, and looks at the program's memory again.
  void next_frame();

  /// The image last used for a place in memory, or null.
  [[nodiscard]] Image *at(std::uint64_t storage) const;

  /// How many times the graphics card was told to write an image, and the images written after so many.
  [[nodiscard]] std::uint64_t writes() const {
    return writes_;
  }
  [[nodiscard]] std::vector<Image *> written_after(std::uint64_t writes) const;

  /// Grows when a texture got another image, so descriptors of it are stale.
  [[nodiscard]] std::uint64_t generation() const {
    return generation_;
  }
  [[nodiscard]] std::uint64_t image_bytes() const {
    return image_bytes_;
  }
  /// Textures that got new texels from the program's memory, and the time in ticks.
  [[nodiscard]] std::uint64_t uploads() const {
    return uploads_;
  }
  [[nodiscard]] std::uint64_t upload_ticks() const {
    return upload_ticks_;
  }

private:
  struct TextureKey {
    std::uint64_t storage;
    TextureShape shape;
    Swizzle swizzle;
    std::uint8_t reads_stencil;
    bool operator==(const TextureKey &) const = default;
  };
  struct TextureKeyHash {
    std::size_t operator()(const TextureKey &key) const;
  };

  Image &find_or_create(TextureInfo &texture, bool as_storage);
  Image *find_shared(const TextureInfo &texture) const;
  Image &create(TextureInfo &texture, bool as_storage);
  void make_storage(TextureInfo &texture, Image *&image);
  /// Takes an image without textures out of those a texture can find.
  void retire(const Image &image);
  void destroy(Image &image);
  /// The program may have written the storage since `image` last looked at it. Counts as a look.
  bool may_differ(const Pool &pool, const TextureInfo &texture, Image &image) const;
  void refresh(TextureInfo &texture, Image &image);
  void upload(TextureInfo &texture, Image &image, const std::uint8_t *texels);
  void clear(Image &image);
  /// Takes over what the GPU wrote to the same storage as a texture of another format or shape.
  void take_newer(const TextureInfo &texture, Image &image);
  void write_back(TextureInfo &texture, Image &image);
  [[nodiscard]] VkCommandBuffer commands_for(const Image &image, std::string_view work);
  [[nodiscard]] VkImageView create_view(const Image &image, const ViewKey &key, const ResolvedView &range) const;

  const GpuDevice &device_;
  GpuStream &stream_;
  PoolStore &pools_;
  ImageAddresses &addresses_;
  std::function<void()> leave_rendering_;
  AstcDecoder astc_;
  RedrawnPictures redrawn_;
  std::vector<std::uint8_t> blocks_;
  std::vector<std::uint8_t> texels_;

  mutable std::mutex textures_mutex_;
  std::unordered_map<TextureKey, std::unique_ptr<TextureInfo>, TextureKeyHash> textures_;
  std::multimap<std::uint64_t, TextureInfo *> by_storage_;

  std::multimap<std::uint64_t, std::unique_ptr<Image>> images_;
  /// Images whose textures got another one; the graphics card may still use them.
  std::vector<std::unique_ptr<Image>> replaced_;
  std::vector<std::pair<TextureInfo *, Image *>> to_write_back_;
  std::uint64_t image_bytes_ = 0;
  std::uint64_t frame_ = 1;
  std::uint64_t generation_ = 0;
  std::uint64_t next_serial_ = 1;
  std::uint64_t writes_ = 0;
  std::uint64_t uploads_ = 0;
  std::uint64_t upload_ticks_ = 0;
  std::vector<std::uint8_t> scratch_;
};

} // namespace switchport::nvn
