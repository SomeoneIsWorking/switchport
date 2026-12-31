#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <stop_token>
#include <thread>
#include <vector>

namespace switchport::history {

/// Runs jobs in their order on threads of low priority, so that the program does not wait for them.
class BackgroundWork {
public:
  /// Starts as many threads as preparing for the graphics driver may take.
  BackgroundWork();
  ~BackgroundWork();
  BackgroundWork(const BackgroundWork &) = delete;
  BackgroundWork &operator=(const BackgroundWork &) = delete;

  void add(std::function<void()> job);
  /// Runs after everything that `add` gave, for what may turn out not to be needed.
  void add_later(std::function<void()> job);
  /// Waits for the jobs at work and drops the others. What is added later never runs.
  void end();

private:
  void work(const std::stop_token &stop);

  std::mutex mutex_;
  std::condition_variable_any more_;
  std::deque<std::function<void()>> jobs_;
  std::deque<std::function<void()>> later_;
  /// The last member: the threads use the others.
  std::vector<std::jthread> threads_;
};

} // namespace switchport::history
