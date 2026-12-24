#pragma once

#include "switchport/kernel/alarm.h"
#include "switchport/kernel/objects.h"
#include "switchport/timeline/timeline.h"

#include <array>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

namespace switchport::kernel {

inline constexpr std::size_t kCoreCount = 4;
inline constexpr std::int64_t kForever = -1;

/// Results a waiting call returns with once its thread runs again.
struct WakeValues {
  std::uint64_t x0 = 0;
  std::optional<std::uint64_t> x1 = std::nullopt;
};

/// Runs guest threads on the emulated cores, one host thread per core, by priority as Horizon does.
/// A guest thread that waits gives its core up; host work that may block runs on worker threads.
class Scheduler {
public:
  /// `run_core` is called on the core's host thread for each turn: load the thread, run, save.
  using RunThread = std::function<void(std::size_t core, Thread &thread)>;
  using StopCore = std::function<void(std::size_t core)>;

  Scheduler(RunThread run_thread, StopCore stop_core, Timeline &timeline);
  ~Scheduler();
  Scheduler(const Scheduler &) = delete;
  Scheduler &operator=(const Scheduler &) = delete;

  void start_cores();
  void shut_down();

  void add(std::shared_ptr<Thread> thread);
  void start(Thread &thread);
  void exit(Thread &thread);

  /// The calls below are made by the running `current` thread. Each either finishes at once and
  /// returns values, or puts the thread to sleep and returns nothing.
  std::optional<WakeValues>
  wait_objects(Thread &current, std::vector<std::shared_ptr<Waitable>> objects, std::int64_t timeout);
  void sleep(Thread &current, std::int64_t nanoseconds);
  void yield(Thread &current, bool allow_migration);
  std::optional<WakeValues> lock_mutex(Thread &current,
                                       const std::shared_ptr<Thread> &owner,
                                       Handle owner_handle,
                                       std::uint64_t address,
                                       std::uint32_t tag);
  void unlock_mutex(Thread &current, std::uint64_t address);
  void wait_condition(
      Thread &current, std::uint64_t mutex, std::uint64_t condition, std::uint32_t tag, std::int64_t timeout);
  std::optional<WakeValues>
  wait_address(Thread &current, std::uint64_t address, std::uint32_t type, std::int32_t value, std::int64_t timeout);
  /// Runs `work` on a host thread while the guest thread waits; it returns with the work's values.
  void run_on_host(Thread &current, std::function<WakeValues()> work);

  void signal_condition(std::uint64_t condition, std::int32_t count);
  Result signal_address(std::uint64_t address, std::uint32_t type, std::int32_t value, std::int32_t count);
  void signal(Event &event);
  void clear(Event &event);
  /// Clears a signaled event; false when it was not signaled.
  bool reset(Event &event);
  void cancel_wait(Thread &thread);
  void set_priority(Thread &thread, int priority);
  void set_affinity(Thread &thread, int ideal_core, std::uint64_t affinity);
  void set_paused(Thread &thread, bool paused);

  void visit_threads(const std::function<void(const Thread &)> &visit) const;
  [[nodiscard]] std::shared_ptr<Thread> find_thread(std::uint64_t id) const;

private:
  using Lock = std::unique_lock<std::mutex>;

  void core_loop(std::size_t core);
  void timer_loop();
  void worker_loop();
  Thread *pick(std::size_t core);
  void make_ready(Thread &thread);
  void notify(const Thread &thread);
  void begin_wait(Thread &thread, WaitReason reason, std::int64_t timeout);
  void wake(Thread &thread, WakeValues values);
  void time_out(Thread &thread);
  void detach(Thread &thread);
  void update_inherited_priority(Thread &thread);
  void release_mutex(Thread &current, std::uint64_t address);
  void hand_mutex_or_queue(Thread &waiter);
  void wake_object_waiters(const Waitable &object);

  RunThread run_thread_;
  StopCore stop_core_;
  Timeline &timeline_;

  mutable std::mutex mutex_;
  std::vector<std::shared_ptr<Thread>> threads_;
  std::array<std::vector<Thread *>, kLowestPriority + 1> ready_;
  std::array<Thread *, kCoreCount> running_{};
  std::array<std::condition_variable, kCoreCount> core_wake_;
  std::array<bool, kCoreCount> core_idle_{};
  std::vector<Thread *> condition_waiters_;
  std::vector<Thread *> address_waiters_;
  struct Deadline {
    Thread *thread;
    std::uint64_t serial;
  };
  std::multimap<std::uint64_t, Deadline> deadlines_;
  Alarm timer_wake_;
  std::condition_variable worker_wake_;
  std::deque<std::function<void()>> work_;
  std::uint64_t next_thread_id_ = 1;
  bool stopping_ = false;
  std::vector<std::thread> host_threads_;
};

} // namespace switchport::kernel
