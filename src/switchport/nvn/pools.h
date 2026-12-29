#pragma once

#include "switchport/nvn/flush_counts.h"
#include "switchport/nvn/gpu_device.h"
#include "switchport/nvn/objects.h"
#include "switchport/nvn/pool_copy.h"

#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <vector>

namespace switchport::nvn {

/// Guest memory as a Vulkan buffer, so that the program and the graphics card use the same bytes. Placed, the graphics
/// card's memory takes the place of the program's pages, with their content, and the driver never has to look at pages
/// the program manages.
class SharedMemory {
public:
  SharedMemory(const GpuDevice &device, std::uint8_t *memory, std::uint64_t size);
  /// Leaves ordinary pages with the same content. Nothing may use the memory meanwhile.
  ~SharedMemory();
  SharedMemory(const SharedMemory &) = delete;
  SharedMemory &operator=(const SharedMemory &) = delete;

  [[nodiscard]] VkBuffer handle() const {
    return buffer_;
  }
  [[nodiscard]] VkDeviceAddress address() const {
    return address_;
  }

private:
  void place(std::uint32_t memory_types);
  void take_back();
  void import(std::uint32_t memory_types);
  [[nodiscard]] std::uint32_t memory_type(std::uint32_t allowed) const;

  const GpuDevice &device_;
  std::uint8_t *place_;
  std::uint64_t size_;
  VkBuffer buffer_ = VK_NULL_HANDLE;
  VkDeviceMemory memory_ = VK_NULL_HANDLE;
  VkDeviceAddress address_ = 0;
};

/// A program's memory pool.
struct Pool {
  std::uint8_t *memory = nullptr;
  std::uint64_t size = 0;
  std::uint32_t flags = 0;
  /// Tells storage apart: the memory's address, or a made-up one for a pool without memory of its own.
  std::uint64_t identity = 0;

  /// Set once the pool has a buffer; only then does it have an address.
  std::atomic<VkDeviceAddress> address{0};
  std::unique_ptr<SharedMemory> shared;
  /// Where the graphics card cannot share the program's memory.
  std::unique_ptr<PoolCopy> copy;
  /// For a pool the program cannot touch.
  GpuBuffer device;

  /// Only for a pool in the CPU's cache: there the graphics card sees no write before the program flushed it.
  std::optional<FlushCounts> flushes;

  /// Virtual pools: which physical pages are where.
  struct Mapping {
    std::uint64_t size = 0;
    const Pool *physical = nullptr;
    std::uint64_t offset = 0;
  };
  std::map<std::uint64_t, Mapping> mappings;

  [[nodiscard]] bool cpu_visible() const {
    return (flags & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_VIRTUAL)) == 0;
  }
  [[nodiscard]] bool is_virtual() const {
    return (flags & NVN_MEMORY_POOL_FLAGS_VIRTUAL) != 0;
  }
  [[nodiscard]] VkBuffer buffer() const {
    return shared != nullptr ? shared->handle() : copy != nullptr ? copy->buffer().handle() : device.handle();
  }
  /// The program, or this driver for it, wrote bytes the graphics card may read next.
  void note_write(std::uint64_t offset, std::uint64_t bytes) {
    if (flushes) {
      flushes->note(offset, bytes);
    }
    if (copy != nullptr) {
      copy->changes().program_wrote(offset, bytes);
    }
  }
};

/// A GPU address resolved to the buffer and memory behind it.
struct PoolPlace {
  Pool *pool = nullptr;
  std::uint64_t offset = 0;

  [[nodiscard]] std::uint64_t left() const {
    return pool->size - offset;
  }
};

struct MappingRequest {
  const NVNmemoryPool *physical;
  std::int64_t physical_offset;
  std::int64_t virtual_offset;
  std::uint64_t size;
  std::uint64_t storage_class;
};

/// All live memory pools. Pools the CPU can reach are used where they are, or copied where the graphics card cannot
/// share them or would read them slowly; the others get memory of the graphics card.
class PoolStore {
public:
  explicit PoolStore(const GpuDevice &device) : device_(device) {}
  ~PoolStore();
  PoolStore(const PoolStore &) = delete;
  PoolStore &operator=(const PoolStore &) = delete;

  Pool *create(std::uint8_t *memory, std::uint64_t size, std::uint32_t flags);
  /// Gives the memory back to the program. Neither the GPU nor the renderer may still use the pool.
  void remove(Pool *pool);

  [[nodiscard]] VkDeviceAddress address(Pool &pool);
  /// Nothing when no pool is at the address.
  [[nodiscard]] std::optional<PoolPlace> find(VkDeviceAddress address) const;
  /// Where the CPU sees a GPU address, or null when only the GPU has it.
  [[nodiscard]] std::uint8_t *host(VkDeviceAddress address, std::uint64_t size) const;
  /// The program's memory behind a GPU address, also of pools it may no longer write.
  [[nodiscard]] const std::uint8_t *memory(VkDeviceAddress address, std::uint64_t size) const;

  /// The batch being recorded has the graphics card read, or write, what is at a place. Only the renderer's thread says
  /// so.
  void will_read(const PoolPlace &place, std::uint64_t size);
  void will_write(const PoolPlace &place, std::uint64_t size, PoolChanges::Writes writes);
  /// Records what the copies of pools need before and after the batch. Nothing may follow in it.
  void exchange(GpuStream &stream);
  /// The program's memory is looked at anew, see `PoolChanges::next_picture`.
  void next_picture();
  /// What copies cost so far.
  [[nodiscard]] const PoolCopy::Traffic &traffic() const {
    return traffic_;
  }

  bool map(Pool &pool, std::span<const MappingRequest> requests);
  /// Bytes of a pool as the CPU has them; `scratch` holds them when they are not in one piece.
  [[nodiscard]] const std::uint8_t *
  gather(const Pool &pool, std::uint64_t offset, std::uint64_t size, std::vector<std::uint8_t> &scratch) const;

  /// Pools whose new buffer still has to be filled from the program's memory.
  [[nodiscard]] std::vector<Pool *> take_unfilled();

private:
  /// Whether the card gets a copy of a pool the program can touch. A card that reads shared memory anew each time
  /// gets one of each pool of which the program says what it wrote.
  [[nodiscard]] bool copies(const Pool &pool) const;

  static constexpr std::uint64_t kFirstVirtualIdentity = 1ULL << 60;

  const GpuDevice &device_;
  std::atomic<std::uint64_t> next_virtual_identity_{kFirstVirtualIdentity};
  mutable std::shared_mutex mutex_;
  std::map<Pool *, std::unique_ptr<Pool>> pools_;
  std::map<VkDeviceAddress, Pool *> by_address_;
  std::vector<Pool *> unfilled_;
  /// Pools with a copy that the batch being recorded uses.
  std::vector<Pool *> used_;
  PoolCopy::Traffic traffic_;
};

} // namespace switchport::nvn
