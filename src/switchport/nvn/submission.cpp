#include "switchport/nvn/submission.h"

#include <lucent/log.h>

#include <exception>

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
    return changed_.wait_for(lock, timeout, [&] { return reached() >= fence; });
}

RenderThread::RenderThread() : thread_([this] { run(); }) {}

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
        jobs_.push_back(std::move(job));
    }
    posted_.notify_one();
}

void RenderThread::run() {
    while (true) {
        std::function<void()> job;
        {
            std::unique_lock lock(mutex_);
            posted_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
            if (jobs_.empty()) {
                return;
            }
            job = std::move(jobs_.front());
            jobs_.pop_front();
        }
        try {
            job();
        } catch (const std::exception& error) {
            lucent::error("nvn", "the renderer stopped: {}", error.what());
            const std::lock_guard lock(mutex_);
            stopping_ = true;
            jobs_.clear();
            return;
        }
    }
}

} // namespace switchport::nvn
