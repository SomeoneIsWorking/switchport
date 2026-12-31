#include "switchport/kernel/process.h"

#include "switchport/kernel/supervisor.h"

#include <lucent/log.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <format>
#include <stdexcept>

namespace switchport::kernel {

namespace {

inline constexpr std::uint64_t kStubBytes = memory::kPageSize * 16;
inline constexpr std::uint64_t kStubSize = 16;
inline constexpr std::uint64_t kThreadLocalSlot = 0x200;
/// Horizon's own calls end at 0xFF; numbers from here on are host functions.
inline constexpr std::uint32_t kFirstHostCall = 0x100;
/// Returns, or goes on to the guest function in x16 when a host function put one there.
inline constexpr std::array<std::uint32_t, 3> kStubEnd = {
    0xB5000050, // cbnz x16, +8
    0xD65F03C0, // ret
    0xD61F0200, // br x16
};
inline constexpr std::size_t kNextFunctionRegister = 16;
inline constexpr std::size_t kMaxCallDepth = 24;
inline constexpr Handle kCurrentThread = 0xFFFF8000;

constexpr std::uint32_t supervisor_instruction(std::uint32_t number) {
  return 0xD4000001U | number << 5U;
}

} // namespace

Process::Process(ProcessOptions options, ConnectPort connect_port)
    : options_(options), connect_port_(std::move(connect_port)), scheduler_(
                                                                     [this](std::size_t core, Thread &thread) {
                                                                       run_thread(core, thread);
                                                                     },
                                                                     [this](std::size_t core) {
                                                                       cores_[core]->stop();
                                                                     },
                                                                     timeline_,
                                                                     options.free_cores) {
  cpu::CoreEvents &events = *this;
  for (std::size_t index = 0; index < kCoreCount; ++index) {
    cores_[index] = std::make_unique<cpu::Core>(index, code_, events);
  }
  next_stub_ = memory_.code().end() - kStubBytes;
  memory_.commit(next_stub_, kStubBytes, memory::Kind::Shared, memory::kRead | memory::kWrite);
  last_page_ = next_stub_;
  exception_context_ = memory_.thread_local_storage().base;
  memory_.commit(exception_context_, memory::kPageSize, memory::Kind::ThreadLocal, memory::kRead | memory::kWrite);
  next_tls_ = exception_context_ + memory::kPageSize;
}

Process::~Process() {
  stop();
  scheduler_.shut_down();
}

RunningProgram::RunningProgram(Process &process, std::uint64_t entry) : process_(process) {
  process_.start(entry);
}

RunningProgram::~RunningProgram() {
  process_.stop();
  process_.scheduler().shut_down();
}

std::uint32_t Process::add_host_function(std::string name, HostFunction function, bool is_watch) {
  if (started_) {
    throw std::logic_error(std::format("{} is made after the program started", name));
  }
  host_functions_.push_back({std::move(name), std::move(function), is_watch});
  return static_cast<std::uint32_t>(host_functions_.size() - 1);
}

std::uint64_t Process::take_stub() {
  const std::uint64_t address = next_stub_;
  next_stub_ += kStubSize;
  if (next_stub_ > memory_.code().end()) {
    throw std::length_error("no room for more host functions");
  }
  return address;
}

void Process::write_code(std::uint64_t address, std::span<const std::uint32_t> code) {
  const std::uint64_t page = address & ~(memory::kPageSize - 1);
  const std::uint32_t permission = memory_.query(page).permission;
  memory_.protect(page, memory::kPageSize * 2, memory::kRead | memory::kWrite);
  std::memcpy(reinterpret_cast<void *>(address), code.data(), code.size_bytes()); // NOLINT(performance-no-int-to-ptr)
  memory_.protect(page, memory::kPageSize * 2, permission);
}

std::uint64_t Process::add_page() {
  last_page_ -= memory::kPageSize;
  memory_.commit(last_page_, memory::kPageSize, memory::Kind::Shared, memory::kRead | memory::kWrite);
  return last_page_;
}

void Process::write_stub(std::uint64_t address, std::uint32_t index) {
  const std::array<std::uint32_t, 4> code = {
      supervisor_instruction(kFirstHostCall + index), kStubEnd[0], kStubEnd[1], kStubEnd[2]};
  std::memcpy(reinterpret_cast<void *>(address), code.data(), sizeof(code)); // NOLINT(performance-no-int-to-ptr)
}

std::uint64_t Process::expose(std::string name, HostFunction function) {
  const std::uint64_t address = take_stub();
  write_stub(address, add_host_function(std::move(name), std::move(function)));
  return address;
}

void Process::replace(std::uint64_t address, std::string name, HostFunction function) {
  const std::uint32_t index = add_host_function(std::move(name), std::move(function));
  write_code(address,
             std::array{supervisor_instruction(kFirstHostCall + index), kStubEnd[0], kStubEnd[1], kStubEnd[2]});
}

std::string Process::describe_argument(std::uint64_t value) const {
  const std::string text = read_text(value);
  if (!text.empty()) {
    return std::format("\"{}\"", text);
  }
  std::uint64_t pointer = 0;
  if (memory_.try_read(value, &pointer, sizeof(pointer))) {
    const std::string further = read_text(pointer);
    if (!further.empty()) {
      return std::format("*\"{}\"", further);
    }
  }
  return std::format("{:#x}", value);
}

std::string Process::read_text(std::uint64_t address) const {
  constexpr std::size_t kShortest = 4;
  constexpr std::size_t kLongest = 96;
  std::string text;
  char letter = 0;
  while (text.size() < kLongest && memory_.try_read(address + text.size(), &letter, 1) && letter >= ' ' &&
         letter <= '~') {
    text += letter;
  }
  return text.size() < kShortest ? std::string() : text;
}

void Process::watch(std::uint64_t address) {
  std::uint32_t instruction = 0;
  if (!memory_.try_read(address, &instruction, sizeof(instruction))) {
    throw std::invalid_argument(std::format("nothing to watch at {:#x}", address));
  }
  const std::uint64_t moved = take_stub();
  const std::uint32_t reached = add_host_function(
      "watch",
      [this, address, moved](cpu::Core &core) {
        std::string text;
        for (std::size_t index = 0; index < 9; ++index) {
          text += std::format(" {}", describe_argument(core.x(index)));
        }
        text += "; s0 to s3, s8 to s11";
        for (const std::size_t index : {0, 1, 2, 3, 8, 9, 10, 11}) {
          text += std::format(" {:.4g}", std::bit_cast<float>(static_cast<std::uint32_t>(core.v(index)[0])));
        }
        lucent::info("watch", "#{} {} from {}:{}", current(core).id, locate(address), locate(core.x(30)), text);
        core.set_pc(moved);
      },
      true);
  const std::uint32_t done = add_host_function(
      "watch end",
      [address](cpu::Core &core) {
        core.set_pc(address + 4);
      },
      true);
  const std::array code = {instruction, supervisor_instruction(kFirstHostCall + done)};
  std::memcpy(reinterpret_cast<void *>(moved), code.data(), sizeof(code)); // NOLINT(performance-no-int-to-ptr)
  write_code(address, std::array{supervisor_instruction(kFirstHostCall + reached)});
}

void Process::continue_in(cpu::Core &core, std::uint64_t function, std::initializer_list<std::uint64_t> arguments) {
  std::size_t index = 0;
  for (const std::uint64_t argument : arguments) {
    core.set_x(index++, argument);
  }
  core.set_x(kNextFunctionRegister, function);
}

void Process::add_module(Module module) {
  modules_.push_back(std::move(module));
}

void Process::remember_code(const history::Files &files, std::string_view key) {
  // The modules lie one after the other.
  const std::uint64_t base = modules_.front().base;
  code_.remember(files, key, {.base = base, .size = modules_.back().base + modules_.back().size - base});
}

std::string Process::locate(std::uint64_t address) const {
  for (const Module &module : modules_) {
    if (address >= module.base && address < module.base + module.size) {
      return std::format("{}+{:#x}", module.name, address - module.base);
    }
  }
  return std::format("{:#x}", address);
}

void Process::start(std::uint64_t entry) {
  started_ = true;
  call_counts_.prepare(kFirstHostCall + host_functions_.size());
  const memory::Range &stacks = memory_.stack();
  const std::uint64_t stack_base = stacks.end() - options_.main_stack_size - memory::kPageSize;
  memory_.commit(stack_base, options_.main_stack_size, memory::Kind::Stack, memory::kRead | memory::kWrite);
  const auto thread =
      create_thread(entry, 0, stack_base + options_.main_stack_size, options_.main_priority, options_.main_core);
  thread->context.x[1] = add_handle(thread);
  thread->handle = static_cast<Handle>(thread->context.x[1]);
  scheduler_.start_cores();
  scheduler_.start(*thread);
}

bool Process::wait(std::chrono::milliseconds timeout) {
  std::unique_lock lock(end_mutex_);
  return ended_.wait_for(lock, timeout, [this] {
    return stopping_.load();
  });
}

void Process::stop() {
  {
    const std::lock_guard lock(end_mutex_);
    stopping_ = true;
  }
  ended_.notify_all();
}

std::shared_ptr<Thread>
Process::create_thread(std::uint64_t entry, std::uint64_t argument, std::uint64_t stack_top, int priority, int core) {
  auto thread = std::make_shared<Thread>();
  {
    const std::lock_guard lock(threads_mutex_);
    if (next_tls_ % memory::kPageSize == 0) {
      memory_.commit(next_tls_, memory::kPageSize, memory::Kind::ThreadLocal, memory::kRead | memory::kWrite);
    }
    thread->tls = next_tls_;
    next_tls_ += kThreadLocalSlot;
  }
  thread->entry = entry;
  thread->context.x[0] = argument;
  thread->context.pc = entry;
  thread->context.sp = stack_top;
  thread->context.tpidrro = thread->tls;
  thread->base_priority = thread->priority = priority;
  thread->ideal_core = thread->core = core;
  thread->affinity = std::uint64_t{1} << core;
  scheduler_.add(thread);
  return thread;
}

Thread &Process::current(const cpu::Core &core) const {
  return *current_[core.index()];
}

std::shared_ptr<Thread> Process::thread_of(const cpu::Core &core, Handle handle) const {
  if (handle == kCurrentThread) {
    return scheduler_.find_thread(current(core).id);
  }
  return object<Thread>(handle);
}

Handle Process::add_handle(std::shared_ptr<Object> object) {
  const std::lock_guard lock(handles_mutex_);
  return handles_.add(std::move(object));
}

bool Process::close_handle(Handle handle) {
  std::shared_ptr<Object> closed;
  const std::lock_guard lock(handles_mutex_);
  closed = handles_.find(handle);
  return handles_.close(handle);
}

void Process::invalidate_code(std::uint64_t base, std::uint64_t size) {
  code_.invalidate(base, size);
}

void Process::run_thread(std::size_t index, Thread &thread) {
  cpu::Core &core = *cores_[index];
  current_[index] = &thread;
  thread.context.x[0] = std::exchange(thread.wake_x0, std::nullopt).value_or(thread.context.x[0]);
  thread.context.x[1] = std::exchange(thread.wake_x1, std::nullopt).value_or(thread.context.x[1]);
  core.load(thread.context);
  core.run();
  core.save(thread.context);
}

void Process::supervisor_call(cpu::Core &core, std::uint32_t number) {
  if (number < kFirstHostCall + host_functions_.size()) {
    call_counts_.add(core.index(), number);
  }
  if (number >= kFirstHostCall && number - kFirstHostCall < host_functions_.size()) {
    const HostEntry &entry = host_functions_[number - kFirstHostCall];
    if (!entry.is_watch) {
      core.set_x(kNextFunctionRegister, 0);
    }
    entry.function(core);
    return;
  }
  kernel::supervisor_call(*this, core, number);
}

void Process::translated(std::chrono::nanoseconds spent) {
  ++translated_blocks_;
  translated_ticks_ += static_cast<std::uint64_t>(spent.count()) * cpu::kTicksPerSecond / std::nano::den;
}

void Process::fault(cpu::Core &core, std::uint64_t pc, std::uint64_t address, const char *what) {
  const memory::Block block = memory_.query(address);
  report_fault(core,
               std::format("{} {:#x} at {}; the block there is {:#x}+{:#x}, kind {}, permission {}, attribute {}",
                           what,
                           address,
                           locate(pc),
                           block.base,
                           block.size,
                           static_cast<std::uint32_t>(block.kind),
                           block.permission,
                           block.attribute));
}

std::string Process::call_chain(std::uint64_t pc, std::uint64_t link, std::uint64_t frame) const {
  std::string text = std::format("  {}\n  {}\n", locate(pc), locate(link));
  for (std::size_t depth = 0; depth < kMaxCallDepth && frame != 0 && frame % 8 == 0; ++depth) {
    std::array<std::uint64_t, 2> record{};
    if (!memory_.try_read(frame, record.data(), sizeof(record))) {
      break;
    }
    text += std::format("  {}\n", locate(record[1]));
    if (record[0] <= frame) {
      break;
    }
    frame = record[0];
  }
  return text;
}

void Process::report_fault(cpu::Core &core, std::string_view what) {
  if (stopping_) {
    core.stop();
    return;
  }
  std::string registers;
  for (std::size_t index = 0; index < 31; ++index) {
    registers += std::format("x{:<2} {:#018x}{}", index, core.x(index), index % 4 == 3 ? "\n" : "  ");
  }
  lucent::error("kernel",
                "thread #{} stopped: {}\n{}sp {:#x}\ncall chain:\n{}threads:\n{}",
                current(core).id,
                what,
                registers,
                core.sp(),
                call_chain(core.pc(), core.x(30), core.x(29)),
                describe());
  faulted_ = true;
  core.stop();
  stop();
}

std::string Process::describe_calls() const {
  std::string text;
  if (!started_) {
    return text;
  }
  for (std::size_t number = 0; number < kFirstHostCall + host_functions_.size(); ++number) {
    if (const std::uint64_t count = call_counts_.total(number); count != 0) {
      text += std::format("{} {}\n",
                          count,
                          number < kFirstHostCall ? std::format("svc {:#x}", number)
                                                  : host_functions_[number - kFirstHostCall].name);
    }
  }
  return text;
}

std::string Process::describe() const {
  std::string text;
  scheduler_.visit_threads([&](const Thread &thread) {
    static constexpr std::array kStates = {"created", "ready", "running", "waiting", "finished"};
    static constexpr std::array kReasons = {"", "sleep", "objects", "mutex", "condition", "address", "host"};
    const bool running = thread.state == ThreadState::Running;
    text += std::format("#{} {} prio {} core {} {} {} ran {} ms\n",
                        thread.id,
                        locate(thread.entry),
                        thread.priority,
                        thread.core,
                        kStates[static_cast<std::size_t>(thread.state)],
                        kReasons[static_cast<std::size_t>(thread.wait)],
                        thread.run_ticks * 1000 / cpu::kTicksPerSecond);
    // A running thread's registers move while they are read; good enough to see where it is busy.
    if (running) {
      const cpu::Core &core = *cores_[static_cast<std::size_t>(thread.core)];
      text += call_chain(core.pc(), core.x(30), core.x(29));
    } else {
      text += call_chain(thread.context.pc, thread.context.x[30], thread.context.x[29]);
    }
  });
  return text;
}

} // namespace switchport::kernel
