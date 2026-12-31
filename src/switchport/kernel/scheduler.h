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
inline constexpr std::uint64_t kAllCores = (std::uint64_t{1} << kCoreCount) - 1;

[[nodiscard]] constexpr bool has_core(std::uint64_t cores, std::size_t core) {
  return (cores >> core & 1U) != 0;
}

inline constexpr std::int64_t kForever = -1;

/// Results a waiting call returns with once its thread runs again.
struct WakeValues {
  std::uint64_t x0 = 0;
  std::optional<std::uint64_t> x1 = std::nullopt;
};

/// Runs guest threads on the emulated cores, one host thread per core, by priority as Horizon does.
/// With `free_cores` the cores a program names for a thread are only preferred: a ready thread takes any idle one.
/// A guest thread that waits gives its core up; host work that may block runs on worker threads.
class Scheduler {
public:
  /// `run_core` is called on the core's host thread for each turn: load the thread, run, save.
  using RunThread = std::function<void(std::size_t core, Thread &thread)>;
  using StopCore = std::function<void(std::size_t core)>;
  /// Called on the core's host thread after its last turn.
  using EndCore = std::function<void(std::size_t core)>;

  Scheduler(RunThread run_thread, StopCore stop_core, EndCore end_core, Timeline &timeline, bool free_cores);
  ~Scheduler();
  Scheduler(const Scheduler &) = delete;
  Scheduler &operator=(const Scheduler &) = delete;

  void start_cores();
  void shut_down();
  /// Callable from any thread, while the program runs too.
  void set_free_cores(bool free_cores);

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
  /// The guest thread this host thread is running; 0 on any other host thread.
  [[nodiscard]] std::uint64_t caller() const;
  void make_ready(Thread &thread);
  void notify(const Thread &thread);
  /// The core among `cores` that has nothing to do and is not yet called.
  [[nodiscard]] std::optional<std::size_t> idle_core(const Thread &thread, std::uint64_t cores) const;
  /// The core among `cores` running the least urgent thread, when `thread` goes before it.
  [[nodiscard]] std::optional<std::size_t> core_to_take(const Thread &thread, std::uint64_t cores) const;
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
  EndCore end_core_;
  Timeline &timeline_;
  bool free_cores_;

  mutable std::mutex mutex_;
  std::vector<std::shared_ptr<Thread>> threads_;
  std::array<std::vector<Thread *>, kLowestPriority + 1> ready_;
  std::array<Thread *, kCoreCount> running_{};
  std::array<std::thread::id, kCoreCount> core_host_{};
  std::array<std::condition_variable, kCoreCount> core_wake_;
  /// Asleep, and not called since.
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
