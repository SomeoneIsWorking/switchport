#include "switchport/history/background_work.h"

#include <SDL3/SDL_thread.h>

#include <algorithm>
#include <cstddef>
#include <utility>

namespace switchport::history {

BackgroundWork::BackgroundWork() {
  // The first pictures need the results within seconds, and most of the time is the graphics driver's.
  const std::size_t threads = std::clamp<std::size_t>(std::thread::hardware_concurrency() / 4, 1, 4);
  for (std::size_t i = 0; i < threads; ++i) {
    threads_.emplace_back([this](const std::stop_token &stop) {
      work(stop);
    });
  }
}

BackgroundWork::~BackgroundWork() {
  end();
}

void BackgroundWork::add(std::function<void()> job) {
  {
    const std::lock_guard lock(mutex_);
    jobs_.push_back(std::move(job));
  }
  more_.notify_one();
}

void BackgroundWork::add_later(std::function<void()> job) {
  {
    const std::lock_guard lock(mutex_);
    later_.push_back(std::move(job));
  }
  more_.notify_one();
}

void BackgroundWork::end() {
  threads_.clear();
}

void BackgroundWork::work(const std::stop_token &stop) {
  SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
  std::unique_lock lock(mutex_);
  while (more_.wait(lock, stop, [this] {
    return !jobs_.empty() || !later_.empty();
  }) && !stop.stop_requested()) {
    auto &from = jobs_.empty() ? later_ : jobs_;
    const std::function<void()> job = std::move(from.front());
    from.pop_front();
    lock.unlock();
    job();
    lock.lock();
  }
}

} // namespace switchport::history
