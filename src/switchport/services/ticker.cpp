#include "switchport/services/ticker.h"

#include <algorithm>

namespace switchport::services {

Ticker::Ticker(std::chrono::nanoseconds period, std::function<void()> tick)
    : thread_([this, period, tick = std::move(tick)] {
        auto next = std::chrono::steady_clock::now();
        std::unique_lock lock(mutex_);
        while (!stopping_) {
          lock.unlock();
          tick();
          next = std::max(next + period, std::chrono::steady_clock::now());
          lock.lock();
          wake_.wait_until(lock, next, [this] {
            return stopping_;
          });
        }
      }) {}

Ticker::~Ticker() {
  {
    const std::lock_guard lock(mutex_);
    stopping_ = true;
  }
  wake_.notify_all();
  thread_.join();
}

} // namespace switchport::services
