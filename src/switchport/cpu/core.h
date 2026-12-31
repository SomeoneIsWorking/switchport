#pragma once

#include "switchport/history/files.h"
#include "switchport/memory/address_space.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string_view>

namespace switchport::cpu {

using Vector = std::array<std::uint64_t, 2>;

inline constexpr std::uint64_t kTicksPerSecond = 19'200'000;

/// The console's system counter, 19.2 MHz since start-up.
[[nodiscard]] std::uint64_t system_tick();

/// Everything a guest thread leaves behind when it stops running on a core.
struct Context {
  std::array<std::uint64_t, 31> x{};
  std::uint64_t sp = 0;
  std::uint64_t pc = 0;
  std::array<Vector, 32> v{};
  std::uint32_t pstate = 0;
  std::uint32_t fpcr = 0;
  std::uint32_t fpsr = 0;
  std::uint64_t tpidr = 0;
  std::uint64_t tpidrro = 0;
};

class Core;

/// What happens outside translated code. Called on the core's own thread, from inside `Core::run`.
class CoreEvents {
public:
  virtual ~CoreEvents() = default;
  virtual void supervisor_call(Core &core, std::uint32_t number) = 0;
  virtual void fault(Core &core, std::uint64_t pc, std::uint64_t address, const char *what) = 0;
  /// A core translated a block that it is about to run.
  virtual void translated(std::chrono::nanoseconds spent) = 0;
};

/// Blocks that cores translated because they were about to run them, and the time in ticks.
struct Translating {
  std::uint64_t blocks = 0;
  std::uint64_t ticks = 0;
};

/// Which core last read which address exclusively; shared by all cores.
class Exclusives {
public:
  explicit Exclusives(std::size_t cores);
  ~Exclusives();

private:
  friend class TranslatedCode;
  struct Monitor;
  std::unique_ptr<Monitor> monitor_;
};

/// The program's ARM64 code as code of this machine, shared by all cores: what one core translated, the others run.
class TranslatedCode {
public:
  TranslatedCode(Exclusives &exclusives, const memory::Range &code);
  ~TranslatedCode();

  /// Translates the block at a location, as the channel `first` logs it, without running it. False when it was there
  /// already. Callable from any thread.
  bool translate(std::uint64_t location);
  /// Translates in the background what earlier runs reached, and writes down what this one does. `key` names the
  /// code of `program`; other code is left out. Call when the code is in place and before the cores run.
  void remember(const history::Files &files, std::string_view key, const memory::Range &program);
  /// Callable from any thread.
  void invalidate(std::uint64_t base, std::uint64_t size);
  /// Bytes of this machine's code so far.
  [[nodiscard]] std::size_t size() const;

private:
  friend class Core;
  struct Translations;
  std::unique_ptr<Translations> translations_;
};

/// One emulated processor core: runs ARM64 code at its own addresses.
class Core {
public:
  /// `code` outlives the core.
  Core(std::size_t index, TranslatedCode &code, CoreEvents &events);
  ~Core();
  Core(const Core &) = delete;
  Core &operator=(const Core &) = delete;

  [[nodiscard]] std::size_t index() const {
    return index_;
  }

  void load(const Context &context);
  void save(Context &context) const;
  /// Runs until `stop` is called.
  void run();
  /// Makes `run` return soon. Callable from any thread.
  void stop();

  [[nodiscard]] std::uint64_t x(std::size_t index) const;
  void set_x(std::size_t index, std::uint64_t value);
  [[nodiscard]] Vector v(std::size_t index) const;
  void set_v(std::size_t index, const Vector &value);
  [[nodiscard]] std::uint64_t sp() const;
  [[nodiscard]] std::uint64_t pc() const;
  /// Where a supervisor call goes on when it is done.
  void set_pc(std::uint64_t address);
  [[nodiscard]] std::uint64_t thread_pointer() const;
  [[nodiscard]] std::uint32_t fpcr() const;
  [[nodiscard]] std::uint32_t fpsr() const;

private:
  friend class TranslatedCode;
  class Callbacks;
  struct Translator;

  std::size_t index_;
  std::unique_ptr<Callbacks> callbacks_;
  std::unique_ptr<Translator> translator_;
};

} // namespace switchport::cpu
