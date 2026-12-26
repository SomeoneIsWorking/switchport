#pragma once

#include "switchport/nvn/gpu_stream.h"
#include "switchport/nvn/pool_changes.h"

namespace switchport::nvn {

/// The graphics card's own copy of a memory pool the program can touch, for the way of `ShaderUse` that shares nothing.
class PoolCopy {
public:
  PoolCopy(const GpuDevice &device, std::uint8_t *memory, std::uint64_t size, VkBufferUsageFlags usage, bool told);

  [[nodiscard]] const GpuBuffer &buffer() const {
    return buffer_;
  }
  [[nodiscard]] PoolChanges &changes() {
    return changes_;
  }
  /// Records what goes to the card before the batch, and what comes back from it after. Nothing may follow in the batch.
  void exchange(GpuStream &stream);

private:
  void send(GpuStream &stream);
  void fetch(GpuStream &stream);

  GpuBuffer buffer_;
  PoolChanges changes_;
};

} // namespace switchport::nvn
