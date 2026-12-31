#pragma once

#include "switchport/cpu/core.h"
#include "switchport/kernel/call_counts.h"
#include "switchport/kernel/objects.h"
#include "switchport/kernel/scheduler.h"
#include "switchport/memory/address_space.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace switchport::kernel {

/// A program module in guest memory.
struct Module {
  std::string name;
  std::string build_id;
  std::uint64_t base = 0;
  std::uint64_t text_size = 0;
  std::uint64_t size = 0;
};

struct ProcessOptions {
  std::uint64_t program_id = 0;
  std::uint64_t memory_limit = 0;
  std::uint64_t system_resource_size = 0;
  int main_priority = 44;
  int main_core = 0;
  std::uint64_t main_stack_size = 0x100000;
  std::uint64_t core_mask = 7;
  /// Threads run on any idle core, not only on those the program names for them.
  bool free_cores = false;
};

/// A host function reached from guest code. Arguments are in the core's registers. All are made before the program
/// starts.
using HostFunction = std::function<void(cpu::Core &)>;

/// The guest program: its memory, threads, handles and the emulated cores that run it.
class Process final : private cpu::CoreEvents {
public:
  /// Connects a guest to a named port such as "sm:"; null when there is none.
  using ConnectPort = std::function<std::shared_ptr<ipc::Session>(std::string_view name)>;

  Process(ProcessOptions options, ConnectPort connect_port);
  ~Process() override;

  [[nodiscard]] const ProcessOptions &options() const {
    return options_;
  }
  [[nodiscard]] memory::AddressSpace &memory() {
    return memory_;
  }
  [[nodiscard]] Scheduler &scheduler() {
    return scheduler_;
  }
  [[nodiscard]] Timeline &timeline() {
    return timeline_;
  }

  /// Makes a host function callable from guest code; returns its guest address.
  std::uint64_t expose(std::string name, HostFunction function);
  /// Replaces the guest function at `address` with a host function.
  void replace(std::uint64_t address, std::string name, HostFunction function);

  /// Changes instructions or constants of the program, before it starts.
  void write_code(std::uint64_t address, std::span<const std::uint32_t> code);
  /// A zeroed page that the program's code can reach relative to itself, for data or for code from `write_code`.
  std::uint64_t add_page();

  /// Logs the arguments each time the program reaches `address`, for maintainers. The instruction there must not be
  /// relative to its own address.
  void watch(std::uint64_t address);

  /// For a host function: when it returns, the guest runs `function` before going back to the caller.
  static void continue_in(cpu::Core &core, std::uint64_t function, std::initializer_list<std::uint64_t> arguments);

  /// Where the program looks for what the system says about a fault; it also leaves notes there.
  [[nodiscard]] std::uint64_t exception_context() const {
    return exception_context_;
  }

  void add_module(Module module);
  [[nodiscard]] const std::vector<Module> &modules() const {
    return modules_;
  }
  /// "main+0x1234" for an address inside a module.
  [[nodiscard]] std::string locate(std::uint64_t address) const;

  /// See `cpu::TranslatedCode::remember`.
  void remember_code(const history::Files &files, std::string_view key);
  /// What the cores translated since the start, while the program waited.
  [[nodiscard]] cpu::Translating translating() const {
    return {.blocks = translated_blocks_, .ticks = translated_ticks_};
  }
  /// Waits until the program ends or `stop` is called.
  /// True once the program ended; false when the time ran out first.
  bool wait(std::chrono::milliseconds timeout);
  void stop();
  /// Whether the program ended by a fault of its own; the log has the details.
  [[nodiscard]] bool faulted() const {
    return faulted_;
  }
  [[nodiscard]] bool stopping() const {
    return stopping_;
  }

  std::shared_ptr<Thread>
  create_thread(std::uint64_t entry, std::uint64_t argument, std::uint64_t stack_top, int priority, int core);
  [[nodiscard]] Thread &current(const cpu::Core &core) const;
  [[nodiscard]] std::shared_ptr<Thread> thread_of(const cpu::Core &core, Handle handle) const;

  Handle add_handle(std::shared_ptr<Object> object);
  bool close_handle(Handle handle);
  template <typename Type> [[nodiscard]] std::shared_ptr<Type> object(Handle handle) const {
    const std::lock_guard lock(handles_mutex_);
    return handles_.get<Type>(handle);
  }
  [[nodiscard]] std::shared_ptr<ipc::Session> connect(std::string_view port) const {
    return connect_port_(port);
  }

  void invalidate_code(std::uint64_t base, std::uint64_t size);
  /// Writes registers, call chain and all threads to the log, then stops the program.
  void report_fault(cpu::Core &core, std::string_view what);
  [[nodiscard]] std::string call_chain(std::uint64_t pc, std::uint64_t link, std::uint64_t frame) const;
  /// How often the program called each function of the host and of the system so far, for maintainers.
  [[nodiscard]] std::string describe_calls() const;
  [[nodiscard]] std::string describe() const;

private:
  friend class RunningProgram;

  void start(std::uint64_t entry);
  void supervisor_call(cpu::Core &core, std::uint32_t number) override;
  void fault(cpu::Core &core, std::uint64_t pc, std::uint64_t address, const char *what) override;
  void translated(std::chrono::nanoseconds spent) override;
  std::uint32_t add_host_function(std::string name, HostFunction function, bool is_watch = false);
  [[nodiscard]] std::string describe_argument(std::uint64_t value) const;
  /// The printable text at an address; empty when there is none worth showing.
  [[nodiscard]] std::string read_text(std::uint64_t address) const;
  std::uint64_t take_stub();
  void write_stub(std::uint64_t address, std::uint32_t index);
  void run_thread(std::size_t core, Thread &thread);

  struct HostEntry {
    std::string name;
    HostFunction function;
    /// Reached in the middle of guest code, so every register must stay as it is.
    bool is_watch = false;
  };

  ProcessOptions options_;
  ConnectPort connect_port_;
  memory::AddressSpace memory_;
  cpu::Exclusives exclusives_{kCoreCount};
  cpu::TranslatedCode code_{exclusives_, memory_.code()};
  std::array<std::unique_ptr<cpu::Core>, kCoreCount> cores_;
  std::array<Thread *, kCoreCount> current_{};
  Timeline timeline_;
  Scheduler scheduler_;
  mutable std::mutex handles_mutex_;
  HandleTable handles_;
  std::vector<Module> modules_;
  std::vector<HostEntry> host_functions_;
  CallCounts call_counts_{kCoreCount};
  std::atomic<std::uint64_t> translated_blocks_ = 0;
  std::atomic<std::uint64_t> translated_ticks_ = 0;
  std::uint64_t next_stub_ = 0;
  std::uint64_t last_page_ = 0;
  std::uint64_t exception_context_ = 0;
  std::uint64_t next_tls_ = 0;
  std::mutex threads_mutex_;
  bool started_ = false;
  std::atomic<bool> stopping_{false};
  std::atomic<bool> faulted_ = false;
  std::mutex end_mutex_;
  std::condition_variable ended_;
};

/// The program of a process running. All its threads have ended when this is gone, so make it after everything that
/// host functions use.
class RunningProgram {
public:
  RunningProgram(Process &process, std::uint64_t entry);
  ~RunningProgram();
  RunningProgram(const RunningProgram &) = delete;
  RunningProgram &operator=(const RunningProgram &) = delete;

private:
  Process &process_;
};

} // namespace switchport::kernel
