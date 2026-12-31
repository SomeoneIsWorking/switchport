#pragma once

#include <chrono>
#include <cstdint>

namespace switchport::nvn {

/// Time that went into making something for the first time, while a picture waited for it.
struct FirstTimeWork {
  struct Kind {
    std::uint64_t count = 0;
    /// Console ticks.
    std::uint64_t ticks = 0;
  };
  Kind shaders;
  Kind pipelines;
  Kind textures;
  /// Blocks of the program's code, over all its cores.
  Kind code;
};

/// Writes a line for each picture that came late, with what was made meanwhile, so that a player's log tells what a
/// pause was.
class PauseLog {
public:
  /// A picture is shown; `total` is what was made since the start.
  void picture(const FirstTimeWork &total);

private:
  FirstTimeWork before_;
  std::uint64_t last_ = 0;
  std::uint32_t lines_ = 0;
};

} // namespace switchport::nvn
