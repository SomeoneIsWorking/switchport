#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace switchport::nvn {

/// Which parts of a memory pool the program flushed. Any thread may note a flush.
class FlushCounts {
public:
  explicit FlushCounts(std::uint64_t size) : counts_(size / kPart + 1) {}

  void note(std::uint64_t offset, std::uint64_t size) {
    for_parts(counts_, offset, size, [](std::atomic<std::uint32_t> &count) {
      count.fetch_add(1, std::memory_order_release);
    });
  }

  /// Another number than before when part of the range, or something close to it, was flushed in between.
  [[nodiscard]] std::uint64_t of(std::uint64_t offset, std::uint64_t size) const {
    std::uint64_t sum = 0;
    for_parts(counts_, offset, size, [&sum](const std::atomic<std::uint32_t> &count) {
      sum += count.load(std::memory_order_acquire);
    });
    return sum;
  }

private:
  static constexpr std::uint64_t kPart = 0x10000;

  static void for_parts(auto &counts, std::uint64_t offset, std::uint64_t size, auto &&each) {
    if (size == 0) {
      return;
    }
    const std::size_t end = std::min<std::size_t>((offset + size - 1) / kPart + 1, counts.size());
    for (std::size_t part = offset / kPart; part < end; ++part) {
      each(counts[part]);
    }
  }

  std::vector<std::atomic<std::uint32_t>> counts_;
};

} // namespace switchport::nvn
