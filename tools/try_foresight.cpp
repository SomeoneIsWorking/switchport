// How often the port would have prepared a player's shaders before anyone drew with them. See docs/translation.md.

#include "switchport/cpu/core.h"
#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/gpu_device.h"
#include "switchport/nvn/shader_foresight.h"
#include "switchport/nvn/shader_history.h"
#include "switchport/nvn/shaders.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <map>
#include <span>
#include <string_view>
#include <utility>

namespace switchport::tools {

namespace {

constexpr const char *kHelp = R"(usage: switchport_try_foresight FILE

Reads `shaders` from the history folder of a run and prints for each stage how many of its translations
`ShaderForesight` finds from the code alone, why it misses the others, and what one costs. The kinds of a vertex
shader's inputs are left out: a file does not tell which ones the shader reads.
)";

struct Tally {
  std::uint32_t all = 0;
  std::uint32_t found = 0;
  std::uint32_t untold = 0;
  std::uint32_t other_state = 0;
  std::uint32_t other_slots = 0;
  std::uint64_t ticks = 0;
  /// Of textures that were bound as another kind: the expected and the bound one.
  std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> kinds;
};

void count(const nvn::ShaderStore &store, const nvn::RecordedShader &shader, Tally &tally) {
  nvn::ShaderState state = nvn::ShaderForesight().state(shader.code, nullptr);
  state.attributes = shader.state.attributes;
  state.unwritten = shader.state.unwritten;
  nvn::SlotKinds slots;
  const std::uint64_t begin = cpu::system_tick();
  const auto variant = store.foresee(shader.code, state, slots);
  tally.ticks += cpu::system_tick() - begin;
  ++tally.all;
  if (variant == nullptr) {
    ++tally.untold;
    return;
  }
  const bool same_slots = std::ranges::all_of(variant->resources, [&](const nvn::ShaderResource &resource) {
    return resource.fits(shader.slots);
  });
  if (!(variant->state == shader.state)) {
    ++tally.other_state;
  } else if (!same_slots) {
    ++tally.other_slots;
    for (const nvn::ShaderResource &resource : variant->resources) {
      if (resource.bound_slot && !resource.fits(shader.slots)) {
        ++tally.kinds[{resource.bound_kind, shader.slots.texture_kind(*resource.bound_slot)}];
      }
    }
  } else {
    ++tally.found;
  }
  store.destroy(*variant);
}

int run(const char *file) {
  constexpr std::array kExtensions = {VK_KHR_SURFACE_EXTENSION_NAME};
  const nvn::GpuDevice device(kExtensions, nvn::ShaderUse::Pipelines);
  const nvn::DescriptorLayout layout(device);
  const nvn::ShaderStore store(device, layout);
  std::array<Tally, nvn::kStages> tallies{};
  for (const nvn::RecordedShader &shader : nvn::read_shaders(file)) {
    count(store, shader, tallies.at(shader.code.stage));
  }
  for (std::size_t stage = 0; stage < tallies.size(); ++stage) {
    const Tally &tally = tallies.at(stage);
    if (tally.all != 0) {
      std::printf("stage %zu: %u of %u found, %u with other state, %u with other textures, %u not told by the code; "
                  "%.2f ms each\n",
                  stage,
                  tally.found,
                  tally.all,
                  tally.other_state,
                  tally.other_slots,
                  tally.untold,
                  static_cast<double>(tally.ticks) * 1000 / cpu::kTicksPerSecond / tally.all);
      for (const auto &[kinds, times] : tally.kinds) {
        std::printf("  %u times kind %#x, bound as %#x\n", times, kinds.first, kinds.second);
      }
    }
  }
  return 0;
}

} // namespace

} // namespace switchport::tools

int main(int count, char **arguments) {
  const std::span<char *> given(arguments, static_cast<std::size_t>(count));
  if (given.size() != 2 || std::string_view(given[1]) == "--help") {
    std::fputs(switchport::tools::kHelp, stdout);
    return given.size() == 2 ? 0 : 2;
  }
  try {
    return switchport::tools::run(given[1]);
  } catch (const std::exception &error) {
    std::printf("%s\n", error.what());
    return 1;
  }
}
