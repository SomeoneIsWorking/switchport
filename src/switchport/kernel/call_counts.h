#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <vector>

namespace switchport::kernel {

/// How often each core left the program for the host, by the number of the call.
class CallCounts {
public:
  explicit CallCounts(std::size_t cores) : cores_(cores) {}

  /// Before the cores run.
  void prepare(std::size_t numbers) {
    for (Numbers &core : cores_) {
      core = Numbers(numbers);
    }
  }
  /// Only on the core's own thread, so that no other writes the same count.
  void add(std::size_t core, std::size_t number) {
    std::atomic<std::uint64_t> &count = cores_[core][number];
    count.store(count.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
  }
  [[nodiscard]] std::uint64_t total(std::size_t number) const {
    return std::accumulate(cores_.begin(), cores_.end(), std::uint64_t{0}, [&](std::uint64_t sum, const Numbers &core) {
      return core.empty() ? sum : sum + core[number].load(std::memory_order_relaxed);
    });
  }

private:
  using Numbers = std::vector<std::atomic<std::uint64_t>>;
  std::vector<Numbers> cores_;
};

} // namespace switchport::kernel
