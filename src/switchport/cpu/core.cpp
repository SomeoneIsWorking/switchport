#include "switchport/cpu/core.h"

#include <bit>
#include <chrono>
#include <cstring>
#include <optional>

#include <dynarmic/interface/A64/a64.h>
#include <dynarmic/interface/A64/config.h>
#include <dynarmic/interface/exclusive_monitor.h>

namespace switchport::cpu {

namespace {

inline constexpr std::size_t kCodeCacheBytes = std::size_t{256} << 20;
inline constexpr auto kStop = Dynarmic::HaltReason::UserDefined1;

template <typename Value> Value load_guest(std::uint64_t address) {
    Value value;
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(value)); // NOLINT(performance-no-int-to-ptr)
    return value;
}

} // namespace

std::uint64_t system_tick() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    const auto nanoseconds = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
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
    Callbacks(Core& core, CoreEvents& events, std::uint64_t code_begin, std::uint64_t code_end)
        : core_(core), events_(events), code_begin_(code_begin), code_end_(code_end) {}

    std::optional<std::uint32_t> MemoryReadCode(std::uint64_t address) override {
        if (address < code_begin_ || address >= code_end_) {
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
        events_.fault(core_, pc, pc, "instruction the translator does not know");
    }
    void CallSVC(std::uint32_t number) override {
        events_.supervisor_call(core_, number);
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
            events_.fault(core_, pc, pc, "breakpoint");
            return;
        case Exception::NoExecuteFault:
            events_.fault(core_, pc, pc, "jump outside code");
            return;
        default:
            events_.fault(core_, pc, pc, "undefined instruction");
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
        events_.fault(core_, core_.pc(), address, "read of unmapped memory");
        return Value{};
    }
    void bad_write(std::uint64_t address) {
        events_.fault(core_, core_.pc(), address, "write to unmapped memory");
    }

    Core& core_;
    CoreEvents& events_;
    std::uint64_t code_begin_;
    std::uint64_t code_end_;
};

struct Core::Translator {
    explicit Translator(const Dynarmic::A64::UserConfig& config) : jit(config) {}
    Dynarmic::A64::Jit jit;
};

Core::Core(std::size_t index, Exclusives& exclusives, CoreEvents& events, std::uint64_t code_begin, std::uint64_t code_end)
    : index_(index), callbacks_(std::make_unique<Callbacks>(*this, events, code_begin, code_end)) {
    Dynarmic::A64::UserConfig config{};
    config.callbacks = callbacks_.get();
    config.processor_id = index;
    config.global_monitor = &exclusives.monitor_->monitor;
    config.cntfrq_el0 = static_cast<std::uint32_t>(kTicksPerSecond);
    config.tpidr_el0 = &callbacks_->tpidr;
    config.tpidrro_el0 = &callbacks_->tpidrro;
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
    translator_ = std::make_unique<Translator>(config);
}

Core::~Core() = default;

void Core::load(const Context& context) {
    auto& jit = translator_->jit;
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

void Core::save(Context& context) const {
    const auto& jit = translator_->jit;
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

void Core::invalidate_code(std::uint64_t base, std::uint64_t size) {
    translator_->jit.InvalidateCacheRange(base, size);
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
void Core::set_v(std::size_t index, const Vector& value) {
    translator_->jit.SetVector(index, value);
}
std::uint64_t Core::sp() const {
    return translator_->jit.GetSP();
}
std::uint64_t Core::pc() const {
    return translator_->jit.GetPC();
}
std::uint64_t Core::thread_pointer() const {
    return callbacks_->tpidrro;
}

} // namespace switchport::cpu
