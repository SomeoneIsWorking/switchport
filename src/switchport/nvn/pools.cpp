#include "switchport/nvn/pools.h"

#include <lucent/log.h>

#include <algorithm>
#include <bit>
#include <cstring>

namespace switchport::nvn {

namespace {

constexpr VkBufferUsageFlags kPoolUsage =
    VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
    VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT |
    VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

} // namespace

ImportedMemory::ImportedMemory(const GpuDevice &device, std::uint8_t *memory, std::uint64_t size) : device_(device) {
  constexpr auto kHandle = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
  const VkExternalMemoryBufferCreateInfo external{
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO, .pNext = nullptr, .handleTypes = kHandle};
  const VkBufferCreateInfo buffer{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                  .pNext = &external,
                                  .flags = 0,
                                  .size = size,
                                  .usage = kPoolUsage,
                                  .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                                  .queueFamilyIndexCount = 0,
                                  .pQueueFamilyIndices = nullptr};
  check(vkCreateBuffer(device.handle(), &buffer, nullptr, &buffer_), "create a buffer for the program's memory");
  VkMemoryRequirements needs;
  vkGetBufferMemoryRequirements(device.handle(), buffer_, &needs);
  VkMemoryHostPointerPropertiesEXT host{
      .sType = VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT, .pNext = nullptr, .memoryTypeBits = 0};
  check(vkGetMemoryHostPointerPropertiesEXT(device.handle(), kHandle, memory, &host),
        "ask how the graphics card can read the program's memory");
  const std::uint32_t types = needs.memoryTypeBits & host.memoryTypeBits;
  if (types == 0) {
    check(VK_ERROR_FEATURE_NOT_PRESENT, "find a memory type for the program's memory");
  }
  const VkImportMemoryHostPointerInfoEXT import{.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT,
                                                .pNext = nullptr,
                                                .handleType = kHandle,
                                                .pHostPointer = memory};
  const VkMemoryAllocateFlagsInfo flags{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
                                        .pNext = &import,
                                        .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
                                        .deviceMask = 0};
  const VkMemoryAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                        .pNext = &flags,
                                        .allocationSize = size,
                                        .memoryTypeIndex = static_cast<std::uint32_t>(std::countr_zero(types))};
  check(vkAllocateMemory(device.handle(), &allocation, nullptr, &memory_),
        "share the program's memory with the graphics card");
  check(vkBindBufferMemory(device.handle(), buffer_, memory_, 0), "bind the program's memory");
  const VkBufferDeviceAddressInfo address{
      .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .pNext = nullptr, .buffer = buffer_};
  address_ = vkGetBufferDeviceAddress(device.handle(), &address);
}

ImportedMemory::~ImportedMemory() {
  vkDestroyBuffer(device_.handle(), buffer_, nullptr);
  vkFreeMemory(device_.handle(), memory_, nullptr);
}

PoolStore::~PoolStore() = default;

Pool *PoolStore::create(std::uint8_t *memory, std::uint64_t size, std::uint32_t flags) {
  auto pool = std::make_unique<Pool>();
  pool->memory = memory;
  pool->size = size;
  pool->flags = flags;
  pool->identity =
      pool->is_virtual() ? next_virtual_identity_.fetch_add(size) : reinterpret_cast<std::uint64_t>(memory);
  Pool *result = pool.get();
  if (pool->cpu_visible() && (flags & NVN_MEMORY_POOL_FLAGS_PHYSICAL) == 0) {
    static_cast<void>(address(*result));
  }
  const std::unique_lock lock(mutex_);
  pools_.emplace(result, std::move(pool));
  return result;
}

VkDeviceAddress PoolStore::address(Pool &pool) {
  if (const VkDeviceAddress known = pool.address.load(); known != 0) {
    return known;
  }
  const std::unique_lock lock(mutex_);
  if (pool.address != 0) {
    return pool.address;
  }
  if (pool.cpu_visible()) {
    pool.imported = std::make_unique<ImportedMemory>(device_, pool.memory, pool.size);
    pool.address = pool.imported->address();
  } else if (pool.is_virtual()) {
    lucent::error("nvn", "a buffer in a virtual memory pool of {:#x} bytes is not supported", pool.size);
    return 0;
  } else {
    pool.device = GpuBuffer(device_, pool.size, kPoolUsage, GpuBuffer::Access::Device);
    pool.address = pool.device.address();
    unfilled_.push_back(&pool);
  }
  by_address_[pool.address] = &pool;
  return pool.address;
}

void PoolStore::retire(Pool *pool, std::uint64_t ticket) {
  const std::unique_lock lock(mutex_);
  const auto found = pools_.find(pool);
  if (found == pools_.end()) {
    return;
  }
  retired_.push_back({.ticket = ticket, .pool = std::move(found->second)});
  pools_.erase(found);
}

void PoolStore::release(std::uint64_t finished_ticket) {
  std::vector<Retired> finished;
  {
    const std::unique_lock lock(mutex_);
    const auto kept = std::ranges::partition(retired_, [finished_ticket](const Retired &each) {
      return each.ticket <= finished_ticket;
    });
    finished.assign(std::make_move_iterator(retired_.begin()), std::make_move_iterator(kept.begin()));
    retired_.erase(retired_.begin(), kept.begin());
    for (const Retired &each : finished) {
      by_address_.erase(each.pool->address);
      std::erase(unfilled_, each.pool.get());
    }
  }
}

std::optional<PoolPlace> PoolStore::find(VkDeviceAddress address) const {
  const std::shared_lock lock(mutex_);
  auto found = by_address_.upper_bound(address);
  if (found == by_address_.begin()) {
    return std::nullopt;
  }
  --found;
  const std::uint64_t offset = address - found->first;
  if (offset >= found->second->size) {
    return std::nullopt;
  }
  return PoolPlace{.pool = found->second, .offset = offset};
}

std::uint8_t *PoolStore::host(VkDeviceAddress address, std::uint64_t size) const {
  const auto place = find(address);
  if (!place || !place->pool->cpu_visible() || place->left() < size) {
    return nullptr;
  }
  return place->pool->memory + place->offset;
}

const std::uint8_t *PoolStore::memory(VkDeviceAddress address, std::uint64_t size) const {
  const auto place = find(address);
  return !place || place->pool->memory == nullptr || place->left() < size ? nullptr
                                                                          : place->pool->memory + place->offset;
}

bool PoolStore::map(Pool &pool, std::span<const MappingRequest> requests) {
  const std::unique_lock lock(mutex_);
  for (const MappingRequest &request : requests) {
    const auto begin = static_cast<std::uint64_t>(request.virtual_offset);
    const std::uint64_t end = begin + request.size;
    // Cut what was mapped here before.
    auto old = pool.mappings.upper_bound(begin);
    if (old != pool.mappings.begin()) {
      --old;
    }
    while (old != pool.mappings.end() && old->first < end) {
      const std::uint64_t old_begin = old->first;
      const Pool::Mapping mapping = old->second;
      if (old_begin + mapping.size <= begin) {
        ++old;
        continue;
      }
      old = pool.mappings.erase(old);
      if (old_begin < begin) {
        pool.mappings[old_begin] = {.size = begin - old_begin, .physical = mapping.physical, .offset = mapping.offset};
      }
      if (old_begin + mapping.size > end) {
        pool.mappings[end] = {.size = old_begin + mapping.size - end,
                              .physical = mapping.physical,
                              .offset = mapping.offset + end - old_begin};
      }
    }
    if (request.physical != nullptr) {
      pool.mappings[begin] = {.size = request.size,
                              .physical = record<PoolRecord>(request.physical)->pool,
                              .offset = static_cast<std::uint64_t>(request.physical_offset)};
    }
  }
  return true;
}

const std::uint8_t *PoolStore::gather(const Pool &pool,
                                      std::uint64_t offset,
                                      std::uint64_t size,
                                      std::vector<std::uint8_t> &scratch) const {
  if (!pool.is_virtual()) {
    return pool.memory + offset;
  }
  const std::shared_lock lock(mutex_);
  auto at = pool.mappings.upper_bound(offset);
  if (at != pool.mappings.begin()) {
    --at;
  }
  if (at != pool.mappings.end() && at->first <= offset && at->first + at->second.size >= offset + size) {
    return at->second.physical->memory + at->second.offset + (offset - at->first);
  }
  scratch.assign(size, 0);
  for (; at != pool.mappings.end() && at->first < offset + size; ++at) {
    const std::uint64_t begin = std::max(offset, at->first);
    const std::uint64_t end = std::min(offset + size, at->first + at->second.size);
    if (begin < end) {
      std::memcpy(scratch.data() + (begin - offset),
                  at->second.physical->memory + at->second.offset + (begin - at->first),
                  end - begin);
    }
  }
  return scratch.data();
}

std::vector<Pool *> PoolStore::take_unfilled() {
  const std::unique_lock lock(mutex_);
  return std::exchange(unfilled_, {});
}

} // namespace switchport::nvn
