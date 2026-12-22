#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace switchport::nvn {

/// Numbered points in the program's command stream, reached in order.
class FenceLine {
public:
  [[nodiscard]] std::uint64_t next() {
    return ++last_;
  }
  [[nodiscard]] std::uint64_t last() const {
    return last_;
  }
  [[nodiscard]] std::uint64_t reached() const {
    return reached_.load(std::memory_order_acquire);
  }
  void reach(std::uint64_t fence);
  /// False when the time ran out first.
  bool wait(std::uint64_t fence, std::chrono::nanoseconds timeout) const;

private:
  std::atomic<std::uint64_t> last_{0};
  std::atomic<std::uint64_t> reached_{0};
  mutable std::mutex mutex_;
  mutable std::condition_variable changed_;
};

/// The renderer's thread: runs what the program's queue was given, in order.
class RenderThread {
public:
  RenderThread();
  ~RenderThread();
  RenderThread(const RenderThread &) = delete;
  RenderThread &operator=(const RenderThread &) = delete;

  void post(std::function<void()> job);
  /// Posts a job and waits until it is done or will never be.
  void run_now(std::function<void()> job);
  /// Finishes the jobs posted so far and takes no more.
  void stop();

private:
  void run();

  std::mutex mutex_;
  std::condition_variable posted_;
  std::deque<std::function<void()>> jobs_;
  bool stopping_ = false;
  std::thread thread_;
};

} // namespace switchport::nvn
