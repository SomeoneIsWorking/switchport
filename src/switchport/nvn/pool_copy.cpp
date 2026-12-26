#include "switchport/nvn/pool_copy.h"

#include <cstring>

namespace switchport::nvn {

PoolCopy::PoolCopy(
    const GpuDevice &device, std::uint8_t *memory, std::uint64_t size, VkBufferUsageFlags usage, bool told)
    : buffer_(device, size, usage, GpuBuffer::Access::Device), changes_(memory, size, told) {}

PoolCopy::Traffic PoolCopy::exchange(GpuStream &stream) {
  const std::uint64_t compared = changes_.compared();
  const std::uint64_t sent = send(stream);
  return {.compared = changes_.compared() - compared, .sent = sent, .fetched = fetch(stream)};
}

std::uint64_t PoolCopy::send(GpuStream &stream) {
  const std::vector<PoolChanges::Range> changes = changes_.take_changes();
  if (changes.empty()) {
    return 0;
  }
  std::uint64_t bytes = 0;
  for (const PoolChanges::Range &each : changes) {
    bytes += each.end - each.begin;
  }
  const Transient staging = stream.transient().take(bytes, 16);
  std::vector<VkBufferCopy> regions;
  regions.reserve(changes.size());
  std::uint64_t at = 0;
  for (const PoolChanges::Range &each : changes) {
    const std::uint64_t size = each.end - each.begin;
    std::memcpy(staging.data + at, changes_.card_bytes() + each.begin, size);
    regions.push_back({.srcOffset = staging.offset + at, .dstOffset = each.begin, .size = size});
    at += size;
  }
  const VkCommandBuffer commands = stream.early_commands();
  stream.mark(commands, "what the program changed in its memory");
  vkCmdCopyBuffer(
      commands, staging.buffer, buffer_.handle(), static_cast<std::uint32_t>(regions.size()), regions.data());
  return bytes;
}

std::uint64_t PoolCopy::fetch(GpuStream &stream) {
  const std::vector<PoolChanges::Written> writes = changes_.take_writes();
  if (writes.empty()) {
    return 0;
  }
  const VkCommandBuffer commands = stream.commands();
  full_barrier(commands);
  stream.mark(commands, "results for the program");
  std::uint64_t bytes = 0;
  for (const PoolChanges::Written &each : writes) {
    const std::uint64_t size = each.range.end - each.range.begin;
    bytes += size;
    const Transient result = stream.readback().take(size, 16);
    const VkBufferCopy region{.srcOffset = each.range.begin, .dstOffset = result.offset, .size = size};
    vkCmdCopyBuffer(commands, buffer_.handle(), result.buffer, 1, &region);
    stream.on_finished([this, data = result.data, size] {
      changes_.bring_back({data, size});
    });
  }
  return bytes;
}

} // namespace switchport::nvn
