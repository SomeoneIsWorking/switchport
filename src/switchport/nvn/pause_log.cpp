#include "switchport/nvn/pause_log.h"

#include "switchport/cpu/core.h"

#include <lucent/log.h>

namespace switchport::nvn {

namespace {

/// Three pictures at 60 a second.
constexpr std::uint64_t kLate = cpu::kTicksPerSecond / 20;
/// Loading screens have many, and a log is read by people.
constexpr std::uint32_t kMostLines = 500;

double milliseconds(std::uint64_t ticks) {
  return static_cast<double>(ticks) * 1000 / static_cast<double>(cpu::kTicksPerSecond);
}

FirstTimeWork::Kind since(const FirstTimeWork::Kind &before, const FirstTimeWork::Kind &now) {
  return {.count = now.count - before.count, .ticks = now.ticks - before.ticks};
}

} // namespace

void PauseLog::picture(const FirstTimeWork &total) {
  const std::uint64_t now = cpu::system_tick();
  const std::uint64_t took = last_ == 0 ? 0 : now - last_;
  if (took > kLate && lines_ < kMostLines) {
    ++lines_;
    const FirstTimeWork::Kind shaders = since(before_.shaders, total.shaders);
    const FirstTimeWork::Kind pipelines = since(before_.pipelines, total.pipelines);
    const FirstTimeWork::Kind textures = since(before_.textures, total.textures);
    const FirstTimeWork::Kind code = since(before_.code, total.code);
    lucent::info("pause",
                 "{:.0f} ms for a picture; made meanwhile: {} shaders {:.0f} ms, {} pipelines {:.0f} ms, {} textures "
                 "{:.0f} ms, {} blocks of code {:.0f} ms{}",
                 milliseconds(took),
                 shaders.count,
                 milliseconds(shaders.ticks),
                 pipelines.count,
                 milliseconds(pipelines.ticks),
                 textures.count,
                 milliseconds(textures.ticks),
                 code.count,
                 milliseconds(code.ticks),
                 lines_ == kMostLines ? "; no more of these" : "");
  }
  last_ = now;
  before_ = total;
}

} // namespace switchport::nvn
