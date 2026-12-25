#include "switchport/nvn/bindings.h"

#include <lucent/log.h>

#include <algorithm>
#include <cstring>

namespace switchport::nvn {

namespace {

constexpr std::uint64_t kLargestUniform = 0x10000;
constexpr std::uint64_t kTextureIdMask = 0xFFFFF;
constexpr unsigned kSamplerShift = 20;

// NVN's own uniform buffers: 0 holds the driver's values, 1 the shader's constants, 2 handles; the program's follow.
constexpr std::uint32_t kDriverBuffer = 0;
constexpr std::uint32_t kConstantsBuffer = 1;
constexpr std::uint32_t kHandleBuffer = 2;
constexpr std::uint32_t kFirstProgramBuffer = 3;
constexpr std::uint32_t kDriverBufferBytes = 0xA00;
constexpr std::uint32_t kHandleTableBytes = 0x568 + 8 * 128;

constexpr std::uint32_t kTextureHandles = 0x20;
constexpr std::uint32_t kImageHandles = 0x120;
constexpr std::uint32_t kSeparateTextureHandles = 0x168;
constexpr std::uint32_t kSeparateSamplerHandles = 0x568;

/// Where the driver's values list a stage's storage buffers: 16 bytes each, address then size.
constexpr std::uint32_t storage_table(NVNshaderStage stage) {
  switch (stage) {
  case NVN_SHADER_STAGE_TESS_EVALUATION:
  case NVN_SHADER_STAGE_COMPUTE:
    return 0x310;
  case NVN_SHADER_STAGE_GEOMETRY:
    return 0x410;
  case NVN_SHADER_STAGE_FRAGMENT:
    return 0x510;
  case NVN_SHADER_STAGE_TESS_CONTROL:
    return 0x210;
  default:
    return 0x110;
  }
}
constexpr std::uint32_t kStorageEntryBytes = 16;
constexpr std::uint32_t kComputeGroupCounts = 0x200;
constexpr std::uint32_t kComputeUniformTable = 0x210;

NVNtextureTarget target_of(const TextureDescriptor &texture) {
  return (texture.view.set & TextureViewRecord::kTarget) != 0 ? static_cast<NVNtextureTarget>(texture.view.target)
                                                              : texture.texture->shape.target;
}
NVNformat format_of(const TextureDescriptor &texture) {
  return (texture.view.set & TextureViewRecord::kFormat) != 0 ? static_cast<NVNformat>(texture.view.format)
                                                              : texture.texture->shape.format;
}

template <typename Slots, typename Command> void store(Slots &slots, const Command &command) {
  for (std::uint32_t i = 0; i < command.count && command.first + i < slots.size(); ++i) {
    slots.at(command.first + i) = trailing(command)[i];
  }
}

} // namespace

/// Answers what a stage's slots hold from the handles bound to it.
class Bindings::Slots final : public BoundSlots {
public:
  Slots(const Bindings &bindings, const Stage &stage) : bindings_(bindings), stage_(stage) {}

  [[nodiscard]] std::uint16_t texture_kind(std::uint32_t slot) const override {
    const std::uint64_t handle = slot >= kSeparateSlots          ? stage_.separate_textures.at(slot - kSeparateSlots)
                                 : slot < stage_.textures.size() ? stage_.textures.at(slot)
                                                                 : 0;
    const TextureDescriptor *texture = bindings_.texture(handle);
    return texture == nullptr ? kSamplerNone : sampler_kind(target_of(*texture));
  }
  [[nodiscard]] std::uint16_t image_kind(std::uint32_t slot) const override {
    const TextureDescriptor *texture = bindings_.texture(stage_.images.at(slot));
    return texture == nullptr ? kSamplerNone : sampler_kind(target_of(*texture));
  }
  [[nodiscard]] std::uint8_t image_format(std::uint32_t slot) const override {
    const TextureDescriptor *texture = bindings_.texture(stage_.images.at(slot));
    return texture == nullptr ? 0 : format_info(format_of(*texture)).image_format;
  }

private:
  const Bindings &bindings_;
  const Stage &stage_;
};

Bindings::Bindings(const GpuDevice &device,
                   const DescriptorLayout &layout,
                   GpuStream &stream,
                   PoolStore &pools,
                   ImageStore &images,
                   ShaderStore &shaders,
                   FrameTrace &trace)
    : device_(device), layout_(layout), stream_(stream), pools_(pools), images_(images), shaders_(shaders),
      trace_(trace), samplers_(device), no_sampler_(samplers_.intern({})->handle) {}

void Bindings::forget() {
  for (Stage &stage : stages_) {
    stage.dirty = true;
  }
  vertex_buffers_changed_ = true;
  descriptor_buffer_ = 0;
}

void Bindings::take(const BindBuffers &command) {
  if (command.kind == BufferKind::Vertex) {
    store(vertex_buffers_, command);
    vertex_buffers_changed_ = true;
    return;
  }
  if (command.stage >= kStages) {
    return;
  }
  Stage &stage = stages_.at(command.stage);
  if (command.kind == BufferKind::Uniform) {
    store(stage.uniform, command);
  } else {
    store(stage.storage, command);
  }
  stage.dirty = true;
}

void Bindings::take(const BindHandles &command) {
  if (command.stage >= kStages) {
    return;
  }
  Stage &stage = stages_.at(command.stage);
  switch (command.kind) {
  case HandleKind::Texture:
    store(stage.textures, command);
    break;
  case HandleKind::Image:
    store(stage.images, command);
    break;
  case HandleKind::SeparateTexture:
    store(stage.separate_textures, command);
    break;
  case HandleKind::SeparateSampler:
    store(stage.separate_samplers, command);
    break;
  }
  stage.dirty = true;
}

void Bindings::take(const SetDescriptorPool &command) {
  const auto *memory = reinterpret_cast<const std::uint8_t *>(command.address); // NOLINT(performance-no-int-to-ptr)
  if (command.samplers) {
    sampler_pool_ = reinterpret_cast<const SamplerDescriptor *>(memory);
  } else {
    texture_pool_ = reinterpret_cast<const TextureDescriptor *>(memory);
  }
  for (Stage &stage : stages_) {
    stage.dirty = true;
  }
}

const TextureDescriptor *Bindings::texture(std::uint64_t handle) const {
  if (handle == 0 || texture_pool_ == nullptr) {
    return nullptr;
  }
  const TextureDescriptor *texture = texture_pool_ + (handle & kTextureIdMask);
  return texture->texture == nullptr ? nullptr : texture;
}

const SamplerInfo *Bindings::sampler(std::uint64_t handle) const {
  return sampler_pool_ == nullptr ? nullptr : sampler_pool_[handle >> kSamplerShift & 0xFFF].sampler;
}

std::uint64_t Bindings::clamp(VkDeviceAddress address, std::uint64_t size) const {
  const auto place = pools_.find(address);
  return place ? std::min(size, place->left()) : 0;
}

Transient Bindings::take_descriptors(std::uint32_t bytes) {
  const Transient memory =
      stream_.descriptors().take(bytes, device_.descriptor_sizes().descriptorBufferOffsetAlignment);
  if (memory.address - memory.offset != descriptor_buffer_) {
    // Sets are found by offset, so those in the last piece have to be written again.
    for (Stage &stage : stages_) {
      stage.dirty = true;
    }
    descriptor_buffer_ = memory.address - memory.offset;
  }
  return memory;
}

std::uint64_t Bindings::write_support_set(VkDeviceAddress address, std::uint64_t size) {
  const Transient memory =
      take_descriptors(static_cast<std::uint32_t>(device_.descriptor_sizes().robustUniformBufferDescriptorSize));
  const VkDescriptorAddressInfoEXT place{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_ADDRESS_INFO_EXT,
                                         .pNext = nullptr,
                                         .address = address,
                                         .range = size,
                                         .format = VK_FORMAT_UNDEFINED};
  VkDescriptorGetInfoEXT info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT,
                              .pNext = nullptr,
                              .type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                              .data = {}};
  info.data.pUniformBuffer = &place;
  vkGetDescriptorEXT(
      device_.handle(), &info, device_.descriptor_sizes().robustUniformBufferDescriptorSize, memory.data);
  return memory.offset;
}

Bindings::Set Bindings::prepare(NVNshaderStage which,
                                ShaderCode &code,
                                const ShaderState &state,
                                const std::array<std::uint32_t, 3> &groups) {
  Stage &stage = stages_.at(which);
  const ShaderVariant *variant = shaders_.find(code, state, Slots(*this, stage));
  if (variant == nullptr) {
    return {};
  }
  if (variant != stage.variant) {
    stage.variant = variant;
    stage.dirty = true;
  }
  if (seen_generation_ != images_.generation()) {
    seen_generation_ = images_.generation();
    for (Stage &each : stages_) {
      each.dirty = true;
    }
  }
  if (!stage.dirty) {
    return {.variant = variant, .offset = stage.set_offset, .changed = false};
  }
  const Transient memory = take_descriptors(std::max(variant->descriptor_bytes, 1U));
  describe(stage, *variant, code, memory.data, groups);
  stage.set_offset = memory.offset;
  // An address taken from the program's own buffers can change without a bind.
  stage.dirty = std::ranges::any_of(variant->resources, [](const ShaderResource &resource) {
    return resource.kind == ResourceKind::StorageBuffer && resource.slot != kDriverBuffer;
  });
  return {.variant = variant, .offset = stage.set_offset, .changed = true};
}

void Bindings::describe(Stage &stage,
                        const ShaderVariant &variant,
                        ShaderCode &code,
                        std::uint8_t *set,
                        const std::array<std::uint32_t, 3> &groups) {
  for (const ShaderResource &resource : variant.resources) {
    switch (resource.kind) {
    case ResourceKind::UniformBuffer:
      describe_uniform(stage, resource, code, set, groups);
      break;
    case ResourceKind::StorageBuffer:
      describe_storage(stage, resource, code.stage, set);
      break;
    case ResourceKind::Texture:
      describe_texture(stage, resource, set);
      break;
    case ResourceKind::Image:
      describe_image(stage, resource, set);
      break;
    }
  }
}

void Bindings::write(std::uint8_t *set, std::uint32_t binding, const VkDescriptorGetInfoEXT &info) const {
  vkGetDescriptorEXT(device_.handle(), &info, layout_.descriptor_bytes(binding), set + layout_.offset(binding));
}

void Bindings::write_buffer(
    std::uint8_t *set, std::uint32_t binding, VkDeviceAddress address, std::uint64_t size, VkFormat format) const {
  const VkDescriptorAddressInfoEXT place{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_ADDRESS_INFO_EXT,
                                         .pNext = nullptr,
                                         .address = address,
                                         .range = size,
                                         .format = format};
  VkDescriptorGetInfoEXT info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT,
                              .pNext = nullptr,
                              .type = DescriptorLayout::type(binding),
                              .data = {}};
  // Every member of the union is the same pointer; none means a null descriptor.
  info.data.pUniformBuffer = address != 0 && size != 0 ? &place : nullptr;
  write(set, binding, info);
}

Transient
Bindings::driver_constants(const Stage &stage, NVNshaderStage which, const std::array<std::uint32_t, 3> &groups) {
  const Transient memory = stream_.transient().take(kDriverBufferBytes, 256);
  std::memset(memory.data, 0, kDriverBufferBytes);
  for (std::size_t slot = 0; slot < stage.storage.size(); ++slot) {
    const NVNbufferRange &range = stage.storage.at(slot);
    std::memcpy(memory.data + storage_table(which) + slot * kStorageEntryBytes, &range, sizeof(range));
  }
  if (which == NVN_SHADER_STAGE_COMPUTE) {
    std::memcpy(memory.data + kComputeGroupCounts, groups.data(), sizeof(groups));
    for (std::size_t slot = 0; slot < stage.uniform.size(); ++slot) {
      std::memcpy(memory.data + kComputeUniformTable + slot * kStorageEntryBytes,
                  &stage.uniform.at(slot),
                  sizeof(NVNbufferRange));
    }
  }
  return memory;
}

Transient Bindings::handle_table(const Stage &stage) {
  const Transient memory = stream_.transient().take(kHandleTableBytes, 256);
  std::memset(memory.data, 0, kHandleTableBytes);
  std::memcpy(memory.data + kTextureHandles, stage.textures.data(), sizeof(stage.textures));
  std::memcpy(memory.data + kImageHandles, stage.images.data(), sizeof(stage.images));
  std::memcpy(memory.data + kSeparateTextureHandles, stage.separate_textures.data(), sizeof(stage.separate_textures));
  std::memcpy(memory.data + kSeparateSamplerHandles, stage.separate_samplers.data(), sizeof(stage.separate_samplers));
  return memory;
}

void Bindings::describe_uniform(const Stage &stage,
                                const ShaderResource &resource,
                                ShaderCode &code,
                                std::uint8_t *set,
                                const std::array<std::uint32_t, 3> &groups) {
  switch (resource.slot) {
  case kDriverBuffer:
    write_buffer(set, resource.binding, driver_constants(stage, code.stage, groups).address, kDriverBufferBytes);
    return;
  case kConstantsBuffer:
    trace_constants(code);
    write_buffer(set,
                 resource.binding,
                 shaders_.constants(code),
                 std::min<std::uint64_t>(code.constants.size(), kLargestUniform));
    return;
  case kHandleBuffer:
    write_buffer(set, resource.binding, handle_table(stage).address, kHandleTableBytes);
    return;
  default:
    break;
  }
  const std::uint32_t slot = resource.slot - kFirstProgramBuffer;
  const NVNbufferRange range = slot < stage.uniform.size() ? stage.uniform.at(slot) : NVNbufferRange{};
  if (trace_.on()) {
    trace_.line("    uniform {} {} at {:#x}+{:#x}: {}",
                static_cast<int>(code.stage),
                slot,
                range.address,
                range.size,
                words(pools_, range, 512));
  }
  write_buffer(set, resource.binding, range.address, clamp(range.address, std::min(range.size, kLargestUniform)));
}

void Bindings::trace_constants(const ShaderCode &code) {
  if (!trace_.on()) {
    return;
  }
  std::string text;
  for (std::size_t at = 0; at + sizeof(float) <= std::min<std::size_t>(code.constants.size(), 256);
       at += sizeof(float)) {
    float value = 0;
    std::memcpy(&value, code.constants.data() + at, sizeof(value));
    text += std::format(" {:.6g}", value);
  }
  trace_.line("    constants, {} bytes:{}", code.constants.size(), text);
}

void Bindings::trace_buffer(std::string_view kind,
                            const ShaderResource &resource,
                            VkDeviceAddress address,
                            std::uint64_t size) {
  constexpr std::size_t kWords = 2048;
  if (trace_.on()) {
    trace_.line("    {} {} at {:#x}+{:#x}: {}",
                kind,
                resource.binding,
                address,
                size,
                words(pools_, NVNbufferRange{.address = address, .size = size}, kWords));
  }
}

void Bindings::describe_storage(const Stage &stage,
                                const ShaderResource &resource,
                                NVNshaderStage which,
                                std::uint8_t *set) {
  NVNbufferRange range{};
  if (resource.slot == kDriverBuffer) {
    const std::uint32_t slot = (resource.offset - storage_table(which)) / kStorageEntryBytes;
    range = slot < stage.storage.size() ? stage.storage.at(slot) : NVNbufferRange{};
    range.size = clamp(range.address, range.size);
  } else if (resource.slot >= kFirstProgramBuffer && resource.slot - kFirstProgramBuffer < stage.uniform.size()) {
    const NVNbufferRange &holder = stage.uniform.at(resource.slot - kFirstProgramBuffer);
    const std::uint8_t *address = resource.offset + sizeof(range.address) <= holder.size
                                      ? pools_.host(holder.address + resource.offset, sizeof(range.address))
                                      : nullptr;
    if (address != nullptr) {
      std::memcpy(&range.address, address, sizeof(range.address));
      range.size = clamp(range.address, device_.limits().maxStorageBufferRange);
    }
  }
  trace_buffer(resource.is_written ? "storage, written," : "storage", resource, range.address, range.size);
  // The shader adds what this takes off the address.
  const std::uint64_t excess = range.address % device_.limits().minStorageBufferOffsetAlignment;
  write_buffer(set, resource.binding, range.address - excess, range.size == 0 ? 0 : range.size + excess);
}

std::uint32_t Bindings::handle_word(const Stage &stage, std::uint32_t buffer, std::uint32_t offset) const {
  if (buffer == kHandleBuffer) {
    const auto read = [offset](const auto &table, std::uint32_t base) {
      const std::uint32_t slot = (offset - base) / 8;
      return slot < table.size() ? static_cast<std::uint32_t>(table.at(slot)) : 0U;
    };
    if (offset >= kSeparateSamplerHandles) {
      return read(stage.separate_samplers, kSeparateSamplerHandles);
    }
    if (offset >= kSeparateTextureHandles) {
      return read(stage.separate_textures, kSeparateTextureHandles);
    }
    return offset >= kImageHandles ? read(stage.images, kImageHandles) : read(stage.textures, kTextureHandles);
  }
  const std::uint32_t slot = buffer - kFirstProgramBuffer;
  if (buffer < kFirstProgramBuffer || slot >= stage.uniform.size() || offset + 4 > stage.uniform.at(slot).size) {
    return 0;
  }
  const std::uint8_t *word = pools_.host(stage.uniform.at(slot).address + offset, sizeof(std::uint32_t));
  std::uint32_t value = 0;
  if (word != nullptr) {
    std::memcpy(&value, word, sizeof(value));
  }
  return value;
}

std::uint64_t Bindings::handle_of(const Stage &stage, const ShaderResource &resource) const {
  const std::uint32_t texture = handle_word(stage, resource.texture_buffer, resource.texture_offset);
  switch (resource.sampler_source) {
  case ShaderResource::SamplerSource::HandleWord:
    return texture | handle_word(stage, resource.sampler_buffer, resource.sampler_offset);
  case ShaderResource::SamplerSource::IdWord:
    return texture | handle_word(stage, resource.sampler_buffer, resource.sampler_offset) << kSamplerShift;
  case ShaderResource::SamplerSource::Constant:
    return texture | resource.sampler_offset << kSamplerShift;
  default:
    return texture;
  }
}

void Bindings::describe_texture(const Stage &stage, const ShaderResource &resource, std::uint8_t *set) {
  const std::uint64_t handle = handle_of(stage, resource);
  const TextureDescriptor *texture = this->texture(handle);
  const bool is_buffer = DescriptorLayout::type(resource.binding) == VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
  VkDescriptorGetInfoEXT info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT,
                              .pNext = nullptr,
                              .type = DescriptorLayout::type(resource.binding),
                              .data = {}};
  if (texture == nullptr || is_buffer != (texture->texture->shape.target == NVN_TEXTURE_TARGET_BUFFER)) {
    trace_.line("    {} {} is not bound", is_buffer ? "texels" : "texture", resource.binding);
    // Of a texture with its sampler only the texture may be left out.
    const VkDescriptorImageInfo nothing{
        .sampler = no_sampler_, .imageView = VK_NULL_HANDLE, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
    if (!is_buffer) {
      info.data.pCombinedImageSampler = &nothing;
    }
    write(set, resource.binding, info);
    return;
  }
  TextureInfo &what = *texture->texture;
  if (is_buffer) {
    Pool *pool = what.pool;
    const VkDeviceAddress address = pool == nullptr ? 0 : pools_.address(*pool) + what.offset;
    if (trace_.on()) {
      trace_buffer(std::format("texels, format {:#x},", static_cast<std::uint32_t>(format_of(*texture))),
                   resource,
                   address,
                   clamp(address, what.layout.size()));
    }
    write_buffer(
        set, resource.binding, address, clamp(address, what.layout.size()), format_info(format_of(*texture)).vulkan);
    return;
  }
  const SamplerInfo *sampler = this->sampler(handle);
  if (trace_.on()) {
    trace_.line("    texture {:#x} {}x{} format {:#x} target {}, swizzle {}{}{}{}, view {}, sampler {}",
                what.storage,
                what.shape.width,
                what.shape.height,
                static_cast<std::uint32_t>(what.shape.format),
                static_cast<int>(what.shape.target),
                what.swizzle[0],
                what.swizzle[1],
                what.swizzle[2],
                what.swizzle[3],
                static_cast<std::uint32_t>(texture->view.set),
                sampler == nullptr ? std::string("missing")
                                   : std::format("min {} mag {} levels {}..{} anisotropy {} compare {}/{}",
                                                 static_cast<int>(sampler->state.min_filter),
                                                 static_cast<int>(sampler->state.mag_filter),
                                                 sampler->state.min_lod,
                                                 sampler->state.max_lod,
                                                 sampler->state.anisotropy,
                                                 static_cast<int>(sampler->state.compare_mode),
                                                 static_cast<int>(sampler->state.compare_function)));
  }
  const Image &image = images_.use(what, ImageStore::Intent::Read);
  CachedDescriptor &cached = cache_[handle];
  const std::uint32_t bytes = layout_.descriptor_bytes(resource.binding);
  if (!(cached.texture == *texture) || cached.sampler != sampler || cached.image != image.serial) {
    cached.texture = *texture;
    cached.sampler = sampler;
    cached.image = image.serial;
    const VkDescriptorImageInfo combined{.sampler = sampler == nullptr ? no_sampler_ : sampler->handle,
                                         .imageView = images_.view(what, texture->view, ViewUse::Sampled).view,
                                         .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
    info.data.pCombinedImageSampler = &combined;
    vkGetDescriptorEXT(device_.handle(), &info, bytes, cached.bytes.data());
  }
  std::memcpy(set + layout_.offset(resource.binding), cached.bytes.data(), bytes);
}

void Bindings::describe_image(const Stage &stage, const ShaderResource &resource, std::uint8_t *set) {
  const TextureDescriptor *texture = this->texture(handle_of(stage, resource));
  const bool is_buffer = DescriptorLayout::type(resource.binding) == VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER;
  VkDescriptorGetInfoEXT info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT,
                              .pNext = nullptr,
                              .type = DescriptorLayout::type(resource.binding),
                              .data = {}};
  if (texture == nullptr || is_buffer != (texture->texture->shape.target == NVN_TEXTURE_TARGET_BUFFER)) {
    trace_.line("    {} {} is not bound", is_buffer ? "texels" : "texture", resource.binding);
    write(set, resource.binding, info);
    return;
  }
  TextureInfo &what = *texture->texture;
  if (is_buffer) {
    Pool *pool = what.pool;
    const VkDeviceAddress address = pool == nullptr ? 0 : pools_.address(*pool) + what.offset;
    if (trace_.on()) {
      trace_buffer(std::format("texels, format {:#x},", static_cast<std::uint32_t>(format_of(*texture))),
                   resource,
                   address,
                   clamp(address, what.layout.size()));
    }
    write_buffer(
        set, resource.binding, address, clamp(address, what.layout.size()), format_info(format_of(*texture)).vulkan);
    return;
  }
  trace_.line("    image {:#x} {}x{} format {:#x}{}",
              what.storage,
              what.shape.width,
              what.shape.height,
              static_cast<std::uint32_t>(what.shape.format),
              resource.is_written ? ", written" : "");
  images_.use(what, resource.is_written ? ImageStore::Intent::Write : ImageStore::Intent::Read, true);
  const VkDescriptorImageInfo place{.sampler = VK_NULL_HANDLE,
                                    .imageView = images_.view(what, texture->view, ViewUse::Storage).view,
                                    .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
  info.data.pStorageImage = &place;
  write(set, resource.binding, info);
}

} // namespace switchport::nvn
