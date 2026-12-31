#include "switchport/cpu/core.h"
#include "switchport/cpu/virtual_processor_apple.h"

#include <atomic>
#include <mutex>
#include <optional>
#include <thread>

#include <libkern/OSCacheControl.h>

namespace switchport::cpu {

namespace {

// What the processor says about a read of a system register: where to, and which.
constexpr std::uint32_t kIsRead = 1;
constexpr std::uint32_t kNoRegister = 31;
constexpr std::uint32_t kInstructionBytes = 4;

constexpr std::uint32_t
system_register(std::uint32_t op0, std::uint32_t op1, std::uint32_t crn, std::uint32_t crm, std::uint32_t op2) {
  return op0 << 20U | op2 << 17U | op1 << 14U | crn << 10U | crm << 1U;
}
constexpr std::uint32_t kRegisterMask = system_register(3, 7, 15, 15, 7);
constexpr std::uint32_t kClockRate = system_register(3, 3, 14, 0, 0);
constexpr std::uint32_t kClock = system_register(3, 3, 14, 0, 1);
constexpr std::uint32_t kVirtualClock = system_register(3, 3, 14, 0, 2);

hv_reg_t general(std::size_t index) {
  return static_cast<hv_reg_t>(HV_REG_X0 + index);
}

} // namespace

/// Apple's processors watch exclusive access themselves, between the program and the host too.
struct Exclusives::Monitor {};

Exclusives::Exclusives(std::size_t /*cores*/) : monitor_(std::make_unique<Monitor>()) {}
Exclusives::~Exclusives() = default;

/// The program's code runs as it is.
struct TranslatedCode::Translations {
  explicit Translations(const memory::AddressSpace &memory) : machine(memory.reserved()) {}
  VirtualMachine machine;
};

TranslatedCode::TranslatedCode(Exclusives & /*exclusives*/, const memory::AddressSpace &memory)
    : translations_(std::make_unique<Translations>(memory)) {}

TranslatedCode::~TranslatedCode() = default;

bool TranslatedCode::translate(std::uint64_t /*location*/) {
  return false;
}

void TranslatedCode::remember(const history::Files & /*files*/,
                              std::string_view /*key*/,
                              const memory::Range &program) {
  invalidate(program.base, program.size);
}

void TranslatedCode::invalidate(std::uint64_t base, std::uint64_t size) {
  sys_icache_invalidate(reinterpret_cast<void *>(base), size); // NOLINT(performance-no-int-to-ptr)
}

std::size_t TranslatedCode::size() const {
  return 0;
}

class Core::Callbacks {
public:
  explicit Callbacks(CoreEvents &events) : events_(events) {}

  void handle(Core &core, VirtualProcessor &processor, const Stop &stop) {
    switch (stop.why) {
    case Stop::Why::SupervisorCall:
      events_.supervisor_call(core, stop.detail);
      return;
    case Stop::Why::SystemRegister:
      if (answer(processor, stop.detail)) {
        return;
      }
      break;
    case Stop::Why::BadMemory:
      events_.fault(core, core.pc(), stop.address, "access to unmapped memory");
      return;
    case Stop::Why::BadJump:
      events_.fault(core, core.pc(), stop.address, "jump outside code");
      return;
    case Stop::Why::BadInstruction:
      break;
    case Stop::Why::Interrupted:
      return;
    }
    events_.fault(core, core.pc(), core.pc(), "undefined instruction");
  }

private:
  static bool answer(VirtualProcessor &processor, std::uint32_t access) {
    const std::uint32_t name = access & kRegisterMask;
    if ((access & kIsRead) == 0 || (name != kClock && name != kVirtualClock && name != kClockRate)) {
      return false;
    }
    if (const std::uint32_t into = access >> 5U & 0x1FU; into != kNoRegister) {
      processor.set(general(into), name == kClockRate ? kTicksPerSecond : system_tick());
    }
    processor.set_pc(processor.pc() + kInstructionBytes);
    return true;
  }

  CoreEvents &events_;
};

/// The processor belongs to the thread that runs the core, so it is made there and ends there.
struct Core::Translator {
  explicit Translator(const VirtualMachine &shared) : machine(shared) {}

  [[nodiscard]] bool here() const {
    return owner.load(std::memory_order_acquire) == std::this_thread::get_id();
  }

  const VirtualMachine &machine;
  std::optional<VirtualProcessor> processor;
  std::atomic<std::thread::id> owner{};
  std::atomic<bool> stops = false;
  /// Guards the processor against `stop` while it is made and ended.
  std::mutex mutex;
};

Core::Core(std::size_t index, TranslatedCode &code, CoreEvents &events)
    : index_(index), callbacks_(std::make_unique<Callbacks>(events)),
      translator_(std::make_unique<Translator>(code.translations_->machine)) {}

Core::~Core() = default;

void Core::load(const Context &context) {
  if (!translator_->processor) {
    const std::lock_guard lock(translator_->mutex);
    translator_->processor.emplace(translator_->machine);
    translator_->owner.store(std::this_thread::get_id(), std::memory_order_release);
  }
  VirtualProcessor &processor = *translator_->processor;
  for (std::size_t index = 0; index < context.x.size(); ++index) {
    processor.set(general(index), context.x.at(index));
  }
  for (std::size_t index = 0; index < context.v.size(); ++index) {
    processor.set_vector(index, context.v.at(index));
  }
  processor.set(HV_SYS_REG_SP_EL0, context.sp);
  processor.set_pc(context.pc);
  processor.set_pstate(context.pstate);
  processor.set(HV_REG_FPCR, context.fpcr);
  processor.set(HV_REG_FPSR, context.fpsr);
  processor.set(HV_SYS_REG_TPIDR_EL0, context.tpidr);
  processor.set(HV_SYS_REG_TPIDRRO_EL0, context.tpidrro);
}

void Core::save(Context &context) const {
  const VirtualProcessor &processor = *translator_->processor;
  for (std::size_t index = 0; index < context.x.size(); ++index) {
    context.x.at(index) = processor.get(general(index));
  }
  for (std::size_t index = 0; index < context.v.size(); ++index) {
    context.v.at(index) = processor.vector(index);
  }
  context.sp = sp();
  context.pc = processor.pc();
  context.pstate = processor.pstate();
  context.fpcr = fpcr();
  context.fpsr = fpsr();
  context.tpidr = processor.get(HV_SYS_REG_TPIDR_EL0);
}

void Core::run() {
  VirtualProcessor &processor = *translator_->processor;
  while (!translator_->stops.exchange(false, std::memory_order_acq_rel)) {
    callbacks_->handle(*this, processor, processor.run());
  }
}

void Core::stop() {
  translator_->stops.store(true, std::memory_order_release);
  // On its own thread the core sees that when it goes on.
  if (!translator_->here()) {
    const std::lock_guard lock(translator_->mutex);
    if (translator_->processor) {
      translator_->processor->interrupt();
    }
  }
}

void Core::leave() {
  const std::lock_guard lock(translator_->mutex);
  translator_->owner.store({}, std::memory_order_release);
  translator_->processor.reset();
}

// macOS lets only the core's own thread see its registers; others get nothing.
std::uint64_t Core::x(std::size_t index) const {
  return translator_->here() ? translator_->processor->get(general(index)) : 0;
}
void Core::set_x(std::size_t index, std::uint64_t value) {
  translator_->processor->set(general(index), value);
}
Vector Core::v(std::size_t index) const {
  return translator_->processor->vector(index);
}
void Core::set_v(std::size_t index, const Vector &value) {
  translator_->processor->set_vector(index, value);
}
std::uint64_t Core::sp() const {
  return translator_->here() ? translator_->processor->get(HV_SYS_REG_SP_EL0) : 0;
}
std::uint64_t Core::pc() const {
  return translator_->here() ? translator_->processor->pc() : 0;
}
void Core::set_pc(std::uint64_t address) {
  translator_->processor->set_pc(address);
}
std::uint64_t Core::thread_pointer() const {
  return translator_->processor->get(HV_SYS_REG_TPIDRRO_EL0);
}
std::uint32_t Core::fpcr() const {
  return static_cast<std::uint32_t>(translator_->processor->get(HV_REG_FPCR));
}
std::uint32_t Core::fpsr() const {
  return static_cast<std::uint32_t>(translator_->processor->get(HV_REG_FPSR));
}

} // namespace switchport::cpu
