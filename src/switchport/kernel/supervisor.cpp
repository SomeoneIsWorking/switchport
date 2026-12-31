#include "switchport/kernel/supervisor.h"

#include "switchport/ipc/session.h"

#include <lucent/log.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <format>
#include <random>
#include <string_view>
#include <tuple>

namespace switchport::kernel {

namespace {

using memory::Kind;
using memory::kPageSize;

inline constexpr std::uint64_t kHeapGranularity = 0x200000;
inline constexpr std::uint64_t kProcessId = 0x51;
inline constexpr std::size_t kMaxWaitObjects = 64;
inline constexpr std::uint32_t kUncategorizedMemory = 0;

template <typename Type> Type *guest(std::uint64_t address) {
  return reinterpret_cast<Type *>(address); // NOLINT(performance-no-int-to-ptr)
}

/// One supervisor call in progress: its arguments and where its results go.
class Call {
public:
  Call(Process &process, cpu::Core &core) : process(process), core(core), current(process.current(core)) {}

  [[nodiscard]] std::uint64_t arg(std::size_t index) const {
    return core.x(index);
  }
  [[nodiscard]] Handle handle(std::size_t index) const {
    return static_cast<Handle>(core.x(index));
  }
  void result(Result value) const {
    core.set_x(0, value.value);
  }
  void output(std::size_t index, std::uint64_t value) const {
    core.set_x(index, value);
  }
  void finish(const std::optional<WakeValues> &values) const {
    if (!values) {
      return;
    }
    core.set_x(0, values->x0);
    if (values->x1) {
      core.set_x(1, *values->x1);
    }
  }

  Process &process;
  cpu::Core &core;
  Thread &current;
};

void set_heap_size(const Call &call) {
  auto &memory = call.process.memory();
  const std::uint64_t size = call.arg(1);
  if (size % kHeapGranularity != 0 || size > memory.heap().size) {
    call.result(result::kInvalidSize);
    return;
  }
  const std::uint64_t base = memory.heap().base;
  lucent::debug("memory", "heap {:#x}", size);
  if (size != 0) {
    memory.commit(base, size, Kind::Heap, memory::kRead | memory::kWrite);
  }
  if (size != memory.heap().size) {
    memory.release(base + size, memory.heap().size - size);
  }
  call.result(kSuccess);
  call.output(1, base);
}

void set_memory_permission(const Call &call) {
  call.process.memory().protect(call.arg(0), call.arg(1), static_cast<std::uint32_t>(call.arg(2)));
  call.result(kSuccess);
}

void set_memory_attribute(const Call &call) {
  call.process.memory().set_attribute(
      call.arg(0), call.arg(1), static_cast<std::uint32_t>(call.arg(2)), static_cast<std::uint32_t>(call.arg(3)));
  call.result(kSuccess);
}

void map_memory(const Call &call) {
  auto &memory = call.process.memory();
  const std::uint64_t destination = call.arg(0);
  const std::uint64_t source = call.arg(1);
  const std::uint64_t size = call.arg(2);
  if (!memory.stack().contains(destination, size)) {
    call.result(result::kInvalidMemoryRegion);
    return;
  }
  if (!memory.is_free(destination, size)) {
    call.result(result::kInvalidCurrentMemory);
    return;
  }
  memory.move(destination, source, size, Kind::Stack);
  call.result(kSuccess);
}

void unmap_memory(const Call &call) {
  call.process.memory().move_back(call.arg(0), call.arg(1), call.arg(2));
  call.result(kSuccess);
}

void query_memory(const Call &call) {
  const memory::Block block = call.process.memory().query(call.arg(2));
  struct Info {
    std::uint64_t base;
    std::uint64_t size;
    std::uint32_t kind;
    std::uint32_t attribute;
    std::uint32_t permission;
    std::uint32_t ipc_count;
    std::uint32_t device_count;
    std::uint32_t padding;
  };
  *guest<Info>(call.arg(0)) = {.base = block.base,
                               .size = block.size,
                               .kind = static_cast<std::uint32_t>(block.kind),
                               .attribute = block.attribute,
                               .permission = block.permission,
                               .ipc_count = 0,
                               .device_count = 0,
                               .padding = 0};
  call.result(kSuccess);
  call.output(1, kUncategorizedMemory);
}

void map_physical_memory(const Call &call) {
  auto &memory = call.process.memory();
  const std::uint64_t address = call.arg(0);
  const std::uint64_t size = call.arg(1);
  if (!memory.alias().contains(address, size)) {
    call.result(result::kInvalidMemoryRegion);
    return;
  }
  if (memory.committed_bytes() + size > call.process.options().memory_limit) {
    lucent::warn("memory",
                 "map {:#x}+{:#x} refused: {:#x} of {:#x} bytes are taken",
                 address,
                 size,
                 memory.committed_bytes(),
                 call.process.options().memory_limit);
    call.result(result::kOutOfMemory);
    return;
  }
  lucent::debug("memory", "map {:#x}+{:#x}", address, size);
  memory.commit(address, size, Kind::Heap, memory::kRead | memory::kWrite);
  call.result(kSuccess);
}

void unmap_physical_memory(const Call &call) {
  lucent::debug("memory", "unmap {:#x}+{:#x}", call.arg(0), call.arg(1));
  call.process.memory().release(call.arg(0), call.arg(1));
  call.result(kSuccess);
}

void create_thread(const Call &call) {
  int core = static_cast<int>(static_cast<std::int32_t>(call.arg(5)));
  if (core == -2) {
    core = call.process.options().main_core;
  }
  if (core < 0 || core >= static_cast<int>(kCoreCount)) {
    call.result(result::kInvalidCore);
    return;
  }
  const auto thread =
      call.process.create_thread(call.arg(1), call.arg(2), call.arg(3), static_cast<int>(call.arg(4)), core);
  // The console's kernel gives a new thread its creator's floating-point mode.
  thread->context.fpcr = call.core.fpcr();
  thread->context.fpsr = call.core.fpsr();
  thread->handle = call.process.add_handle(thread);
  call.result(kSuccess);
  call.output(1, thread->handle);
}

void start_thread(const Call &call) {
  const auto thread = call.process.object<Thread>(call.handle(0));
  if (!thread) {
    call.result(result::kInvalidHandle);
    return;
  }
  call.process.scheduler().start(*thread);
  call.result(kSuccess);
}

void exit_thread(const Call &call) {
  call.process.scheduler().exit(call.current);
}

void sleep_thread(const Call &call) {
  const auto nanoseconds = static_cast<std::int64_t>(call.arg(0));
  if (nanoseconds > 0) {
    call.process.scheduler().sleep(call.current, nanoseconds);
  } else {
    call.process.scheduler().yield(call.current, nanoseconds != 0);
  }
}

void get_thread_priority(const Call &call) {
  const auto thread = call.process.thread_of(call.core, call.handle(1));
  if (!thread) {
    call.result(result::kInvalidHandle);
    return;
  }
  call.result(kSuccess);
  call.output(1, static_cast<std::uint64_t>(thread->base_priority));
}

void set_thread_priority(const Call &call) {
  const auto thread = call.process.thread_of(call.core, call.handle(0));
  const auto priority = static_cast<int>(call.arg(1));
  if (!thread) {
    call.result(result::kInvalidHandle);
  } else if (priority < 0 || priority > kLowestPriority) {
    call.result(result::kInvalidPriority);
  } else {
    call.process.scheduler().set_priority(*thread, priority);
    call.result(kSuccess);
  }
}

void get_thread_core_mask(const Call &call) {
  const auto thread = call.process.thread_of(call.core, call.handle(2));
  if (!thread) {
    call.result(result::kInvalidHandle);
    return;
  }
  call.result(kSuccess);
  call.output(1, static_cast<std::uint32_t>(thread->ideal_core));
  call.output(2, thread->affinity);
}

void set_thread_core_mask(const Call &call) {
  const auto thread = call.process.thread_of(call.core, call.handle(0));
  if (!thread) {
    call.result(result::kInvalidHandle);
    return;
  }
  int ideal = static_cast<std::int32_t>(call.arg(1));
  std::uint64_t affinity = call.arg(2);
  if (ideal == -2) {
    ideal = call.process.options().main_core;
    affinity = std::uint64_t{1} << ideal;
  }
  if (affinity == 0 || (affinity & ~std::uint64_t{0xF}) != 0) {
    call.result(result::kInvalidCore);
    return;
  }
  call.process.scheduler().set_affinity(*thread, ideal, affinity);
  call.result(kSuccess);
}

void get_current_processor(const Call &call) {
  // A thread away from its own cores is told the first of them: it may keep data for each core.
  const Thread &thread = call.process.current(call.core);
  const std::size_t core = call.core.index();
  call.output(0, has_core(thread.affinity, core) ? core : std::countr_zero(thread.affinity));
}

void signal_event(const Call &call) {
  const auto event = call.process.object<Event>(call.handle(0));
  if (event) {
    call.process.scheduler().signal(*event);
  }
  call.result(event ? kSuccess : result::kInvalidHandle);
}

void clear_event(const Call &call) {
  const auto event = call.process.object<Event>(call.handle(0));
  if (event) {
    call.process.scheduler().clear(*event);
  }
  call.result(event ? kSuccess : result::kInvalidHandle);
}

void reset_signal(const Call &call) {
  const auto event = call.process.object<Event>(call.handle(0));
  if (!event) {
    call.result(result::kInvalidHandle);
    return;
  }
  call.result(call.process.scheduler().reset(*event) ? kSuccess : result::kInvalidState);
}

void create_event(const Call &call) {
  const auto event = std::make_shared<Event>();
  call.result(kSuccess);
  call.output(1, call.process.add_handle(event));
  call.output(2, call.process.add_handle(event));
}

void map_shared_memory(const Call &call) {
  const auto shared = call.process.object<SharedMemory>(call.handle(0));
  if (!shared) {
    call.result(result::kInvalidHandle);
    return;
  }
  const std::uint64_t address = call.arg(1);
  const std::uint64_t size = call.arg(2);
  auto &memory = call.process.memory();
  if (!memory.whole().contains(address, size) || !memory.is_free(address, size)) {
    call.result(result::kInvalidCurrentMemory);
    return;
  }
  // The guest usually maps it read-only; the service still has to write.
  memory.commit(address, size, Kind::Shared, memory::kRead | memory::kWrite);
  std::memcpy(guest<std::uint8_t>(address), shared->data(), std::min<std::uint64_t>(size, shared->size()));
  shared->moved_to(guest<std::uint8_t>(address));
  call.result(kSuccess);
}

void create_transfer_memory(const Call &call) {
  call.result(kSuccess);
  call.output(1, call.process.add_handle(std::make_shared<TransferMemory>(call.arg(1), call.arg(2))));
}

void close_handle(const Call &call) {
  call.result(call.process.close_handle(call.handle(0)) ? kSuccess : result::kInvalidHandle);
}

void wait_synchronization(const Call &call) {
  const std::uint64_t count = call.arg(2);
  if (count > kMaxWaitObjects) {
    call.result(result::kOutOfRange);
    return;
  }
  const auto *handles = guest<const Handle>(call.arg(1));
  std::vector<std::shared_ptr<Waitable>> objects;
  objects.reserve(count);
  for (std::uint64_t index = 0; index < count; ++index) {
    auto object = call.process.object<Waitable>(handles[index]);
    if (!object) {
      call.result(result::kInvalidHandle);
      return;
    }
    objects.push_back(std::move(object));
  }
  call.finish(
      call.process.scheduler().wait_objects(call.current, std::move(objects), static_cast<std::int64_t>(call.arg(3))));
}

void cancel_synchronization(const Call &call) {
  const auto thread = call.process.object<Thread>(call.handle(0));
  if (thread) {
    call.process.scheduler().cancel_wait(*thread);
  }
  call.result(thread ? kSuccess : result::kInvalidHandle);
}

void arbitrate_lock(const Call &call) {
  const Handle owner = call.handle(0);
  call.finish(call.process.scheduler().lock_mutex(
      call.current, call.process.object<Thread>(owner), owner, call.arg(1), static_cast<std::uint32_t>(call.arg(2))));
}

void arbitrate_unlock(const Call &call) {
  call.process.scheduler().unlock_mutex(call.current, call.arg(0));
  call.result(kSuccess);
}

void wait_process_wide_key(const Call &call) {
  call.process.scheduler().wait_condition(call.current,
                                          call.arg(0),
                                          call.arg(1),
                                          static_cast<std::uint32_t>(call.arg(2)),
                                          static_cast<std::int64_t>(call.arg(3)));
}

void signal_process_wide_key(const Call &call) {
  call.process.scheduler().signal_condition(call.arg(0), static_cast<std::int32_t>(call.arg(1)));
}

void wait_for_address(const Call &call) {
  call.finish(call.process.scheduler().wait_address(call.current,
                                                    call.arg(0),
                                                    static_cast<std::uint32_t>(call.arg(1)),
                                                    static_cast<std::int32_t>(call.arg(2)),
                                                    static_cast<std::int64_t>(call.arg(3))));
}

void signal_to_address(const Call &call) {
  call.result(call.process.scheduler().signal_address(call.arg(0),
                                                      static_cast<std::uint32_t>(call.arg(1)),
                                                      static_cast<std::int32_t>(call.arg(2)),
                                                      static_cast<std::int32_t>(call.arg(3))));
}

void get_system_tick(const Call &call) {
  call.output(0, cpu::system_tick());
}

void connect_to_named_port(const Call &call) {
  const std::string_view name = guest<const char>(call.arg(1));
  auto session = call.process.connect(name);
  if (!session) {
    lucent::error("kernel", "no port named {}", name);
    call.result(result::kNotFound);
    return;
  }
  call.result(kSuccess);
  call.output(1, call.process.add_handle(std::make_shared<SessionObject>(std::move(session))));
}

void send_request(const Call &call, std::uint64_t message, std::uint64_t size, Handle handle) {
  const auto object = call.process.object<SessionObject>(handle);
  if (!object) {
    call.result(result::kInvalidHandle);
    return;
  }
  call.result(kSuccess);
  object->session->handle_request(call.process, call.current, guest<std::uint8_t>(message), size);
}

void send_sync_request(const Call &call) {
  send_request(call, call.current.tls, ipc::kThreadMessageBytes, call.handle(0));
}

void send_sync_request_with_buffer(const Call &call) {
  send_request(call, call.arg(0), call.arg(1), call.handle(2));
}

void get_process_id(const Call &call) {
  call.result(kSuccess);
  call.output(1, kProcessId);
}

void get_thread_id(const Call &call) {
  const auto thread = call.process.thread_of(call.core, call.handle(1));
  call.result(thread ? kSuccess : result::kInvalidHandle);
  call.output(1, thread ? thread->id : 0);
}

void break_execution(const Call &call) {
  const auto reason = static_cast<std::uint32_t>(call.arg(0));
  constexpr std::uint32_t kNotificationOnly = 0x80000000;
  if ((reason & kNotificationOnly) != 0) {
    call.result(kSuccess);
    return;
  }
  std::uint32_t value = 0;
  if (call.arg(2) >= sizeof(value)) {
    std::ignore = call.process.memory().try_read(call.arg(1), &value, sizeof(value));
  }
  call.process.report_fault(call.core,
                            std::format("the program aborted, reason {}, result {:#x} ({:04}-{:04})",
                                        reason,
                                        value,
                                        2000 + (value & 0x1FF),
                                        value >> 9U & 0x1FFF));
}

void output_debug_string(const Call &call) {
  lucent::info("guest", "{}", std::string_view(guest<const char>(call.arg(0)), call.arg(1)));
  call.result(kSuccess);
}

void get_info(const Call &call) {
  enum Info : std::uint32_t {
    CoreMask = 0,
    PriorityMask = 1,
    AliasBase = 2,
    AliasSize = 3,
    HeapBase = 4,
    HeapSize = 5,
    TotalMemory = 6,
    UsedMemory = 7,
    DebuggerAttached = 8,
    ResourceLimitHandle = 9,
    IdleTicks = 10,
    RandomEntropy = 11,
    AslrBase = 12,
    AslrSize = 13,
    StackBase = 14,
    StackSize = 15,
    SystemResourceTotal = 16,
    SystemResourceUsed = 17,
    ProgramId = 18,
    UserExceptionContext = 20,
    TotalNonSystemMemory = 21,
    UsedNonSystemMemory = 22,
    IsApplication = 23,
    FreeThreads = 24,
    ThreadTicks = 25,
    AliasExtraSize = 28,
    ThreadTickCount = 0xF0000002,
  };
  auto &memory = call.process.memory();
  const ProcessOptions &options = call.process.options();
  const auto id = static_cast<std::uint32_t>(call.arg(1));
  std::uint64_t value = 0;
  switch (id) {
  case CoreMask:
    value = options.core_mask;
    break;
  case PriorityMask:
    value = 0x0FFFFFFFF0000000;
    break;
  case AliasBase:
    value = memory.alias().base;
    break;
  case AliasSize:
    value = memory.alias().size;
    break;
  case HeapBase:
    value = memory.heap().base;
    break;
  case HeapSize:
    value = memory.heap().size;
    break;
  case TotalMemory:
    value = options.memory_limit;
    break;
  case TotalNonSystemMemory:
    value = options.memory_limit - options.system_resource_size;
    break;
  case UsedMemory:
  case UsedNonSystemMemory:
    value = memory.committed_bytes();
    break;
  case ResourceLimitHandle:
    value = call.process.add_handle(std::make_shared<ResourceLimit>());
    break;
  case RandomEntropy: {
    std::random_device source;
    value = static_cast<std::uint64_t>(source()) << 32U | source();
    break;
  }
  case AslrBase:
    value = memory.whole().base;
    break;
  case AslrSize:
    value = memory.whole().size;
    break;
  case StackBase:
    value = memory.stack().base;
    break;
  case StackSize:
    value = memory.stack().size;
    break;
  case SystemResourceTotal:
    value = options.system_resource_size;
    break;
  case ProgramId:
    value = options.program_id;
    break;
  case IsApplication:
    value = 1;
    break;
  case FreeThreads:
    value = 700;
    break;
  case ThreadTicks:
  case ThreadTickCount:
    value = call.current.run_ticks;
    break;
  case DebuggerAttached:
  case IdleTicks:
  case SystemResourceUsed:
    value = 0;
    break;
  case UserExceptionContext:
    value = call.process.exception_context();
    break;
  case AliasExtraSize:
    break;
  default:
    lucent::warn("kernel", "GetInfo {} is not known", id);
    call.result(result::kInvalidEnumValue);
    return;
  }
  call.result(kSuccess);
  call.output(1, value);
}

void get_resource_limit(const Call &call) {
  enum Resource : std::uint32_t { PhysicalMemory = 0, Threads = 1, Events = 2, TransferMemories = 3, Sessions = 4 };
  static constexpr std::array<std::uint64_t, 5> kLimits = {0, 800, 900, 200, 900};
  const std::uint64_t which = call.arg(2);
  call.result(which < kLimits.size() ? kSuccess : result::kInvalidEnumValue);
  call.output(1, which == PhysicalMemory ? call.process.options().memory_limit : kLimits[which % kLimits.size()]);
}

void get_resource_current(const Call &call) {
  call.result(kSuccess);
  call.output(1, call.arg(2) == 0 ? call.process.memory().committed_bytes() : 0);
}

void set_thread_activity(const Call &call) {
  const auto thread = call.process.object<Thread>(call.handle(0));
  if (thread) {
    call.process.scheduler().set_paused(*thread, call.arg(1) != 0);
  }
  call.result(thread ? kSuccess : result::kInvalidHandle);
}

void get_thread_context(const Call &call) {
  const auto thread = call.process.object<Thread>(call.handle(1));
  if (!thread) {
    call.result(result::kInvalidHandle);
    return;
  }
  struct GuestContext {
    std::array<std::uint64_t, 29> x;
    std::uint64_t fp, lr, sp, pc;
    std::uint32_t pstate, padding;
    std::array<cpu::Vector, 32> v;
    std::uint32_t fpcr, fpsr;
    std::uint64_t tpidr;
  };
  auto &out = *guest<GuestContext>(call.arg(0));
  const cpu::Context &in = thread->context;
  std::ranges::copy_n(in.x.begin(), 29, out.x.begin());
  out.fp = in.x[29];
  out.lr = in.x[30];
  out.sp = in.sp;
  out.pc = in.pc;
  out.pstate = in.pstate;
  out.v = in.v;
  out.fpcr = in.fpcr;
  out.fpsr = in.fpsr;
  out.tpidr = in.tpidr;
  call.result(kSuccess);
}

void succeed(const Call &call) {
  call.result(kSuccess);
}

using Handler = void (*)(const Call &);

constexpr std::array<Handler, 0x80> make_table() {
  std::array<Handler, 0x80> table{};
  table[0x01] = set_heap_size;
  table[0x02] = set_memory_permission;
  table[0x03] = set_memory_attribute;
  table[0x04] = map_memory;
  table[0x05] = unmap_memory;
  table[0x06] = query_memory;
  table[0x07] = [](const Call &call) {
    lucent::info("kernel", "the program ended itself");
    call.process.stop();
    call.core.stop();
  };
  table[0x08] = create_thread;
  table[0x09] = start_thread;
  table[0x0A] = exit_thread;
  table[0x0B] = sleep_thread;
  table[0x0C] = get_thread_priority;
  table[0x0D] = set_thread_priority;
  table[0x0E] = get_thread_core_mask;
  table[0x0F] = set_thread_core_mask;
  table[0x10] = get_current_processor;
  table[0x11] = signal_event;
  table[0x12] = clear_event;
  table[0x13] = map_shared_memory;
  table[0x14] = succeed;
  table[0x15] = create_transfer_memory;
  table[0x16] = close_handle;
  table[0x17] = reset_signal;
  table[0x18] = wait_synchronization;
  table[0x19] = cancel_synchronization;
  table[0x1A] = arbitrate_lock;
  table[0x1B] = arbitrate_unlock;
  table[0x1C] = wait_process_wide_key;
  table[0x1D] = signal_process_wide_key;
  table[0x1E] = get_system_tick;
  table[0x1F] = connect_to_named_port;
  table[0x21] = send_sync_request;
  table[0x22] = send_sync_request_with_buffer;
  table[0x24] = get_process_id;
  table[0x25] = get_thread_id;
  table[0x26] = break_execution;
  table[0x27] = output_debug_string;
  table[0x29] = get_info;
  table[0x2C] = map_physical_memory;
  table[0x2D] = unmap_physical_memory;
  table[0x30] = get_resource_limit;
  table[0x31] = get_resource_current;
  table[0x32] = set_thread_activity;
  table[0x33] = get_thread_context;
  table[0x34] = wait_for_address;
  table[0x35] = signal_to_address;
  table[0x36] = [](const Call &) {};
  table[0x45] = create_event;
  return table;
}

constexpr auto kTable = make_table();

} // namespace

void supervisor_call(Process &process, cpu::Core &core, std::uint32_t number) {
  if (number >= kTable.size() || kTable[number] == nullptr) {
    process.report_fault(core, std::format("supervisor call {:#x} is not implemented", number));
    return;
  }
  kTable[number](Call(process, core));
}

} // namespace switchport::kernel
