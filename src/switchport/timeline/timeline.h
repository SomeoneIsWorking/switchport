#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace switchport {

/// Who did what and when, over the last seconds: the emulated cores, the renderer's thread and the graphics card.
/// Times are console ticks (cpu::system_tick).
class Timeline {
public:
  /// The emulated cores are tracks 0 to 3.
  enum Track : std::uint8_t { Core = 0, Renderer = 4, GraphicsCard = 5, Present = 6 };

  struct Span {
    /// When the work could have begun: its thread was ready, its job posted.
    std::uint64_t ready = 0;
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    /// The guest thread, the batch or the picture.
    std::uint32_t id = 0;
    std::uint8_t track = 0;
    /// Why the thread stopped: a kernel::WaitReason.
    std::uint8_t reason = 0;
    /// The guest thread that made this one ready; 0 for the host: a timer, the graphics card, a finished call.
    std::uint32_t woken_by = 0;
  };

  void add(const Span &span);
  /// One line per span, oldest first: track, id, reason, then ready, begin, end and woken_by.
  [[nodiscard]] std::string describe() const;

private:
  static constexpr std::size_t kSpans = std::size_t{1} << 17U;
  mutable std::mutex mutex_;
  std::vector<Span> spans_;
  std::size_t next_ = 0;
};

} // namespace switchport
