#include "switchport/nvn/descriptor_sets.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>
#include <tuple>
#include <vector>

namespace switchport::nvn {

namespace {

/// Sets as bytes in a buffer (VK_EXT_descriptor_buffer).
class DescriptorBuffers final : public DescriptorSets {
public:
  DescriptorBuffers(const GpuDevice &device, const DescriptorLayout &layout, GpuStream &stream)
      : device_(device), layout_(layout), stream_(stream) {}

  [[nodiscard]] std::uint64_t memory() const override {
    return memory_;
  }
  void forget() override {
    memory_ = 0;
  }

  void begin(Kind kind, std::uint32_t bytes) override {
    const std::uint32_t wanted =
        kind == Kind::Support ? static_cast<std::uint32_t>(device_.descriptor_sizes().robustUniformBufferDescriptorSize)
                              : std::max(bytes, 1U);
    set_ = stream_.descriptors().take(wanted, device_.descriptor_sizes().descriptorBufferOffsetAlignment);
    // Sets are found by offset in one piece of memory.
    memory_ = set_.address - set_.offset;
  }

  void buffer(std::uint32_t binding, const BufferPlace &place) override {
    write_address(binding, place, VK_FORMAT_UNDEFINED);
  }
  void texels(std::uint32_t binding, const BufferPlace &place, VkFormat format) override {
    write_address(binding, place, format);
  }
  void image(std::uint32_t binding, VkImageView view) override {
    const VkDescriptorImageInfo place{
        .sampler = VK_NULL_HANDLE, .imageView = view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorGetInfoEXT info = ask_for(DescriptorLayout::type(binding));
    info.data.pStorageImage = view == VK_NULL_HANDLE ? nullptr : &place;
    write(binding, info);
  }
  void prepare(PreparedTexture &texture) const override {
    const VkDescriptorImageInfo combined{
        .sampler = texture.sampler, .imageView = texture.view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorGetInfoEXT info = ask_for(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    info.data.pCombinedImageSampler = &combined;
    vkGetDescriptorEXT(
        device_.handle(), &info, device_.descriptor_sizes().combinedImageSamplerDescriptorSize, texture.bytes.data());
  }
  void texture(std::uint32_t binding, const PreparedTexture &texture) override {
    std::memcpy(set_.data + layout_.offset(binding), texture.bytes.data(), layout_.descriptor_bytes(binding));
  }
  [[nodiscard]] std::uint64_t end() override {
    return set_.offset;
  }

  void bind_memory(VkCommandBuffer commands) const override {
    const VkDescriptorBufferBindingInfoEXT info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_BUFFER_BINDING_INFO_EXT,
                                                .pNext = nullptr,
                                                .address = memory_,
                                                .usage = VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT |
                                                         VK_BUFFER_USAGE_SAMPLER_DESCRIPTOR_BUFFER_BIT_EXT};
    vkCmdBindDescriptorBuffersEXT(commands, 1, &info);
  }
  void
  bind(VkCommandBuffer commands, VkPipelineBindPoint point, std::uint32_t number, std::uint64_t set) const override {
    constexpr std::uint32_t kFirstBuffer = 0;
    vkCmdSetDescriptorBufferOffsetsEXT(commands, point, layout_.pipeline(), number, 1, &kFirstBuffer, &set);
  }

private:
  [[nodiscard]] static VkDescriptorGetInfoEXT ask_for(VkDescriptorType type) {
    return {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT, .pNext = nullptr, .type = type, .data = {}};
  }
  void write_address(std::uint32_t binding, const BufferPlace &place, VkFormat format) {
    const VkDescriptorAddressInfoEXT address{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_ADDRESS_INFO_EXT,
                                             .pNext = nullptr,
                                             .address = place.address,
                                             .range = place.size,
                                             .format = format};
    VkDescriptorGetInfoEXT info = ask_for(DescriptorLayout::type(binding));
    // Every member of the union is the same pointer; none means a null descriptor.
    info.data.pUniformBuffer = place.size != 0 ? &address : nullptr;
    write(binding, info);
  }
  void write(std::uint32_t binding, const VkDescriptorGetInfoEXT &info) const {
    vkGetDescriptorEXT(device_.handle(), &info, layout_.descriptor_bytes(binding), set_.data + layout_.offset(binding));
  }

  const GpuDevice &device_;
  const DescriptorLayout &layout_;
  GpuStream &stream_;
  Transient set_{};
  VkDeviceAddress memory_ = 0;
};

/// Pools of descriptor sets, used again when a batch is done with them.
class SetPools {
public:
  static constexpr std::uint32_t kSetsPerPool = 256;

  explicit SetPools(const GpuDevice &device) : device_(device) {}
  ~SetPools() {
    for (VkDescriptorPool pool : all_) {
      vkDestroyDescriptorPool(device_.handle(), pool, nullptr);
    }
  }
  SetPools(const SetPools &) = delete;
  SetPools &operator=(const SetPools &) = delete;

  [[nodiscard]] const GpuDevice &device() const {
    return device_;
  }
  /// An empty one.
  [[nodiscard]] VkDescriptorPool take() {
    const std::lock_guard lock(mutex_);
    if (!free_.empty()) {
      VkDescriptorPool pool = free_.back();
      free_.pop_back();
      return pool;
    }
    std::vector<VkDescriptorPoolSize> sizes;
    for (std::uint32_t binding = 1; binding < DescriptorLayout::kBindings; ++binding) {
      const VkDescriptorType type = DescriptorLayout::type(binding);
      if (sizes.empty() || sizes.back().type != type) {
        sizes.push_back({.type = type, .descriptorCount = 0});
      }
      sizes.back().descriptorCount += kSetsPerPool;
    }
    const VkDescriptorPoolCreateInfo info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                          .pNext = nullptr,
                                          .flags = 0,
                                          .maxSets = kSetsPerPool,
                                          .poolSizeCount = static_cast<std::uint32_t>(sizes.size()),
                                          .pPoolSizes = sizes.data()};
    VkDescriptorPool pool = VK_NULL_HANDLE;
    check(vkCreateDescriptorPool(device_.handle(), &info, nullptr, &pool), "make a pool of descriptors");
    all_.push_back(pool);
    return pool;
  }
  void give_back(VkDescriptorPool pool) {
    if (vkResetDescriptorPool(device_.handle(), pool, 0) == VK_SUCCESS) {
      const std::lock_guard lock(mutex_);
      free_.push_back(pool);
    }
  }

private:
  const GpuDevice &device_;
  std::mutex mutex_;
  std::vector<VkDescriptorPool> all_;
  std::vector<VkDescriptorPool> free_;
};

/// What the sets of one batch are made of.
class BatchSets {
public:
  explicit BatchSets(std::shared_ptr<SetPools> pools) : pools_(std::move(pools)) {}
  ~BatchSets() {
    for (const auto &[key, view] : views_) {
      vkDestroyBufferView(pools_->device().handle(), view, nullptr);
    }
    for (VkDescriptorPool pool : used_) {
      pools_->give_back(pool);
    }
  }
  BatchSets(const BatchSets &) = delete;
  BatchSets &operator=(const BatchSets &) = delete;

  [[nodiscard]] VkDescriptorSet make(VkDescriptorSetLayout layout) {
    if (left_ == 0) {
      used_.push_back(pools_->take());
      left_ = SetPools::kSetsPerPool;
    }
    --left_;
    const VkDescriptorSetAllocateInfo info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                           .pNext = nullptr,
                                           .descriptorPool = used_.back(),
                                           .descriptorSetCount = 1,
                                           .pSetLayouts = &layout};
    VkDescriptorSet set = VK_NULL_HANDLE;
    check(vkAllocateDescriptorSets(pools_->device().handle(), &info, &set), "make a set of descriptors");
    return set;
  }
  [[nodiscard]] VkBufferView view(const BufferPlace &place, VkFormat format) {
    auto [at, is_new] = views_.try_emplace({place.buffer, place.offset, place.size, format}, VK_NULL_HANDLE);
    if (is_new) {
      const VkBufferViewCreateInfo info{.sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO,
                                        .pNext = nullptr,
                                        .flags = 0,
                                        .buffer = place.buffer,
                                        .format = format,
                                        .offset = place.offset,
                                        .range = place.size};
      check(vkCreateBufferView(pools_->device().handle(), &info, nullptr, &at->second), "make a view of a buffer");
    }
    return at->second;
  }

private:
  using ViewKey = std::tuple<VkBuffer, std::uint64_t, std::uint64_t, VkFormat>;

  std::shared_ptr<SetPools> pools_;
  std::vector<VkDescriptorPool> used_;
  std::uint32_t left_ = 0;
  std::map<ViewKey, VkBufferView> views_;
};

/// Sets from pools, as programs have always made them.
class PooledSets final : public DescriptorSets {
public:
  PooledSets(const GpuDevice &device, const DescriptorLayout &layout, GpuStream &stream, const NothingBound &nothing)
      : device_(device), layout_(layout), stream_(stream), nothing_(nothing),
        pools_(std::make_shared<SetPools>(device)) {}

  [[nodiscard]] std::uint64_t memory() const override {
    return batch_ == nullptr ? 0 : 1;
  }
  void forget() override {
    batch_.reset();
  }

  void begin(Kind kind, std::uint32_t /*bytes*/) override {
    if (batch_ == nullptr) {
      batch_ = std::make_shared<BatchSets>(pools_);
      // The batch keeps it until the graphics card is done.
      stream_.on_finished([sets = batch_] {});
    }
    set_ = batch_->make(layout_.sets()[kind == Kind::Support ? 0 : 1]);
    count_ = 0;
  }
  void buffer(std::uint32_t binding, const BufferPlace &place) override {
    const bool bound = place.size != 0;
    buffers_.at(count_) = {.buffer = bound ? place.buffer : nothing_.buffer(DescriptorLayout::type(binding)),
                           .offset = bound ? place.offset : 0,
                           .range = bound ? place.size : VK_WHOLE_SIZE};
    add(binding).pBufferInfo = &buffers_.at(count_);
    ++count_;
  }
  void texels(std::uint32_t binding, const BufferPlace &place, VkFormat format) override {
    texels_.at(count_) =
        place.size == 0 ? nothing_.texels(DescriptorLayout::type(binding)) : batch_->view(place, format);
    add(binding).pTexelBufferView = &texels_.at(count_);
    ++count_;
  }
  void image(std::uint32_t binding, VkImageView view) override {
    add_image(binding, {.sampler = VK_NULL_HANDLE, .imageView = view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL});
  }
  void prepare(PreparedTexture & /*texture*/) const override {}
  void texture(std::uint32_t binding, const PreparedTexture &texture) override {
    add_image(binding, {.sampler = texture.sampler, .imageView = texture.view, .imageLayout = VK_IMAGE_LAYOUT_GENERAL});
  }
  [[nodiscard]] std::uint64_t end() override {
    vkUpdateDescriptorSets(device_.handle(), count_, writes_.data(), 0, nullptr);
    return reinterpret_cast<std::uint64_t>(set_);
  }

  void bind_memory(VkCommandBuffer /*commands*/) const override {}
  void
  bind(VkCommandBuffer commands, VkPipelineBindPoint point, std::uint32_t number, std::uint64_t set) const override {
    auto *const handle = reinterpret_cast<VkDescriptorSet>(set); // NOLINT(performance-no-int-to-ptr)
    vkCmdBindDescriptorSets(commands, point, layout_.pipeline(), number, 1, &handle, 0, nullptr);
  }

private:
  VkWriteDescriptorSet &add(std::uint32_t binding) {
    return writes_.at(count_) = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                                 .pNext = nullptr,
                                 .dstSet = set_,
                                 .dstBinding = binding,
                                 .dstArrayElement = 0,
                                 .descriptorCount = 1,
                                 .descriptorType = DescriptorLayout::type(binding),
                                 .pImageInfo = nullptr,
                                 .pBufferInfo = nullptr,
                                 .pTexelBufferView = nullptr};
  }
  void add_image(std::uint32_t binding, const VkDescriptorImageInfo &info) {
    images_.at(count_) = info;
    add(binding).pImageInfo = &images_.at(count_);
    ++count_;
  }

  const GpuDevice &device_;
  const DescriptorLayout &layout_;
  GpuStream &stream_;
  const NothingBound &nothing_;
  VkDescriptorSet set_ = VK_NULL_HANDLE;
  std::uint32_t count_ = 0;
  std::array<VkWriteDescriptorSet, DescriptorLayout::kBindings> writes_{};
  std::array<VkDescriptorBufferInfo, DescriptorLayout::kBindings> buffers_{};
  std::array<VkDescriptorImageInfo, DescriptorLayout::kBindings> images_{};
  std::array<VkBufferView, DescriptorLayout::kBindings> texels_{};
  std::shared_ptr<SetPools> pools_;
  /// Null before the first set of a batch.
  std::shared_ptr<BatchSets> batch_;
};

} // namespace

std::unique_ptr<DescriptorSets> make_descriptor_sets(const GpuDevice &device,
                                                     const DescriptorLayout &layout,
                                                     GpuStream &stream,
                                                     const NothingBound &nothing) {
  if (uses_descriptor_buffers(device.shader_use())) {
    return std::make_unique<DescriptorBuffers>(device, layout, stream);
  }
  return std::make_unique<PooledSets>(device, layout, stream, nothing);
}

} // namespace switchport::nvn
