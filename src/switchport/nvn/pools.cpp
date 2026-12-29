#include "switchport/nvn/pools.h"

#include "switchport/memory/host_pages.h"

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

constexpr VkMemoryAllocateFlagsInfo kAddressable{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
                                                 .pNext = nullptr,
                                                 .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
                                                 .deviceMask = 0};

} // namespace

SharedMemory::SharedMemory(const GpuDevice &device, std::uint8_t *memory, std::uint64_t size)
    : device_(device), place_(memory), size_(size) {
  const bool imported = device.shared_pages() == SharedPages::Imported;
  const VkExternalMemoryBufferCreateInfo foreign{.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
                                                 .pNext = nullptr,
                                                 .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT};
  const VkBufferCreateInfo buffer{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                  .pNext = imported ? &foreign : nullptr,
                                  .flags = 0,
                                  .size = size,
                                  .usage = kPoolUsage,
                                  .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                                  .queueFamilyIndexCount = 0,
                                  .pQueueFamilyIndices = nullptr};
  check(vkCreateBuffer(device.handle(), &buffer, nullptr, &buffer_), "create a buffer for the program's memory");
  VkMemoryRequirements needs;
  vkGetBufferMemoryRequirements(device.handle(), buffer_, &needs);
  if (needs.size > size) {
    check(VK_ERROR_FEATURE_NOT_PRESENT, "fit a buffer into the program's memory");
  }
  if (imported) {
    import(needs.memoryTypeBits);
  } else {
    place(needs.memoryTypeBits);
  }
  check(vkBindBufferMemory(device.handle(), buffer_, memory_, 0), "bind the program's memory");
  const VkBufferDeviceAddressInfo address{
      .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .pNext = nullptr, .buffer = buffer_};
  address_ = vkGetBufferDeviceAddress(device.handle(), &address);
  lucent::debug("nvn", "shares {}+{:#x} with the graphics card", static_cast<void *>(place_), size_);
}

SharedMemory::~SharedMemory() {
  if (device_.shared_pages() == SharedPages::Placed) {
    take_back();
  }
  lucent::debug("nvn", "no longer shares {}+{:#x}", static_cast<void *>(place_), size_);
  vkDestroyBuffer(device_.handle(), buffer_, nullptr);
  vkFreeMemory(device_.handle(), memory_, nullptr);
}

void SharedMemory::place(std::uint32_t memory_types) {
  const VkMemoryAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                        .pNext = &kAddressable,
                                        .allocationSize = size_,
                                        .memoryTypeIndex = memory_type(memory_types)};
  check(vkAllocateMemory(device_.handle(), &allocation, nullptr, &memory_),
        "allocate memory shared with the graphics card");
  void *elsewhere = nullptr;
  check(vkMapMemory(device_.handle(), memory_, 0, VK_WHOLE_SIZE, 0, &elsewhere), "map memory of the graphics card");
  std::memcpy(elsewhere, place_, size_);
  vkUnmapMemory(device_.handle(), memory_);
  const VkMemoryMapPlacedInfoEXT place{
      .sType = VK_STRUCTURE_TYPE_MEMORY_MAP_PLACED_INFO_EXT, .pNext = nullptr, .pPlacedAddress = place_};
  const VkMemoryMapInfoKHR map{.sType = VK_STRUCTURE_TYPE_MEMORY_MAP_INFO_KHR,
                               .pNext = &place,
                               .flags = VK_MEMORY_MAP_PLACED_BIT_EXT,
                               .memory = memory_,
                               .offset = 0,
                               .size = VK_WHOLE_SIZE};
  void *mapped = nullptr;
  check(vkMapMemory2KHR(device_.handle(), &map, &mapped),
        "put the graphics card's memory where the program has its own");
}

void SharedMemory::take_back() {
  const std::uint64_t pages = memory::host::allocate(size_);
  std::memcpy(reinterpret_cast<void *>(pages), place_, size_); // NOLINT(performance-no-int-to-ptr): a host address
  const VkMemoryUnmapInfoKHR unmap{.sType = VK_STRUCTURE_TYPE_MEMORY_UNMAP_INFO_KHR,
                                   .pNext = nullptr,
                                   .flags = VK_MEMORY_UNMAP_RESERVE_BIT_EXT,
                                   .memory = memory_};
  if (vkUnmapMemory2KHR(device_.handle(), &unmap) != VK_SUCCESS) {
    lucent::error("nvn", "the graphics driver keeps the program's memory");
  }
  memory::host::move(reinterpret_cast<std::uint64_t>(place_), pages, size_);
  memory::host::unreserve(pages, size_);
}

void SharedMemory::import(std::uint32_t memory_types) {
  constexpr auto kHostPages = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
  VkMemoryHostPointerPropertiesEXT pages{
      .sType = VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT, .pNext = nullptr, .memoryTypeBits = 0};
  check(vkGetMemoryHostPointerPropertiesEXT(device_.handle(), kHostPages, place_, &pages),
        "show the program's memory to the graphics driver");
  const VkImportMemoryHostPointerInfoEXT import{.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT,
                                                .pNext = &kAddressable,
                                                .handleType = kHostPages,
                                                .pHostPointer = place_};
  const VkMemoryAllocateInfo allocation{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                        .pNext = &import,
                                        .allocationSize = size_,
                                        .memoryTypeIndex = memory_type(memory_types & pages.memoryTypeBits)};
  check(vkAllocateMemory(device_.handle(), &allocation, nullptr, &memory_),
        "give the program's memory to the graphics driver");
}

std::uint32_t SharedMemory::memory_type(std::uint32_t allowed) const {
  VkPhysicalDeviceMemoryProperties has;
  vkGetPhysicalDeviceMemoryProperties(device_.physical(), &has);
  // Programs read their pools too, so the CPU's cache matters more than the graphics card's distance.
  constexpr VkMemoryPropertyFlags kWanted =
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
  for (std::uint32_t type = 0; type < has.memoryTypeCount; ++type) {
    if ((allowed >> type & 1) != 0 && (has.memoryTypes[type].propertyFlags & kWanted) == kWanted) {
      return type;
    }
  }
  check(VK_ERROR_FEATURE_NOT_PRESENT, "find memory both the program and the graphics card can use");
  return 0;
}

PoolStore::~PoolStore() = default;

Pool *PoolStore::create(std::uint8_t *memory, std::uint64_t size, std::uint32_t flags) {
  auto pool = std::make_unique<Pool>();
  pool->memory = memory;
  pool->size = size;
  pool->flags = flags;
  pool->identity =
      pool->is_virtual() ? next_virtual_identity_.fetch_add(size) : reinterpret_cast<std::uint64_t>(memory);
  if (pool->cpu_visible() && (flags & NVN_MEMORY_POOL_FLAGS_CPU_CACHED) != 0) {
    pool->flushes.emplace(size);
  }
  Pool *result = pool.get();
  if (pool->cpu_visible() && (flags & NVN_MEMORY_POOL_FLAGS_PHYSICAL) == 0) {
    static_cast<void>(address(*result));
  }
  const std::unique_lock lock(mutex_);
  pools_.emplace(result, std::move(pool));
  return result;
}

bool PoolStore::copies(const Pool &pool) const {
  return pool.cpu_visible() &&
         (device_.shared_pages() == SharedPages::None || (device_.rereads_shared_memory() && pool.flushes.has_value()));
}

VkDeviceAddress PoolStore::address(Pool &pool) {
  if (const VkDeviceAddress known = pool.address.load(); known != 0) {
    return known;
  }
  const std::unique_lock lock(mutex_);
  if (pool.address != 0) {
    return pool.address;
  }
  if (copies(pool)) {
    pool.copy = std::make_unique<PoolCopy>(device_, pool.memory, pool.size, kPoolUsage, pool.flushes.has_value());
    pool.address = pool.copy->buffer().address();
  } else if (pool.cpu_visible()) {
    pool.shared = std::make_unique<SharedMemory>(device_, pool.memory, pool.size);
    pool.address = pool.shared->address();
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

void PoolStore::remove(Pool *pool) {
  const std::unique_lock lock(mutex_);
  by_address_.erase(pool->address);
  std::erase(unfilled_, pool);
  std::erase(used_, pool);
  pools_.erase(pool);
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

void PoolStore::will_read(const PoolPlace &place, std::uint64_t size) {
  if (place.pool->copy != nullptr) {
    place.pool->copy->changes().will_read(place.offset, size);
    if (std::ranges::find(used_, place.pool) == used_.end()) {
      used_.push_back(place.pool);
    }
  }
}

void PoolStore::will_write(const PoolPlace &place, std::uint64_t size, PoolChanges::Writes writes) {
  if (place.pool->copy != nullptr) {
    will_read(place, 0);
    place.pool->copy->changes().will_write(place.offset, size, writes);
  }
}

void PoolStore::exchange(GpuStream &stream) {
  for (Pool *pool : used_) {
    traffic_ += pool->copy->exchange(stream);
  }
  used_.clear();
}

void PoolStore::next_picture() {
  const std::shared_lock lock(mutex_);
  for (const auto &[address, pool] : by_address_) {
    if (pool->copy != nullptr) {
      pool->copy->changes().next_picture();
    }
  }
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
