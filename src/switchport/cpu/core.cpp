#include "switchport/cpu/core.h"
#include "switchport/cpu/code_history.h"

#include <bit>
#include <chrono>
#include <cstring>
#include <optional>
#include <utility>

#include <dynarmic/interface/A64/a64.h>
#include <dynarmic/interface/A64/config.h>
#include <dynarmic/interface/exclusive_monitor.h>

#include <lucent/log.h>

namespace switchport::cpu {

namespace {

inline constexpr std::size_t kCodeCacheBytes = std::size_t{1} << 30U;
/// Code of earlier runs is translated up to here; the rest of the cache is for this run.
inline constexpr std::size_t kMostRememberedBytes = std::size_t{384} << 20U;
inline constexpr auto kStop = Dynarmic::HaltReason::UserDefined1;

template <typename Value> Value load_guest(std::uint64_t address) {
  Value value;
  std::memcpy(&value, reinterpret_cast<const void *>(address), sizeof(value)); // NOLINT(performance-no-int-to-ptr)
  return value;
}

} // namespace

std::uint64_t system_tick() {
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  const auto nanoseconds =
      static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
  // 19.2 MHz is 12 ticks every 625 ns.
  return nanoseconds / 625 * 12 + nanoseconds % 625 * 12 / 625;
}

struct Exclusives::Monitor {
  explicit Monitor(std::size_t cores) : monitor(cores) {}
  Dynarmic::ExclusiveMonitor monitor;
};

Exclusives::Exclusives(std::size_t cores) : monitor_(std::make_unique<Monitor>(cores)) {}
Exclusives::~Exclusives() = default;

/// Loads and stores run directly on memory; these are reached only for unmapped addresses.
class Core::Callbacks final : public Dynarmic::A64::UserCallbacks {
public:
  /// Without a core, events and `history` they only read code.
  Callbacks(Core *core, CoreEvents *events, const std::unique_ptr<CodeHistory> *history, const memory::Range &code)
      : core_(core), events_(events), history_(history), code_(code) {}

  std::optional<std::uint32_t> MemoryReadCode(std::uint64_t address) override {
    if (!code_.contains(address, sizeof(std::uint32_t))) {
      return std::nullopt;
    }
    return load_guest<std::uint32_t>(address);
  }

  std::uint8_t MemoryRead8(std::uint64_t address) override {
    return bad_read<std::uint8_t>(address);
  }
  std::uint16_t MemoryRead16(std::uint64_t address) override {
    return bad_read<std::uint16_t>(address);
  }
  std::uint32_t MemoryRead32(std::uint64_t address) override {
    return bad_read<std::uint32_t>(address);
  }
  std::uint64_t MemoryRead64(std::uint64_t address) override {
    return bad_read<std::uint64_t>(address);
  }
  Dynarmic::A64::Vector MemoryRead128(std::uint64_t address) override {
    return bad_read<Dynarmic::A64::Vector>(address);
  }
  void MemoryWrite8(std::uint64_t address, std::uint8_t) override {
    bad_write(address);
  }
  void MemoryWrite16(std::uint64_t address, std::uint16_t) override {
    bad_write(address);
  }
  void MemoryWrite32(std::uint64_t address, std::uint32_t) override {
    bad_write(address);
  }
  void MemoryWrite64(std::uint64_t address, std::uint64_t) override {
    bad_write(address);
  }
  void MemoryWrite128(std::uint64_t address, Dynarmic::A64::Vector) override {
    bad_write(address);
  }

  void InterpreterFallback(std::uint64_t pc, std::size_t) override {
    events_->fault(*core_, pc, pc, "instruction the translator does not know");
  }
  void BlockTranslated(std::uint64_t location, std::chrono::nanoseconds spent) override {
    if (*history_ != nullptr) {
      (*history_)->reached(location);
    }
    lucent::debug("first", "{} code {} {:x} {}", system_tick(), core_->index(), location, spent.count());
  }
  void CallSVC(std::uint32_t number) override {
    events_->supervisor_call(*core_, number);
  }
  void ExceptionRaised(std::uint64_t pc, Dynarmic::A64::Exception exception) override {
    using Dynarmic::A64::Exception;
    switch (exception) {
    case Exception::WaitForInterrupt:
    case Exception::WaitForEvent:
    case Exception::SendEvent:
    case Exception::SendEventLocal:
    case Exception::Yield:
      return;
    case Exception::Breakpoint:
      events_->fault(*core_, pc, pc, "breakpoint");
      return;
    case Exception::NoExecuteFault:
      events_->fault(*core_, pc, pc, "jump outside code");
      return;
    default:
      events_->fault(*core_, pc, pc, "undefined instruction");
    }
  }
  void AddTicks(std::uint64_t) override {}
  std::uint64_t GetTicksRemaining() override {
    return 0;
  }
  std::uint64_t GetCNTPCT() override {
    return system_tick();
  }

  std::uint64_t tpidr = 0;
  std::uint64_t tpidrro = 0;

private:
  template <typename Value> Value bad_read(std::uint64_t address) {
    events_->fault(*core_, core_->pc(), address, "read of unmapped memory");
    return Value{};
  }
  void bad_write(std::uint64_t address) {
    events_->fault(*core_, core_->pc(), address, "write to unmapped memory");
  }

  Core *core_;
  CoreEvents *events_;
  const std::unique_ptr<CodeHistory> *history_;
  memory::Range code_;
};

struct TranslatedCode::Translations {
  Translations(Exclusives &monitor, const memory::Range &code_range)
      : exclusives(monitor), code(code_range), callbacks(nullptr, nullptr, nullptr, code),
        shared(std::make_shared<Dynarmic::A64::Translations>(configure(0, callbacks))) {}

  Dynarmic::A64::UserConfig configure(std::size_t core, Core::Callbacks &core_callbacks) const;

  Exclusives &exclusives;
  memory::Range code;
  Core::Callbacks callbacks;
  std::shared_ptr<Dynarmic::A64::Translations> shared;
  /// The last member: its threads use the others.
  std::unique_ptr<CodeHistory> history;
};

Dynarmic::A64::UserConfig TranslatedCode::Translations::configure(std::size_t core,
                                                                  Core::Callbacks &core_callbacks) const {
  Dynarmic::A64::UserConfig config{};
  config.callbacks = &core_callbacks;
  config.processor_id = core;
  config.global_monitor = &exclusives.monitor_->monitor;
  config.cntfrq_el0 = static_cast<std::uint32_t>(kTicksPerSecond);
  config.tpidr_el0 = &core_callbacks.tpidr;
  config.tpidrro_el0 = &core_callbacks.tpidrro;
  // Guest addresses are host addresses, so the "arena" starts at zero and needs no range check.
  config.fastmem_pointer = 0;
  config.fastmem_address_space_bits = 64;
  config.fastmem_exclusive_access = true;
  config.recompile_on_fastmem_failure = false;
  config.recompile_on_exclusive_fastmem_failure = false;
  config.define_unpredictable_behaviour = true;
  config.wall_clock_cntpct = true;
  config.enable_cycle_counting = false;
  config.code_cache_size = kCodeCacheBytes;
  return config;
}

TranslatedCode::TranslatedCode(Exclusives &exclusives, const memory::Range &code)
    : translations_(std::make_unique<Translations>(exclusives, code)) {}

TranslatedCode::~TranslatedCode() = default;

bool TranslatedCode::translate(std::uint64_t location) {
  const bool is_new = translations_->shared->Translate(location);
  if (is_new && translations_->history != nullptr) {
    translations_->history->reached(location);
  }
  return is_new;
}

void TranslatedCode::remember(const std::filesystem::path &file, std::string_view key) {
  translations_->history = std::make_unique<CodeHistory>(file, key, [this](std::uint64_t location) {
    if (size() < kMostRememberedBytes) {
      translations_->shared->Translate(location);
    }
  });
}

void TranslatedCode::invalidate(std::uint64_t base, std::uint64_t size) {
  translations_->shared->InvalidateCacheRange(base, size);
}

std::size_t TranslatedCode::size() const {
  return translations_->shared->CodeSize();
}

struct Core::Translator {
  Translator(const Dynarmic::A64::UserConfig &config, std::shared_ptr<Dynarmic::A64::Translations> shared)
      : jit(config, std::move(shared)) {}
  Dynarmic::A64::Jit jit;
};

Core::Core(std::size_t index, TranslatedCode &code, CoreEvents &events)
    : index_(index),
      callbacks_(std::make_unique<Callbacks>(this, &events, &code.translations_->history, code.translations_->code)),
      translator_(std::make_unique<Translator>(code.translations_->configure(index, *callbacks_),
                                               code.translations_->shared)) {}

Core::~Core() = default;

void Core::load(const Context &context) {
  auto &jit = translator_->jit;
  jit.SetRegisters(context.x);
  jit.SetSP(context.sp);
  jit.SetPC(context.pc);
  jit.SetVectors(context.v);
  jit.SetPstate(context.pstate);
  jit.SetFpcr(context.fpcr);
  jit.SetFpsr(context.fpsr);
  callbacks_->tpidr = context.tpidr;
  callbacks_->tpidrro = context.tpidrro;
  jit.ClearExclusiveState();
}

void Core::save(Context &context) const {
  const auto &jit = translator_->jit;
  context.x = jit.GetRegisters();
  context.sp = jit.GetSP();
  context.pc = jit.GetPC();
  context.v = jit.GetVectors();
  context.pstate = jit.GetPstate();
  context.fpcr = jit.GetFpcr();
  context.fpsr = jit.GetFpsr();
  context.tpidr = callbacks_->tpidr;
}

void Core::run() {
  Dynarmic::HaltReason reason{};
  do {
    reason = translator_->jit.Run();
  } while (!Dynarmic::Has(reason, kStop));
}

void Core::stop() {
  translator_->jit.HaltExecution(kStop);
}

std::uint64_t Core::x(std::size_t index) const {
  return translator_->jit.GetRegister(index);
}
void Core::set_x(std::size_t index, std::uint64_t value) {
  translator_->jit.SetRegister(index, value);
}
Vector Core::v(std::size_t index) const {
  return translator_->jit.GetVector(index);
}
void Core::set_v(std::size_t index, const Vector &value) {
  translator_->jit.SetVector(index, value);
}
std::uint64_t Core::sp() const {
  return translator_->jit.GetSP();
}
std::uint64_t Core::pc() const {
  return translator_->jit.GetPC();
}
void Core::set_pc(std::uint64_t address) {
  translator_->jit.SetPC(address);
}
std::uint64_t Core::thread_pointer() const {
  return callbacks_->tpidrro;
}

} // namespace switchport::cpu
