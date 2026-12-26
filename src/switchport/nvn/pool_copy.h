#pragma once

#include "switchport/nvn/gpu_stream.h"
#include "switchport/nvn/pool_changes.h"

namespace switchport::nvn {

/// The graphics card's own copy of a memory pool the program can touch, for the way of `ShaderUse` that shares nothing.
class PoolCopy {
public:
  /// Bytes.
  struct Traffic {
    std::uint64_t compared = 0;
    std::uint64_t sent = 0;
    std::uint64_t fetched = 0;
    Traffic &operator+=(const Traffic &other) {
      compared += other.compared;
      sent += other.sent;
      fetched += other.fetched;
      return *this;
    }
  };

  PoolCopy(const GpuDevice &device, std::uint8_t *memory, std::uint64_t size, VkBufferUsageFlags usage, bool told);

  [[nodiscard]] const GpuBuffer &buffer() const {
    return buffer_;
  }
  [[nodiscard]] PoolChanges &changes() {
    return changes_;
  }
  /// Records what goes to the card before the batch, and what comes back from it after. Nothing may follow in the
  /// batch.
  Traffic exchange(GpuStream &stream);

private:
  std::uint64_t send(GpuStream &stream);
  std::uint64_t fetch(GpuStream &stream);

  GpuBuffer buffer_;
  PoolChanges changes_;
};

} // namespace switchport::nvn
