#include "switchport/nvn/submission.h"

#include "switchport/cpu/core.h"

#include <lucent/log.h>

#include <exception>
#include <future>
#include <memory>

namespace switchport::nvn {

void FenceLine::reach(std::uint64_t fence) {
  {
    const std::lock_guard lock(mutex_);
    reached_.store(fence, std::memory_order_release);
  }
  changed_.notify_all();
}

bool FenceLine::wait(std::uint64_t fence, std::chrono::nanoseconds timeout) const {
  if (reached() >= fence) {
    return true;
  }
  std::unique_lock lock(mutex_);
  return changed_.wait_for(lock, timeout, [&] {
    return reached() >= fence;
  });
}

RenderThread::RenderThread(Timeline &timeline)
    : timeline_(timeline), thread_([this] {
        run();
      }) {}

RenderThread::~RenderThread() {
  stop();
}

void RenderThread::stop() {
  {
    const std::lock_guard lock(mutex_);
    stopping_ = true;
  }
  posted_.notify_all();
  if (thread_.joinable()) {
    thread_.join();
  }
}

void RenderThread::post(std::function<void()> job) {
  {
    const std::lock_guard lock(mutex_);
    if (stopping_) {
      return;
    }
    jobs_.push_back({.run = std::move(job), .posted = cpu::system_tick()});
  }
  posted_.notify_one();
}

void RenderThread::run_now(std::function<void()> job) {
  const auto done = std::make_shared<std::promise<void>>();
  const std::future<void> finished = done->get_future();
  post([job = std::move(job), done] {
    job();
    done->set_value();
  });
  finished.wait();
}

void RenderThread::run() {
  while (true) {
    Job job;
    {
      std::unique_lock lock(mutex_);
      posted_.wait(lock, [this] {
        return stopping_ || !jobs_.empty();
      });
      if (jobs_.empty()) {
        return;
      }
      job = std::move(jobs_.front());
      jobs_.pop_front();
    }
    const std::uint64_t begin = cpu::system_tick();
    try {
      job.run();
    } catch (const std::exception &error) {
      lucent::error("nvn", "the renderer stopped: {}", error.what());
      failed_ = true;
      const std::lock_guard lock(mutex_);
      stopping_ = true;
      jobs_.clear();
      return;
    }
    timeline_.add(
        {.ready = job.posted, .begin = begin, .end = cpu::system_tick(), .id = 0, .track = Timeline::Renderer});
  }
}

} // namespace switchport::nvn
