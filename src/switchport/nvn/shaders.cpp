#include "switchport/nvn/shaders.h"
#include "switchport/nvn/shader_history.h"

#include "switchport/cpu/core.h"
#include "switchport/memory/content_hash.h"

#include <lucent/log.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <string>

namespace switchport::nvn {

namespace {

// The shader library's calls; managed/shaders holds the other side.
struct TranslationRequest {
  const std::uint8_t *code;
  const std::uint8_t *constants;
  std::int32_t code_bytes;
  std::int32_t constant_bytes;
  std::int32_t descriptor_set;
  std::int32_t is_compute;
  std::array<std::int32_t, 3> workgroup;
  std::int32_t shared_memory_bytes;
  std::int32_t local_memory_bytes;
  std::uint32_t host;
  std::uint32_t state;
  std::int32_t subgroup_size;
  std::int32_t storage_offset_alignment;
  std::int32_t gather_bias_bits;
  VaryingMask unwritten;
  std::uint8_t topology;
  std::int32_t tessellation_patch;
  std::int32_t tessellation_spacing;
  float point_size;
  std::array<std::uint8_t, 32> attributes;
  std::array<std::uint8_t, 8> outputs;
  std::array<std::uint16_t, kTextureSlots> textures;
  std::array<std::uint16_t, kImageSlots> images;
  std::array<std::uint8_t, kImageSlots> image_formats;
};
struct TranslatedBinding {
  std::int32_t kind;
  std::int32_t binding;
  std::int32_t slot;
  std::int32_t offset;
  std::int32_t is_written;
  std::int32_t sampler_type;
  std::int32_t format;
  std::int32_t handle_buffer;
  std::int32_t handle;
  std::int32_t array_length;
  std::int32_t depends_on_kind;
};
struct TranslationResult {
  const std::uint32_t *code;
  const TranslatedBinding *bindings;
  const char *messages;
  std::int32_t code_words;
  std::int32_t binding_count;
  std::int32_t fragment_output_map;
  std::int32_t stage;
};
extern "C" {
TranslationResult *sps_translate(const TranslationRequest *request);
void sps_free(TranslationResult *result);
int sps_last_error(char *buffer, int capacity);
}

enum HostFeature : std::uint32_t {
  kHostFragmentInterlock = 1,
  kHostFloat64 = 4,
  kHostSnormBufferTextures = 16,
  kHostLayerFromVertex = 32,
  kHostPreservesNan = 512,
};

constexpr std::int32_t kLocalMemory = 0x1000;

/// Looks for a discard or an own depth in SPIR-V.
bool changes_coverage(std::span<const std::uint32_t> words) {
  constexpr std::size_t kHeaderWords = 5;
  constexpr std::uint32_t kExecutionMode = 16;
  constexpr std::uint32_t kDepthReplacing = 12;
  constexpr std::uint32_t kKill = 252;
  constexpr std::uint32_t kTerminateInvocation = 4416;
  constexpr std::uint32_t kDemoteToHelperInvocation = 5380;
  for (std::size_t at = kHeaderWords; at < words.size();) {
    const std::uint32_t length = words[at] >> 16;
    const std::uint32_t operation = words[at] & 0xFFFF;
    if (length == 0) {
      break;
    }
    if (operation == kKill || operation == kTerminateInvocation || operation == kDemoteToHelperInvocation ||
        (operation == kExecutionMode && length > 2 && at + 2 < words.size() && words[at + 2] == kDepthReplacing)) {
      return true;
    }
    at += length;
  }
  return false;
}

VkShaderStageFlags stages_after(NVNshaderStage stage) {
  switch (stage) {
  case NVN_SHADER_STAGE_VERTEX:
    return VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT | VK_SHADER_STAGE_GEOMETRY_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  case NVN_SHADER_STAGE_TESS_CONTROL:
    return VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT;
  case NVN_SHADER_STAGE_TESS_EVALUATION:
    return VK_SHADER_STAGE_GEOMETRY_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  case NVN_SHADER_STAGE_GEOMETRY:
    return VK_SHADER_STAGE_FRAGMENT_BIT;
  default:
    return 0;
  }
}

/// Only the state a stage's translation can see.
ShaderState relevant(const ShaderCode &code, const ShaderState &state) {
  ShaderState result;
  result.flags = state.flags & ShaderState::kOriginUpperLeft;
  if (code.stage == NVN_SHADER_STAGE_VERTEX) {
    result.attributes = state.attributes;
    result.topology = state.topology == 0 ? 0 : 3;
    result.point_size = state.topology == 0 ? state.point_size : 1;
    result.flags |= state.flags & ShaderState::kPointSizeFromShader;
  } else if (code.stage == NVN_SHADER_STAGE_GEOMETRY) {
    result.topology = state.topology;
  } else if (code.stage == NVN_SHADER_STAGE_FRAGMENT) {
    result.outputs = state.outputs;
    result.flags |= state.flags & ShaderState::kDualSourceBlend;
    result.flags |= code.early_depth_test ? ShaderState::kEarlyDepthTest : 0;
  } else if (code.stage == NVN_SHADER_STAGE_COMPUTE) {
    result.flags = 0;
  }
  if (code.stage != NVN_SHADER_STAGE_FRAGMENT && code.stage != NVN_SHADER_STAGE_COMPUTE) {
    result.unwritten = state.unwritten;
  }
  return result;
}

constexpr std::uint32_t kDriverHandleBuffer = 2;

/// Unpacks the translator's name for a texture: word offsets of its handle and, apart, of its sampler's.
void name_handles(ShaderResource &resource, std::int32_t handle, std::int32_t buffers) {
  resource.texture_offset = static_cast<std::uint32_t>(handle & 0x3FFF) * 4;
  resource.sampler_offset = static_cast<std::uint32_t>(handle >> 14 & 0x3FFF) * 4;
  resource.texture_buffer = buffers < 0 ? kDriverHandleBuffer : static_cast<std::uint32_t>(buffers & 0xFFFF);
  const std::uint32_t high = buffers < 0 ? 0 : static_cast<std::uint32_t>(buffers) >> 16;
  resource.sampler_buffer = high == 0 ? resource.texture_buffer : high - 1;
  switch (static_cast<std::uint32_t>(handle) >> 28) {
  case 1:
    resource.sampler_source = ShaderResource::SamplerSource::HandleWord;
    break;
  case 2:
    resource.sampler_source = ShaderResource::SamplerSource::IdWord;
    break;
  case 3:
    resource.sampler_source = ShaderResource::SamplerSource::Constant;
    resource.sampler_offset /= 4;
    break;
  default:
    break;
  }
}

/// The slot whose handle the texture or image is read through; none when the program's own buffer holds it.
std::optional<std::uint32_t> slot_of(const ShaderResource &resource) {
  if (resource.texture_buffer != kDriverHandleBuffer) {
    return std::nullopt;
  }
  if (resource.kind == ResourceKind::Image) {
    return (resource.texture_offset - 0x120) / 8;
  }
  return resource.texture_offset >= 0x168 ? kSeparateSlots + (resource.texture_offset - 0x168) / 8
                                          : (resource.texture_offset - 0x20) / 8;
}

} // namespace

std::uint16_t sampler_kind(NVNtextureTarget target) {
  switch (target) {
  case NVN_TEXTURE_TARGET_1D:
    return kSampler1D;
  case NVN_TEXTURE_TARGET_1D_ARRAY:
    return kSampler1D | kSamplerArray;
  case NVN_TEXTURE_TARGET_3D:
    return kSampler3D;
  case NVN_TEXTURE_TARGET_2D_ARRAY:
    return kSampler2D | kSamplerArray;
  case NVN_TEXTURE_TARGET_2D_MULTISAMPLE:
    return kSampler2D | kSamplerMultisample;
  case NVN_TEXTURE_TARGET_2D_MULTISAMPLE_ARRAY:
    return kSampler2D | kSamplerMultisample | kSamplerArray;
  case NVN_TEXTURE_TARGET_CUBEMAP:
    return kSamplerCube;
  case NVN_TEXTURE_TARGET_CUBEMAP_ARRAY:
    return kSamplerCube | kSamplerArray;
  case NVN_TEXTURE_TARGET_BUFFER:
    return kSamplerBuffer;
  default:
    return kSampler2D;
  }
}

bool ShaderResource::fits(const BoundSlots &slots) const {
  if (!bound_slot) {
    return true;
  }
  if (kind == ResourceKind::Image) {
    const std::uint16_t image = slots.image_kind(*bound_slot);
    return image == kSamplerNone || (image == bound_kind && bound_format == slots.image_format(*bound_slot));
  }
  const std::uint16_t texture = slots.texture_kind(*bound_slot);
  constexpr std::uint16_t kIntegers = kSamplerSigned | kSamplerUnsigned;
  // Nothing bound reads as a null texture of any kind.
  return texture == kSamplerNone || texture == bound_kind ||
         (!depends_on_kind && (texture & kIntegers) == (bound_kind & kIntegers));
}

const ShaderCode *stage_after(const std::array<ShaderCode *, kStages> &stages, NVNshaderStage stage) {
  constexpr std::array kOrder{NVN_SHADER_STAGE_VERTEX,
                              NVN_SHADER_STAGE_TESS_CONTROL,
                              NVN_SHADER_STAGE_TESS_EVALUATION,
                              NVN_SHADER_STAGE_GEOMETRY,
                              NVN_SHADER_STAGE_FRAGMENT};
  const auto place = std::ranges::find(kOrder, stage);
  if (place == kOrder.end()) {
    return nullptr;
  }
  const auto next = std::find_if(place + 1, kOrder.end(), [&](NVNshaderStage each) {
    return stages.at(each) != nullptr;
  });
  return next == kOrder.end() ? nullptr : stages.at(*next);
}

VaryingMask unwritten_outputs(const ShaderCode &code, const ShaderCode *next) {
  VaryingMask result{};
  if (next != nullptr) {
    std::ranges::transform(next->reads, code.writes, result.begin(), [](std::uint32_t read, std::uint32_t written) {
      return read & ~written;
    });
  }
  return result;
}

SlotKinds::SlotKinds(const BoundSlots &slots) {
  for (std::uint32_t slot = 0; slot < kTextureSlots; ++slot) {
    textures.at(slot) = slots.texture_kind(slot);
  }
  for (std::uint32_t slot = 0; slot < kImageSlots; ++slot) {
    images.at(slot) = slots.image_kind(slot);
    image_formats.at(slot) = slots.image_format(slot);
  }
}

ShaderStore::ShaderStore(const GpuDevice &device, const DescriptorLayout &layout) : device_(device), layout_(layout) {}

ShaderStore::~ShaderStore() {
  if (history_ != nullptr) {
    for (const auto &variant : history_->end()) {
      destroy(*variant);
    }
  }
  for (const auto &[hash, code] : codes_) {
    for (const auto &variant : code->variants) {
      destroy(*variant);
    }
  }
}

void ShaderStore::stop_preparing() {
  if (history_ != nullptr) {
    history_->stop();
  }
}

void ShaderStore::remember(const history::Files &files, bool foresees, Prepared prepared) {
  if (files.own.empty()) {
    return;
  }
  ShaderHistory::Calls calls{
      .translate =
          [this](const ShaderCode &code, const ShaderState &state, const BoundSlots &slots) {
            return translate(code, state, slots);
          },
      .foresee = {},
      .ready = std::move(prepared.ready),
      .together = std::move(prepared.together),
  };
  if (foresees) {
    calls.foresee = [this](const ShaderCode &code, const ShaderState &state, SlotKinds &slots) {
      return foresee(code, state, slots);
    };
  }
  history_ = std::make_unique<ShaderHistory>(files, std::move(calls));
}

ShaderCode *ShaderStore::intern(const std::uint8_t *control, const std::uint8_t *code) {
  const std::optional<ShaderSections> sections = read_shader(control, code);
  if (!sections) {
    return nullptr;
  }
  std::uint64_t hash = memory::content_hash(code, shader_code_bytes(control));
  const std::span<const std::uint8_t> settings = shader_settings(control);
  hash = memory::content_hash(settings.data(), settings.size(), hash);

  const std::lock_guard lock(mutex_);
  auto &known = codes_[hash];
  if (known != nullptr) {
    return known.get();
  }
  known = std::make_unique<ShaderCode>();
  known->hash = hash;
  known->stage = sections->stage;
  known->code.assign(sections->code.begin(), sections->code.end());
  known->code.resize((known->code.size() + 7) / 8 * 8);
  known->constants.assign(sections->constants.begin(), sections->constants.end());
  known->reads = sections->reads;
  known->writes = sections->writes;
  known->workgroup = sections->workgroup;
  known->shared_memory = sections->shared_memory;
  known->early_depth_test = sections->early_depth_test;
  lucent::debug("first", "{} loaded {} {:016x}", cpu::system_tick(), static_cast<int>(known->stage), hash);
  if (history_ != nullptr) {
    history_->loaded(*known);
  }
  return known.get();
}

const ProgramInfo *ShaderStore::add_program(const ProgramInfo &program) {
  const std::lock_guard lock(mutex_);
  for (const auto &each : programs_) {
    if (each->stages == program.stages) {
      return each.get();
    }
  }
  if (history_ != nullptr) {
    history_->joined(program);
  }
  return programs_.emplace_back(std::make_unique<ProgramInfo>(program)).get();
}

const GpuBuffer &ShaderStore::constants(ShaderCode &code) const {
  if (!code.constants_buffer && !code.constants.empty()) {
    code.constants_buffer =
        GpuBuffer(device_, code.constants.size(), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, GpuBuffer::Access::Upload);
    std::memcpy(code.constants_buffer.mapped(), code.constants.data(), code.constants.size());
  }
  return code.constants_buffer;
}

const ShaderVariant *ShaderStore::find(ShaderCode &code, const ShaderState &state, const BoundSlots &slots) {
  const ShaderState wanted = relevant(code, state);
  const auto known = [&]() -> ShaderVariant * {
    const auto found = std::ranges::find_if(code.variants, [&](const auto &variant) {
      return variant->state == wanted && std::ranges::all_of(variant->resources, [&](const ShaderResource &resource) {
               return resource.fits(slots);
             });
    });
    return found == code.variants.end() ? nullptr : found->get();
  };
  ShaderVariant *variant = known();
  if (variant == nullptr && history_ != nullptr) {
    std::ranges::move(history_->take(code.hash), std::back_inserter(code.variants));
    variant = known();
  }
  if (variant == nullptr) {
    ++translations_;
    const std::uint64_t begin = cpu::system_tick();
    variant = code.variants.emplace_back(translate(code, wanted, slots)).get();
    ticks_ += cpu::system_tick() - begin;
    if (history_ != nullptr) {
      history_->add(code, *variant, SlotKinds(slots));
    }
  } else if (variant->foreseen) {
    history_->add(code, *variant, SlotKinds(slots));
  }
  return variant->usable() ? variant : nullptr;
}

std::unique_ptr<ShaderVariant>
ShaderStore::translate(const ShaderCode &code, const ShaderState &state, const BoundSlots &slots) const {
  std::vector<std::uint32_t> words;
  const std::uint64_t begin = cpu::system_tick();
  auto variant = read(code, state, slots, true, words);
  const std::uint64_t translated = cpu::system_tick();
  if (!words.empty()) {
    write(code, words);
    create(*variant, code, words);
    lucent::debug("first",
                  "{} shader {} {:016x} {} {}",
                  cpu::system_tick(),
                  static_cast<int>(code.stage),
                  code.hash,
                  translated - begin,
                  cpu::system_tick() - translated);
  }
  return variant;
}

std::unique_ptr<ShaderVariant>
ShaderStore::foresee(const ShaderCode &code, const ShaderState &state, SlotKinds &slots) const {
  const ShaderState wanted = relevant(code, state);
  std::vector<std::uint32_t> words;
  // The translator asks where a buffer is possible, and takes the shader's word for the rest.
  slots.textures.fill(kSamplerBuffer);
  const auto unsure = read(code, wanted, slots, false, words);
  const bool has_images = std::ranges::any_of(unsure->resources, [](const ShaderResource &resource) {
    return resource.kind == ResourceKind::Image && resource.bound_slot;
  });
  // The format of an image is nowhere in the code.
  if (words.empty() || has_images) {
    return nullptr;
  }
  slots = ShaderForesight::slots(unsure->resources);
  words.clear();
  auto variant = read(code, wanted, slots, false, words);
  if (!words.empty()) {
    create(*variant, code, words);
  }
  return variant;
}

std::unique_ptr<ShaderVariant> ShaderStore::read(const ShaderCode &code,
                                                 const ShaderState &state,
                                                 const BoundSlots &slots,
                                                 bool is_sure,
                                                 std::vector<std::uint32_t> &words) const {
  auto variant = std::make_unique<ShaderVariant>();
  variant->state = state;
  TranslationRequest request{};
  request.code = code.code.data();
  request.constants = code.constants.data();
  request.code_bytes = static_cast<std::int32_t>(code.code.size());
  request.constant_bytes = static_cast<std::int32_t>(code.constants.size());
  request.is_compute = code.stage == NVN_SHADER_STAGE_COMPUTE ? 1 : 0;
  request.descriptor_set = request.is_compute != 0 ? 1 : 1 + static_cast<std::int32_t>(code.stage);
  request.workgroup = code.workgroup;
  request.shared_memory_bytes = code.shared_memory;
  request.local_memory_bytes = kLocalMemory;
  request.host = (device_.computes_doubles() ? kHostFloat64 : 0) | (device_.preserves_nan() ? kHostPreservesNan : 0) |
                 kHostSnormBufferTextures | kHostLayerFromVertex;
  request.state = state.flags;
  request.subgroup_size = static_cast<std::int32_t>(device_.subgroup_size());
  request.storage_offset_alignment = static_cast<std::int32_t>(device_.limits().minStorageBufferOffsetAlignment);
  request.gather_bias_bits = 0;
  request.unwritten = state.unwritten;
  request.topology = state.topology;
  request.tessellation_patch = 1;
  request.point_size = state.point_size;
  request.attributes = state.attributes;
  request.outputs = state.outputs;
  for (std::uint32_t slot = 0; slot < kTextureSlots; ++slot) {
    request.textures.at(slot) = slots.texture_kind(slot);
  }
  for (std::uint32_t slot = 0; slot < kImageSlots; ++slot) {
    request.images.at(slot) = slots.image_kind(slot);
    request.image_formats.at(slot) = slots.image_format(slot);
  }
  TranslationResult *result = sps_translate(&request);
  if (result == nullptr) {
    std::array<char, 4096> text{};
    const int length =
        std::clamp(sps_last_error(text.data(), static_cast<int>(text.size())), 0, static_cast<int>(text.size()));
    lucent::error("shader",
                  "{:016x} (stage {}) cannot be translated: {}",
                  code.hash,
                  static_cast<int>(code.stage),
                  std::string_view(text.data(), static_cast<std::size_t>(length)));
    return variant;
  }
  if (is_sure && *result->messages != '\0') {
    lucent::info("shader", "{:016x} (stage {}): {}", code.hash, static_cast<int>(code.stage), result->messages);
  }
  for (const TranslatedBinding &binding :
       std::span(result->bindings, static_cast<std::size_t>(result->binding_count))) {
    ShaderResource resource;
    resource.kind = static_cast<ResourceKind>(binding.kind);
    resource.binding = static_cast<std::uint32_t>(binding.binding);
    resource.slot = static_cast<std::uint32_t>(binding.slot);
    resource.offset = static_cast<std::uint32_t>(binding.offset);
    resource.is_written = binding.is_written != 0;
    if (binding.binding == 0) {
      continue;
    }
    if (resource.kind == ResourceKind::Texture || resource.kind == ResourceKind::Image) {
      name_handles(resource, binding.handle, binding.handle_buffer);
      resource.read_kind = static_cast<std::uint16_t>(binding.sampler_type & ~kSamplerShadow);
      resource.bound_slot = slot_of(resource);
      if (resource.bound_slot) {
        const bool image = resource.kind == ResourceKind::Image;
        const std::uint32_t slot = *resource.bound_slot;
        resource.bound_kind = image ? slots.image_kind(slot) : slots.texture_kind(slot);
        resource.bound_format = image ? slots.image_format(slot) : 0;
        resource.depends_on_kind = image || binding.depends_on_kind != 0;
      }
      if (binding.array_length != 1) {
        lucent::error(
            "shader", "{:016x} reads an array of {} textures, which is not supported", code.hash, binding.array_length);
      }
    }
    variant->descriptor_bytes = std::max(variant->descriptor_bytes,
                                         layout_.offset(resource.binding) + layout_.descriptor_bytes(resource.binding));
    variant->resources.push_back(resource);
  }
  variant->output_map = static_cast<std::uint32_t>(result->fragment_output_map);
  words.assign(result->code, result->code + result->code_words);
  variant->changes_coverage = changes_coverage(words);
  sps_free(result);
  return variant;
}

void ShaderStore::write(const ShaderCode &code, std::span<const std::uint32_t> words) const {
  if (folder_.empty()) {
    return;
  }
  const std::string name =
      std::format("{:016x}-{}.{}.spv", code.hash, static_cast<int>(code.stage), code.variants.size());
  std::ofstream(folder_ / name, std::ios::binary)
      .write(reinterpret_cast<const char *>(words.data()), static_cast<std::streamsize>(words.size_bytes()));
}

std::unique_ptr<ShaderVariant> ShaderStore::make_compute(std::span<const std::uint32_t> words) const {
  ShaderCode code;
  code.stage = NVN_SHADER_STAGE_COMPUTE;
  auto variant = std::make_unique<ShaderVariant>();
  create(*variant, code, words);
  return variant;
}

void ShaderStore::destroy(const ShaderVariant &variant) const {
  if (uses_pipelines(device_.shader_use())) {
    vkDestroyShaderModule(device_.handle(), variant.module, nullptr);
  } else {
    vkDestroyShaderEXT(device_.handle(), variant.handle, nullptr);
  }
}

VkResult
ShaderStore::create_object(ShaderVariant &variant, const ShaderCode &code, std::span<const std::uint32_t> words) const {
  const VkShaderCreateInfoEXT info{.sType = VK_STRUCTURE_TYPE_SHADER_CREATE_INFO_EXT,
                                   .pNext = nullptr,
                                   .flags = 0,
                                   .stage = vulkan_stage(code.stage),
                                   .nextStage = stages_after(code.stage),
                                   .codeType = VK_SHADER_CODE_TYPE_SPIRV_EXT,
                                   .codeSize = words.size_bytes(),
                                   .pCode = words.data(),
                                   .pName = "main",
                                   .setLayoutCount = DescriptorLayout::kSets,
                                   .pSetLayouts = layout_.sets().data(),
                                   .pushConstantRangeCount = 0,
                                   .pPushConstantRanges = nullptr,
                                   .pSpecializationInfo = nullptr};
  return vkCreateShadersEXT(device_.handle(), 1, &info, nullptr, &variant.handle);
}

void ShaderStore::create(ShaderVariant &variant, const ShaderCode &code, std::span<const std::uint32_t> words) const {
  const VkShaderModuleCreateInfo info{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                      .pNext = nullptr,
                                      .flags = 0,
                                      .codeSize = words.size_bytes(),
                                      .pCode = words.data()};
  const VkResult result = uses_pipelines(device_.shader_use())
                              ? vkCreateShaderModule(device_.handle(), &info, nullptr, &variant.module)
                              : create_object(variant, code, words);
  if (result != VK_SUCCESS) {
    lucent::error(
        "shader", "{:016x}: the graphics driver refused the shader ({})", code.hash, static_cast<int>(result));
    variant.handle = VK_NULL_HANDLE;
    variant.module = VK_NULL_HANDLE;
  }
}

} // namespace switchport::nvn
