#pragma once

#include "switchport/history/files.h"
#include "switchport/nvn/commands.h"
#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/formats.h"
#include "switchport/nvn/shader_sections.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace switchport::nvn {

/// The translator's numbers for what a shader reads a texture as.
enum SamplerKind : std::uint16_t {
  kSamplerNone = 0,
  kSampler1D = 1,
  kSamplerBuffer = 2,
  kSampler2D = 3,
  kSampler3D = 4,
  kSamplerCube = 5,
  kSamplerArray = 1 << 8,
  kSamplerMultisample = 1 << 9,
  kSamplerShadow = 1 << 10,
  /// Of a bound texture: its format holds integers, which a shader has to read as such.
  kSamplerSigned = 1 << 11,
  kSamplerUnsigned = 1 << 12,
};
[[nodiscard]] std::uint16_t sampler_kind(NVNtextureTarget target);

/// How a stage's texture slots are counted here: combined ones first, then textures bound apart from samplers.
inline constexpr std::uint32_t kTextureSlots = 256;
inline constexpr std::uint32_t kSeparateSlots = 128;
inline constexpr std::uint32_t kImageSlots = 8;

/// What is bound in a stage's slots, asked while a shader is chosen.
class BoundSlots {
public:
  virtual ~BoundSlots() = default;
  [[nodiscard]] virtual std::uint16_t texture_kind(std::uint32_t slot) const = 0;
  [[nodiscard]] virtual std::uint16_t image_kind(std::uint32_t slot) const = 0;
  [[nodiscard]] virtual std::uint8_t image_format(std::uint32_t slot) const = 0;
};

/// What a stage's slots held when it was translated.
struct SlotKinds final : BoundSlots {
  SlotKinds() = default;
  explicit SlotKinds(const BoundSlots &slots);
  [[nodiscard]] std::uint16_t texture_kind(std::uint32_t slot) const override {
    return textures.at(slot);
  }
  [[nodiscard]] std::uint16_t image_kind(std::uint32_t slot) const override {
    return images.at(slot);
  }
  [[nodiscard]] std::uint8_t image_format(std::uint32_t slot) const override {
    return image_formats.at(slot);
  }

  std::array<std::uint16_t, kTextureSlots> textures{};
  std::array<std::uint16_t, kImageSlots> images{};
  std::array<std::uint8_t, kImageSlots> image_formats{};
};

/// State outside a shader's code that its translation depends on.
struct ShaderState {
  std::array<std::uint8_t, kVertexAttributes> attributes{};
  std::array<std::uint8_t, kColorTargets> outputs{};
  std::uint32_t flags = 0;
  std::uint8_t topology = 0;
  float point_size = 1;
  /// Outputs the next stage reads and this one never writes; the hardware gives them (0, 0, 0, 1).
  VaryingMask unwritten{};

  enum Flag : std::uint32_t {
    kEarlyDepthTest = 1,
    kOriginUpperLeft = 2,
    kPointSizeFromShader = 4,
    kDualSourceBlend = 8
  };
  bool operator==(const ShaderState &) const = default;
};

enum class ResourceKind : std::uint8_t { UniformBuffer, StorageBuffer, Texture, Image };
/// One thing a translated shader reads and where the program names it.
struct ShaderResource {
  ResourceKind kind = ResourceKind::UniformBuffer;
  std::uint32_t binding = 0;
  /// Uniform buffers: the slot. Storage buffers: the uniform buffer that holds the address, at `offset`.
  std::uint32_t slot = 0;
  std::uint32_t offset = 0;
  bool is_written = false;
  /// Textures: byte offsets of the texture's and the sampler's handle words, and the buffers they are in.
  std::uint32_t texture_buffer = 0;
  std::uint32_t texture_offset = 0;
  std::uint32_t sampler_buffer = 0;
  std::uint32_t sampler_offset = 0;
  enum class SamplerSource : std::uint8_t { WithTexture, HandleWord, IdWord, Constant };
  SamplerSource sampler_source = SamplerSource::WithTexture;
  /// The slot the texture or image comes from, and what was in it when the shader was translated.
  std::optional<std::uint32_t> bound_slot;
  std::uint16_t bound_kind = kSamplerNone;
  /// What the shader reads it as, which a program may leave different from what it binds.
  std::uint16_t read_kind = kSamplerNone;
  std::uint8_t bound_format = 0;
  /// The translation would be another for another kind in the slot.
  bool depends_on_kind = false;
  /// Whether the translation is right for what is in the slots.
  [[nodiscard]] bool fits(const BoundSlots &slots) const;
};

struct ShaderVariant {
  /// One of the two, as the device was opened for; none when the driver refused it.
  VkShaderEXT handle = VK_NULL_HANDLE;
  VkShaderModule module = VK_NULL_HANDLE;
  [[nodiscard]] bool usable() const {
    return handle != VK_NULL_HANDLE || module != VK_NULL_HANDLE;
  }
  ShaderState state;
  /// The same in every run; 0 where nothing is remembered.
  std::uint64_t identity = 0;
  /// Prepared because it looked likely; nothing drew with it yet.
  bool foreseen = false;
  std::vector<ShaderResource> resources;
  /// Bytes of the descriptor set up to the last resource.
  std::uint32_t descriptor_bytes = 0;
  std::uint32_t output_map = 0;
  /// A fragment shader's: it can leave a pixel out or give it another depth.
  bool changes_coverage = false;
};

/// One stage's code as the program gave it.
struct ShaderCode {
  NVNshaderStage stage = NVN_SHADER_STAGE_VERTEX;
  std::uint64_t hash = 0;
  std::vector<std::uint8_t> code;
  std::vector<std::uint8_t> constants;
  std::array<std::int32_t, 3> workgroup{};
  std::int32_t shared_memory = 0;
  bool early_depth_test = false;
  VaryingMask reads{};
  VaryingMask writes{};

  /// The renderer's: translations so far, and the constants on the graphics card.
  std::vector<std::unique_ptr<ShaderVariant>> variants;
  GpuBuffer constants_buffer;
};

[[nodiscard]] constexpr VkShaderStageFlagBits vulkan_stage(NVNshaderStage stage) {
  switch (stage) {
  case NVN_SHADER_STAGE_FRAGMENT:
    return VK_SHADER_STAGE_FRAGMENT_BIT;
  case NVN_SHADER_STAGE_GEOMETRY:
    return VK_SHADER_STAGE_GEOMETRY_BIT;
  case NVN_SHADER_STAGE_TESS_CONTROL:
    return VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT;
  case NVN_SHADER_STAGE_TESS_EVALUATION:
    return VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;
  case NVN_SHADER_STAGE_COMPUTE:
    return VK_SHADER_STAGE_COMPUTE_BIT;
  default:
    return VK_SHADER_STAGE_VERTEX_BIT;
  }
}

/// The graphics stage that reads what this one writes; null after the last.
[[nodiscard]] const ShaderCode *stage_after(const std::array<ShaderCode *, kStages> &stages, NVNshaderStage stage);
/// What `next` reads that `code` never writes.
[[nodiscard]] VaryingMask unwritten_outputs(const ShaderCode &code, const ShaderCode *next);

struct ProgramInfo {
  /// By stage.
  std::array<ShaderCode *, kStages> stages{};
};

class ShaderHistory;

/// Every shader once, with its translations.
class ShaderStore {
public:
  ShaderStore(const GpuDevice &device, const DescriptorLayout &layout);
  ~ShaderStore();
  /// For maintainers: keeps every translation as a file. Call before the first shader.
  void write_to(std::filesystem::path folder) {
    folder_ = std::move(folder);
  }
  /// Called on any thread until `stop_preparing`; both may be empty.
  struct Prepared {
    /// Every translation once.
    std::function<void(const ShaderVariant &)> ready;
    /// Shaders that will be drawn with together: the identities by stage, 0 for one that is not used.
    std::function<void(const std::array<std::uint64_t, kStages> &)> together;
  };
  /// Prepares in the background what earlier runs with this file translated, and adds what this one does. With
  /// `foresees` also what the program put together and no run drew with yet.
  void remember(const history::Files &files, bool foresees, Prepared prepared);
  /// Prepares no more; the translations stay.
  void stop_preparing();
  ShaderStore(const ShaderStore &) = delete;
  ShaderStore &operator=(const ShaderStore &) = delete;

  /// A stage from its control section and code; null when they are not a shader.
  ShaderCode *intern(const std::uint8_t *control, const std::uint8_t *code);
  const ProgramInfo *add_program(const ProgramInfo &program);

  /// The translation that fits what is bound, made now if there is none; null when it cannot be translated.
  const ShaderVariant *find(ShaderCode &code, const ShaderState &state, const BoundSlots &slots);
  /// Empty when it has none.
  const GpuBuffer &constants(ShaderCode &code) const;
  /// A translation nobody else has: `destroy` takes it back.
  [[nodiscard]] std::unique_ptr<ShaderVariant>
  translate(const ShaderCode &code, const ShaderState &state, const BoundSlots &slots) const;
  /// The same for slots nobody bound yet: finds out what they will hold. Null when the code does not tell.
  [[nodiscard]] std::unique_ptr<ShaderVariant>
  foresee(const ShaderCode &code, const ShaderState &state, SlotKinds &slots) const;
  /// A compute shader of the port's own, with the bindings of the translated ones.
  [[nodiscard]] std::unique_ptr<ShaderVariant> make_compute(std::span<const std::uint32_t> words) const;
  void destroy(const ShaderVariant &variant) const;
  /// Those a draw waited for, and the time.
  [[nodiscard]] std::uint64_t translations() const {
    return translations_;
  }
  [[nodiscard]] std::uint64_t ticks() const {
    return ticks_;
  }

private:
  /// The translation without the driver's part: its code goes to `words`, which stays empty when there is none.
  /// `is_sure` for what is bound; else nothing is logged of slots that are unknown.
  [[nodiscard]] std::unique_ptr<ShaderVariant> read(const ShaderCode &code,
                                                    const ShaderState &state,
                                                    const BoundSlots &slots,
                                                    bool is_sure,
                                                    std::vector<std::uint32_t> &words) const;
  void write(const ShaderCode &code, std::span<const std::uint32_t> words) const;
  [[nodiscard]] VkResult
  create_object(ShaderVariant &variant, const ShaderCode &code, std::span<const std::uint32_t> words) const;
  void create(ShaderVariant &variant, const ShaderCode &code, std::span<const std::uint32_t> words) const;

  const GpuDevice &device_;
  const DescriptorLayout &layout_;
  std::filesystem::path folder_;
  std::uint64_t translations_ = 0;
  std::uint64_t ticks_ = 0;
  std::mutex mutex_;
  std::unordered_map<std::uint64_t, std::unique_ptr<ShaderCode>> codes_;
  std::vector<std::unique_ptr<ProgramInfo>> programs_;
  /// The last member: its threads use the others.
  std::unique_ptr<ShaderHistory> history_;
};

} // namespace switchport::nvn
