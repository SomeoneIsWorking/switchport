#include "switchport/nvn/frame_trace.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>

namespace switchport::nvn {

std::optional<std::string> FrameTrace::take(std::chrono::milliseconds timeout) {
  std::unique_lock lock(mutex_);
  wanted_ = true;
  finished_.reset();
  taken_.wait_for(lock, timeout, [this] {
    return finished_.has_value();
  });
  return std::exchange(finished_, std::nullopt);
}

void FrameTrace::next_frame() {
  const std::lock_guard lock(mutex_);
  if (on_) {
    finished_ = std::exchange(text_, {});
    taken_.notify_all();
  }
  on_ = std::exchange(wanted_, false);
}

namespace {
/// Longer traces are read by a program, which needs every bit.
constexpr std::size_t kReadable = 64;
} // namespace

std::string words(const PoolStore &pools, const NVNbufferRange &range, std::size_t count) {
  const std::size_t bytes = std::min<std::size_t>(count * sizeof(std::uint32_t), range.size) / 4 * 4;
  const std::uint8_t *data = pools.host(range.address, bytes);
  std::string text;
  for (std::size_t at = 0; data != nullptr && at < bytes; at += sizeof(std::uint32_t)) {
    std::uint32_t word = 0;
    std::memcpy(&word, data + at, sizeof(word));
    const auto number = std::bit_cast<float>(word);
    const bool plain = count <= kReadable && std::abs(number) > 1e-5F && std::abs(number) < 1e7F;
    text += plain ? std::format(" {:.4g}", number) : std::format(" {:x}", word);
  }
  return text;
}

} // namespace switchport::nvn
