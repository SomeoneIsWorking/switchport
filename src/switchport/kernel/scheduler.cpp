#include "switchport/kernel/scheduler.h"

#include "switchport/cpu/core.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <utility>

namespace switchport::kernel {

namespace {

inline constexpr std::uint32_t kMutexHasWaiters = 0x40000000;
inline constexpr std::size_t kWorkerCount = 4;
inline constexpr auto kTimeSlice = std::chrono::milliseconds(10);
/// Horizon shares a program's cores in turns only between threads of this priority.
inline constexpr int kTimeSlicePriority = 59;

std::uint32_t &guest_word(std::uint64_t address) {
  return *reinterpret_cast<std::uint32_t *>(address); // NOLINT(performance-no-int-to-ptr)
}

std::uint32_t load(std::uint64_t address) {
  return std::atomic_ref(guest_word(address)).load();
}

void store(std::uint64_t address, std::uint32_t value) {
  std::atomic_ref(guest_word(address)).store(value);
}

std::uint64_t now_nanoseconds() {
  return static_cast<std::uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count());
}

} // namespace

Scheduler::Scheduler(RunThread run_thread, StopCore stop_core, EndCore end_core, Timeline &timeline, bool free_cores)
    : run_thread_(std::move(run_thread)), stop_core_(std::move(stop_core)), end_core_(std::move(end_core)),
      timeline_(timeline), free_cores_(free_cores) {}

Scheduler::~Scheduler() {
  shut_down();
}

void Scheduler::start_cores() {
  for (std::size_t core = 0; core < kCoreCount; ++core) {
    host_threads_.emplace_back([this, core] {
      core_loop(core);
    });
  }
  host_threads_.emplace_back([this] {
    timer_loop();
  });
  for (std::size_t worker = 0; worker < kWorkerCount; ++worker) {
    host_threads_.emplace_back([this] {
      worker_loop();
    });
  }
}

void Scheduler::shut_down() {
  {
    const Lock lock(mutex_);
    stopping_ = true;
    for (std::size_t core = 0; core < kCoreCount; ++core) {
      if (running_[core] != nullptr) {
        stop_core_(core);
      }
      core_wake_[core].notify_all();
    }
    timer_wake_.ring();
    worker_wake_.notify_all();
  }
  for (std::thread &thread : host_threads_) {
    if (thread.joinable() && thread.get_id() != std::this_thread::get_id()) {
      thread.join();
    }
  }
  host_threads_.clear();
}

void Scheduler::set_free_cores(bool free_cores) {
  const Lock lock(mutex_);
  free_cores_ = free_cores;
  for (std::condition_variable &wake : core_wake_) {
    wake.notify_all();
  }
}

void Scheduler::core_loop(std::size_t core) {
  Lock lock(mutex_);
  core_host_[core] = std::this_thread::get_id();
  while (!stopping_) {
    Thread *thread = pick(core);
    if (thread == nullptr) {
      core_idle_[core] = true;
      core_wake_[core].wait(lock);
      core_idle_[core] = false;
      continue;
    }
    thread->state = ThreadState::Running;
    thread->on_core = true;
    thread->core = static_cast<int>(core);
    running_[core] = thread;
    const std::uint64_t ready = thread->ready_order;
    const std::uint64_t woken_by = thread->woken_by;
    const std::uint64_t started = cpu::system_tick();
    lock.unlock();
    run_thread_(core, *thread);
    lock.lock();
    const std::uint64_t ended = cpu::system_tick();
    thread->run_ticks += ended - started;
    timeline_.add({.ready = ready,
                   .begin = started,
                   .end = ended,
                   .id = static_cast<std::uint32_t>(thread->id),
                   .track = static_cast<std::uint8_t>(core),
                   .reason = static_cast<std::uint8_t>(thread->wait),
                   .woken_by = static_cast<std::uint32_t>(woken_by)});
    running_[core] = nullptr;
    thread->on_core = false;
    if (thread->state == ThreadState::Running) {
      make_ready(*thread);
    } else if (thread->state == ThreadState::Ready) {
      notify(*thread);
    } else if (thread->state == ThreadState::Finished) {
      // A guest handle may still name it; the scheduler has no more use for it.
      std::erase_if(threads_, [&](const auto &held) {
        return held.get() == thread;
      });
    }
  }
  lock.unlock();
  end_core_(core);
}

Thread *Scheduler::pick(std::size_t core) {
  for (std::vector<Thread *> &queue : ready_) {
    Thread *best = nullptr;
    bool best_at_home = false;
    for (Thread *thread : queue) {
      const bool at_home = has_core(thread->affinity, core);
      if (thread->on_core || thread->paused || (!free_cores_ && !at_home)) {
        continue;
      }
      if (best == nullptr || (at_home != best_at_home ? at_home : thread->ready_order < best->ready_order)) {
        best = thread;
        best_at_home = at_home;
      }
    }
    if (best != nullptr) {
      std::erase(queue, best);
      return best;
    }
  }
  return nullptr;
}

std::uint64_t Scheduler::caller() const {
  const auto host = std::ranges::find(core_host_, std::this_thread::get_id());
  const Thread *thread =
      host == core_host_.end() ? nullptr : running_[static_cast<std::size_t>(host - core_host_.begin())];
  return thread == nullptr ? 0 : thread->id;
}

void Scheduler::make_ready(Thread &thread) {
  thread.state = ThreadState::Ready;
  thread.ready_order = cpu::system_tick();
  thread.woken_by = caller();
  ready_[static_cast<std::size_t>(thread.priority)].push_back(&thread);
  if (!thread.on_core) {
    notify(thread);
  }
}

std::optional<std::size_t> Scheduler::idle_core(const Thread &thread, std::uint64_t cores) const {
  for (std::size_t step = 0; step < kCoreCount; ++step) {
    const std::size_t core = (static_cast<std::size_t>(thread.core) + step) % kCoreCount;
    if (has_core(cores, core) && core_idle_[core]) {
      return core;
    }
  }
  return std::nullopt;
}

std::optional<std::size_t> Scheduler::core_to_take(const Thread &thread, std::uint64_t cores) const {
  std::optional<std::size_t> victim;
  int least_urgent = thread.priority;
  for (std::size_t core = 0; core < kCoreCount; ++core) {
    if (has_core(cores, core) && running_[core] != nullptr && running_[core]->priority > least_urgent) {
      victim = core;
      least_urgent = running_[core]->priority;
    }
  }
  return victim;
}

void Scheduler::notify(const Thread &thread) {
  if (thread.paused) {
    return;
  }
  const std::uint64_t elsewhere = free_cores_ ? kAllCores : 0;
  std::optional<std::size_t> idle = idle_core(thread, thread.affinity);
  if (!idle) {
    idle = idle_core(thread, elsewhere);
  }
  if (idle) {
    core_idle_[*idle] = false;
    core_wake_[*idle].notify_one();
    return;
  }
  std::optional<std::size_t> victim = core_to_take(thread, thread.affinity);
  if (!victim) {
    victim = core_to_take(thread, elsewhere);
  }
  if (victim) {
    stop_core_(*victim);
  }
}

void Scheduler::add(std::shared_ptr<Thread> thread) {
  const Lock lock(mutex_);
  thread->id = next_thread_id_++;
  threads_.push_back(std::move(thread));
}

void Scheduler::start(Thread &thread) {
  const Lock lock(mutex_);
  make_ready(thread);
}

void Scheduler::exit(Thread &thread) {
  const Lock lock(mutex_);
  thread.state = ThreadState::Finished;
  wake_object_waiters(thread);
  stop_core_(static_cast<std::size_t>(thread.core));
}

void Scheduler::begin_wait(Thread &thread, WaitReason reason, std::int64_t timeout) {
  thread.state = ThreadState::Waiting;
  thread.wait = reason;
  ++thread.wait_serial;
  if (timeout > 0) {
    const auto entry = deadlines_.emplace(now_nanoseconds() + static_cast<std::uint64_t>(timeout),
                                          Deadline{&thread, thread.wait_serial});
    if (entry == deadlines_.begin()) {
      timer_wake_.ring();
    }
  }
  stop_core_(static_cast<std::size_t>(thread.core));
}

void Scheduler::detach(Thread &thread) {
  std::erase(condition_waiters_, &thread);
  std::erase(address_waiters_, &thread);
  thread.wait_objects.clear();
  if (thread.mutex_owner != nullptr) {
    Thread &owner = *thread.mutex_owner;
    std::erase(owner.mutex_waiters, &thread);
    thread.mutex_owner = nullptr;
    update_inherited_priority(owner);
  }
}

void Scheduler::wake(Thread &thread, WakeValues values) {
  detach(thread);
  thread.wait = WaitReason::None;
  ++thread.wait_serial;
  thread.wake_x0 = values.x0;
  thread.wake_x1 = values.x1;
  make_ready(thread);
}

void Scheduler::time_out(Thread &thread) {
  switch (thread.wait) {
  case WaitReason::Sleep:
    wake(thread, {.x0 = 0});
    thread.wake_x0.reset();
    break;
  case WaitReason::Condition: {
    // The thread returns without the mutex; the guest library takes it again itself.
    const std::uint64_t condition = thread.wait_address;
    wake(thread, {.x0 = result::kTimedOut.value});
    const bool waited_on = std::ranges::any_of(condition_waiters_, [&](const Thread *other) {
      return other->wait_address == condition;
    });
    if (!waited_on) {
      store(condition, 0);
    }
    break;
  }
  default:
    wake(thread, {.x0 = result::kTimedOut.value});
  }
}

void Scheduler::timer_loop() {
  Lock lock(mutex_);
  auto next_slice = std::chrono::steady_clock::now() + kTimeSlice;
  while (!stopping_) {
    const std::uint64_t now = now_nanoseconds();
    while (!deadlines_.empty() && deadlines_.begin()->first <= now) {
      const Deadline due = deadlines_.begin()->second;
      deadlines_.erase(deadlines_.begin());
      const bool alive = std::ranges::any_of(threads_, [&](const auto &thread) {
        return thread.get() == due.thread;
      });
      if (alive && due.thread->wait_serial == due.serial && due.thread->state == ThreadState::Waiting) {
        time_out(*due.thread);
      }
    }
    if (std::chrono::steady_clock::now() >= next_slice) {
      next_slice = std::chrono::steady_clock::now() + kTimeSlice;
      for (std::size_t core = 0; core < kCoreCount; ++core) {
        const Thread *running = running_[core];
        if (running != nullptr && running->priority == kTimeSlicePriority &&
            !ready_[static_cast<std::size_t>(running->priority)].empty()) {
          stop_core_(core);
        }
      }
    }
    auto until = next_slice;
    if (!deadlines_.empty()) {
      until =
          std::min(until, std::chrono::steady_clock::time_point(std::chrono::nanoseconds(deadlines_.begin()->first)));
    }
    timer_wake_.sleep_until(lock, until);
  }
}

void Scheduler::worker_loop() {
  Lock lock(mutex_);
  while (true) {
    worker_wake_.wait(lock, [this] {
      return stopping_ || !work_.empty();
    });
    if (stopping_) {
      return;
    }
    const std::function<void()> work = std::move(work_.front());
    work_.pop_front();
    lock.unlock();
    work();
    lock.lock();
  }
}

std::optional<WakeValues>
Scheduler::wait_objects(Thread &current, std::vector<std::shared_ptr<Waitable>> objects, std::int64_t timeout) {
  const Lock lock(mutex_);
  for (std::size_t index = 0; index < objects.size(); ++index) {
    if (objects[index]->signaled()) {
      return WakeValues{.x0 = 0, .x1 = index};
    }
  }
  if (timeout == 0) {
    return WakeValues{.x0 = result::kTimedOut.value};
  }
  if (current.cancel_pending) {
    current.cancel_pending = false;
    return WakeValues{.x0 = result::kCancelled.value};
  }
  current.wait_objects = std::move(objects);
  begin_wait(current, WaitReason::Objects, timeout);
  return std::nullopt;
}

void Scheduler::wake_object_waiters(const Waitable &object) {
  for (const auto &thread : threads_) {
    if (thread->state != ThreadState::Waiting || thread->wait != WaitReason::Objects) {
      continue;
    }
    const auto found = std::ranges::find_if(thread->wait_objects, [&](const auto &held) {
      return held.get() == &object;
    });
    if (found != thread->wait_objects.end()) {
      const auto index = static_cast<std::uint64_t>(found - thread->wait_objects.begin());
      wake(*thread, {.x0 = 0, .x1 = index});
    }
  }
}

void Scheduler::sleep(Thread &current, std::int64_t nanoseconds) {
  const Lock lock(mutex_);
  begin_wait(current, WaitReason::Sleep, std::max<std::int64_t>(nanoseconds, 1));
}

void Scheduler::yield(Thread &current, bool allow_migration) {
  const Lock lock(mutex_);
  (void)allow_migration;
  // Any waiting thread of this priority was made ready earlier, so it goes first.
  if (!ready_[static_cast<std::size_t>(current.priority)].empty()) {
    stop_core_(static_cast<std::size_t>(current.core));
  }
}

void Scheduler::update_inherited_priority(Thread &thread) {
  int priority = thread.base_priority;
  for (const Thread *waiter : thread.mutex_waiters) {
    priority = std::min(priority, waiter->priority);
  }
  if (priority == thread.priority) {
    return;
  }
  if (thread.state == ThreadState::Ready) {
    std::erase(ready_[static_cast<std::size_t>(thread.priority)], &thread);
    thread.priority = priority;
    ready_[static_cast<std::size_t>(priority)].push_back(&thread);
    if (!thread.on_core) {
      notify(thread);
    }
  } else {
    thread.priority = priority;
  }
  if (thread.mutex_owner != nullptr) {
    update_inherited_priority(*thread.mutex_owner);
  }
}

std::optional<WakeValues> Scheduler::lock_mutex(Thread &current,
                                                const std::shared_ptr<Thread> &owner,
                                                Handle owner_handle,
                                                std::uint64_t address,
                                                std::uint32_t tag) {
  const Lock lock(mutex_);
  if (load(address) != (owner_handle | kMutexHasWaiters)) {
    return WakeValues{};
  }
  if (owner == nullptr) {
    return WakeValues{.x0 = result::kInvalidHandle.value};
  }
  current.mutex_address = address;
  current.mutex_tag = tag;
  current.mutex_owner = owner.get();
  owner->mutex_waiters.push_back(&current);
  begin_wait(current, WaitReason::Mutex, kForever);
  update_inherited_priority(*owner);
  return std::nullopt;
}

void Scheduler::release_mutex(Thread &current, std::uint64_t address) {
  std::vector<Thread *> waiters;
  std::erase_if(current.mutex_waiters, [&](Thread *waiter) {
    const bool here = waiter->mutex_address == address;
    if (here) {
      waiters.push_back(waiter);
    }
    return here;
  });
  if (waiters.empty()) {
    store(address, 0);
    return;
  }
  const auto next = std::ranges::min_element(waiters, {}, &Thread::priority);
  Thread &owner = **next;
  waiters.erase(next);
  owner.mutex_owner = nullptr;
  for (Thread *waiter : waiters) {
    waiter->mutex_owner = &owner;
    owner.mutex_waiters.push_back(waiter);
  }
  store(address, owner.mutex_tag | (waiters.empty() ? 0 : kMutexHasWaiters));
  update_inherited_priority(current);
  update_inherited_priority(owner);
  wake(owner, {});
}

void Scheduler::unlock_mutex(Thread &current, std::uint64_t address) {
  const Lock lock(mutex_);
  release_mutex(current, address);
}

void Scheduler::wait_condition(
    Thread &current, std::uint64_t mutex, std::uint64_t condition, std::uint32_t tag, std::int64_t timeout) {
  const Lock lock(mutex_);
  if (timeout == 0) {
    release_mutex(current, mutex);
    current.wake_x0 = result::kTimedOut.value;
    stop_core_(static_cast<std::size_t>(current.core));
    return;
  }
  // Before the mutex is free: whoever takes it next reads this word to know whether to signal.
  store(condition, 1);
  release_mutex(current, mutex);
  current.mutex_address = mutex;
  current.mutex_tag = tag;
  current.wait_address = condition;
  condition_waiters_.push_back(&current);
  begin_wait(current, WaitReason::Condition, timeout);
}

void Scheduler::hand_mutex_or_queue(Thread &waiter) {
  std::atomic_ref word(guest_word(waiter.mutex_address));
  std::uint32_t held = word.load();
  while (!word.compare_exchange_weak(held, held == 0 ? waiter.mutex_tag : held | kMutexHasWaiters)) {
  }
  if (held == 0) {
    wake(waiter, {});
    return;
  }
  const Handle owner_handle = held & ~kMutexHasWaiters;
  const auto owner = std::ranges::find_if(threads_, [&](const auto &thread) {
    return thread->handle == owner_handle;
  });
  if (owner == threads_.end()) {
    wake(waiter, {.x0 = result::kInvalidState.value});
    return;
  }
  waiter.wait = WaitReason::Mutex;
  ++waiter.wait_serial;
  waiter.mutex_owner = owner->get();
  (*owner)->mutex_waiters.push_back(&waiter);
  update_inherited_priority(**owner);
}

void Scheduler::signal_condition(std::uint64_t condition, std::int32_t count) {
  const Lock lock(mutex_);
  std::int32_t signaled = 0;
  while (count <= 0 || signaled < count) {
    Thread *best = nullptr;
    for (Thread *thread : condition_waiters_) {
      if (thread->wait_address == condition && (best == nullptr || thread->priority < best->priority)) {
        best = thread;
      }
    }
    if (best == nullptr) {
      break;
    }
    std::erase(condition_waiters_, best);
    hand_mutex_or_queue(*best);
    ++signaled;
  }
  const bool waited_on = std::ranges::any_of(condition_waiters_, [&](const Thread *thread) {
    return thread->wait_address == condition;
  });
  if (!waited_on) {
    store(condition, 0);
  }
}

std::optional<WakeValues> Scheduler::wait_address(
    Thread &current, std::uint64_t address, std::uint32_t type, std::int32_t value, std::int64_t timeout) {
  enum Type : std::uint32_t { IfLess = 0, DecrementIfLess = 1, IfEqual = 2 };
  const Lock lock(mutex_);
  std::atomic_ref word(reinterpret_cast<std::int32_t &>(guest_word(address)));
  std::int32_t found = word.load();
  if (type == DecrementIfLess) {
    while (found < value && !word.compare_exchange_weak(found, found - 1)) {
    }
  }
  if (type == IfEqual ? found != value : found >= value) {
    return WakeValues{.x0 = result::kInvalidState.value};
  }
  if (timeout == 0) {
    return WakeValues{.x0 = result::kTimedOut.value};
  }
  current.wait_address = address;
  address_waiters_.push_back(&current);
  begin_wait(current, WaitReason::Address, timeout);
  return std::nullopt;
}

Result Scheduler::signal_address(std::uint64_t address, std::uint32_t type, std::int32_t value, std::int32_t count) {
  enum Type : std::uint32_t { Plain = 0, IncrementIfEqual = 1, ModifyByWaitersIfEqual = 2 };
  const Lock lock(mutex_);
  std::vector<Thread *> waiters;
  std::ranges::copy_if(address_waiters_, std::back_inserter(waiters), [&](const Thread *thread) {
    return thread->wait_address == address;
  });
  std::ranges::stable_sort(waiters, {}, &Thread::priority);
  if (type != Plain) {
    std::int32_t next = value + 1;
    if (type == ModifyByWaitersIfEqual) {
      const auto waiting = static_cast<std::int32_t>(waiters.size());
      if (count <= 0) {
        next = waiting > 0 ? value - 2 : value + 1;
      } else if (waiting == 0) {
        next = value + 1;
      } else {
        next = waiting <= count ? value - 1 : value;
      }
    }
    std::int32_t expected = value;
    if (!std::atomic_ref(reinterpret_cast<std::int32_t &>(guest_word(address)))
             .compare_exchange_strong(expected, next)) {
      return result::kInvalidState;
    }
  }
  std::int32_t woken = 0;
  for (Thread *thread : waiters) {
    if (count > 0 && woken == count) {
      break;
    }
    wake(*thread, {});
    ++woken;
  }
  return kSuccess;
}

void Scheduler::run_on_host(Thread &current, std::function<WakeValues()> work) {
  const Lock lock(mutex_);
  begin_wait(current, WaitReason::Host, kForever);
  work_.emplace_back([this, &current, work = std::move(work)] {
    const WakeValues values = work();
    const Lock done(mutex_);
    wake(current, values);
  });
  worker_wake_.notify_one();
}

void Scheduler::signal(Event &event) {
  const Lock lock(mutex_);
  if (!event.signaled_) {
    event.signaled_ = true;
    wake_object_waiters(event);
  }
}

void Scheduler::clear(Event &event) {
  const Lock lock(mutex_);
  event.signaled_ = false;
}

bool Scheduler::reset(Event &event) {
  const Lock lock(mutex_);
  return std::exchange(event.signaled_, false);
}

void Scheduler::cancel_wait(Thread &thread) {
  const Lock lock(mutex_);
  if (thread.state == ThreadState::Waiting && thread.wait == WaitReason::Objects) {
    wake(thread, {.x0 = result::kCancelled.value});
  } else {
    thread.cancel_pending = true;
  }
}

void Scheduler::set_priority(Thread &thread, int priority) {
  const Lock lock(mutex_);
  thread.base_priority = priority;
  update_inherited_priority(thread);
}

void Scheduler::set_affinity(Thread &thread, int ideal_core, std::uint64_t affinity) {
  const Lock lock(mutex_);
  thread.ideal_core = ideal_core;
  thread.affinity = affinity;
  if (!free_cores_ && thread.state == ThreadState::Running &&
      !has_core(affinity, static_cast<std::size_t>(thread.core))) {
    stop_core_(static_cast<std::size_t>(thread.core));
  }
}

void Scheduler::set_paused(Thread &thread, bool paused) {
  const Lock lock(mutex_);
  thread.paused = paused;
  if (paused && thread.state == ThreadState::Running) {
    stop_core_(static_cast<std::size_t>(thread.core));
  } else if (!paused && thread.state == ThreadState::Ready) {
    notify(thread);
  }
}

void Scheduler::visit_threads(const std::function<void(const Thread &)> &visit) const {
  const Lock lock(mutex_);
  for (const auto &thread : threads_) {
    visit(*thread);
  }
}

std::shared_ptr<Thread> Scheduler::find_thread(std::uint64_t id) const {
  const Lock lock(mutex_);
  const auto found = std::ranges::find_if(threads_, [&](const auto &thread) {
    return thread->id == id;
  });
  return found == threads_.end() ? nullptr : *found;
}

} // namespace switchport::kernel
