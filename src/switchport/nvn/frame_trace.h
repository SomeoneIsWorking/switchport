#pragma once

#include "switchport/nvn/pools.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <format>
#include <mutex>
#include <optional>
#include <string>

namespace switchport::nvn {

/// Everything the renderer does for one frame as text, when a maintainer asks for it.
class FrameTrace {
public:
  /// The next whole frame; nothing when none comes in time. Any thread may ask.
  [[nodiscard]] std::optional<std::string> take(std::chrono::milliseconds timeout);

  [[nodiscard]] bool on() const {
    return on_;
  }
  template <typename... Arguments> void line(std::format_string<Arguments...> text, Arguments &&...arguments) {
    if (on_) {
      std::format_to(std::back_inserter(text_), text, std::forward<Arguments>(arguments)...);
      text_ += '\n';
    }
  }
  /// On the renderer's thread, between two frames.
  void next_frame();

private:
  bool on_ = false;
  std::string text_;
  std::mutex mutex_;
  std::condition_variable taken_;
  bool wanted_ = false;
  std::optional<std::string> finished_;
};

/// The first words of a range: hexadecimal, except that up to 64 of them show as numbers where they look like numbers.
[[nodiscard]] std::string words(const PoolStore &pools, const NVNbufferRange &range, std::size_t count);

} // namespace switchport::nvn
