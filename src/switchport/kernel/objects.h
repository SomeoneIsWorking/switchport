#pragma once

#include "switchport/cpu/core.h"
#include "switchport/kernel/result.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace switchport::ipc {
class Session;
}

namespace switchport::kernel {

using Handle = std::uint32_t;

/// Anything a guest handle can name. All state is guarded by the scheduler's lock.
class Object {
public:
  Object() = default;
  virtual ~Object() = default;
  Object(const Object &) = delete;
  Object &operator=(const Object &) = delete;
};

/// An object a thread can wait on.
class Waitable : public Object {
public:
  [[nodiscard]] virtual bool signaled() const = 0;
};

/// The readable and writable ends share one object: a guest never tells them apart.
class Event final : public Waitable {
public:
  [[nodiscard]] bool signaled() const override {
    return signaled_;
  }

private:
  friend class Scheduler;
  bool signaled_ = false;
};

/// Memory a service fills for the guest. Until the guest maps it, writes go to a buffer here.
class SharedMemory final : public Object {
public:
  explicit SharedMemory(std::size_t size) : pending_(size), data_(pending_.data()), size_(size) {}

  [[nodiscard]] std::uint8_t *data() const {
    return data_;
  }
  [[nodiscard]] std::size_t size() const {
    return size_;
  }
  void moved_to(std::uint8_t *guest) {
    data_ = guest;
  }

private:
  std::vector<std::uint8_t> pending_;
  std::atomic<std::uint8_t *> data_;
  std::size_t size_;
};

class TransferMemory final : public Object {
public:
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): address and size, as everywhere
  TransferMemory(std::uint64_t address, std::uint64_t size) : address(address), size(size) {}
  const std::uint64_t address;
  const std::uint64_t size;
};

class SessionObject final : public Waitable {
public:
  explicit SessionObject(std::shared_ptr<ipc::Session> value) : session(std::move(value)) {}
  [[nodiscard]] bool signaled() const override {
    return false;
  }
  const std::shared_ptr<ipc::Session> session;
};

class ResourceLimit final : public Object {};
class ProcessObject final : public Object {};

enum class ThreadState : std::uint8_t { Created, Ready, Running, Waiting, Finished };
enum class WaitReason : std::uint8_t { None, Sleep, Objects, Mutex, Condition, Address, Host };

inline constexpr int kLowestPriority = 63;

class Thread final : public Waitable {
public:
  [[nodiscard]] bool signaled() const override {
    return state == ThreadState::Finished;
  }

  std::uint64_t id = 0;
  Handle handle = 0;
  std::uint64_t tls = 0;
  std::uint64_t entry = 0;
  cpu::Context context;

  ThreadState state = ThreadState::Created;
  int base_priority = 44;
  int priority = 44;
  int ideal_core = 0;
  int core = 0;
  std::uint64_t affinity = 7;
  /// Still loaded on a core; another core may not pick it up yet.
  bool on_core = false;
  bool paused = false;
  std::uint64_t ready_order = 0;
  /// The thread that made this one ready; 0 for the host.
  std::uint64_t woken_by = 0;
  std::uint64_t run_ticks = 0;

  WaitReason wait = WaitReason::None;
  std::uint64_t wait_serial = 0;
  bool cancel_pending = false;
  std::vector<std::shared_ptr<Waitable>> wait_objects;
  std::uint64_t wait_address = 0;
  std::uint64_t mutex_address = 0;
  std::uint32_t mutex_tag = 0;
  Thread *mutex_owner = nullptr;
  std::vector<Thread *> mutex_waiters;

  /// Registers to overwrite when the thread next runs: the results of the call it waited in.
  std::optional<std::uint64_t> wake_x0;
  std::optional<std::uint64_t> wake_x1;
};

/// Handles of the one guest process.
class HandleTable {
public:
  Handle add(std::shared_ptr<Object> object);
  bool close(Handle handle);
  [[nodiscard]] std::shared_ptr<Object> find(Handle handle) const;
  template <typename Type> [[nodiscard]] std::shared_ptr<Type> get(Handle handle) const {
    return std::dynamic_pointer_cast<Type>(find(handle));
  }
  [[nodiscard]] std::size_t count() const;

private:
  struct Slot {
    std::shared_ptr<Object> object;
    std::uint16_t generation = 1;
  };
  std::vector<Slot> slots_;
  std::vector<std::uint32_t> free_;
};

} // namespace switchport::kernel
