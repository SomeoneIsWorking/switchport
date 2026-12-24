#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace switchport::kernel {

/// Sleeps until a time or until it is rung. Programs sleep for a few microseconds at a time, and condition variables on
/// Windows count in milliseconds.
class Alarm {
public:
  Alarm();
  ~Alarm();
  Alarm(const Alarm &) = delete;
  Alarm &operator=(const Alarm &) = delete;

  /// Gives the lock back while it sleeps. One thread sleeps; it may wake early.
  void sleep_until(std::unique_lock<std::mutex> &lock, std::chrono::steady_clock::time_point until);
  /// Call with the lock held.
  void ring();

private:
#ifdef _WIN32
  void *rung_;
  void *timer_;
#else
  std::condition_variable rung_;
#endif
};

} // namespace switchport::kernel
