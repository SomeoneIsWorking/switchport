// A second run has the pipelines of the first before it draws with them, and never one whose shader is missing.

#include "switchport/nvn/pipeline_history.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>

namespace switchport::nvn {

namespace {

/// Handles are other numbers in each run, identities are not.
VkShaderModule shader(std::uintptr_t number) {
  return reinterpret_cast<VkShaderModule>(number);
}

PipelineState drawn_into(VkFormat color) {
  PipelineState state;
  state.colors.front() = color;
  state.color_count = 1;
  return state;
}

PipelineKey key_of(std::uintptr_t vertex, std::uintptr_t fragment) {
  PipelineKey key{.state = drawn_into(VK_FORMAT_R8G8B8A8_UNORM)};
  key.shaders.at(NVN_SHADER_STAGE_VERTEX) = shader(vertex);
  key.shaders.at(NVN_SHADER_STAGE_FRAGMENT) = shader(fragment);
  return key;
}

PipelineRecord record_of(std::uint64_t vertex, std::uint64_t fragment) {
  PipelineRecord record{.state = drawn_into(VK_FORMAT_R8G8B8A8_UNORM)};
  record.shaders.at(NVN_SHADER_STAGE_VERTEX) = vertex;
  record.shaders.at(NVN_SHADER_STAGE_FRAGMENT) = fragment;
  return record;
}

bool check(const char *what, bool right) {
  std::printf("%s: %s\n", right ? "ok" : "WRONG", what);
  return right;
}

bool run(const std::filesystem::path &folder) {
  const history::Files files{.own = folder / "pipelines", .shipped = {}};
  std::filesystem::remove(files.own);
  std::atomic<int> made = 0;
  const auto create = [&made](const PipelineKey &) {
    return reinterpret_cast<VkPipeline>(static_cast<std::uintptr_t>(++made));
  };
  bool right = true;
  {
    PipelineHistory first(files, "", create);
    first.ready(1, shader(11));
    first.ready(2, shader(12));
    right &= check("a first run has nothing ready", !first.take(key_of(11, 12)));
    first.add(record_of(1, 2));
    first.add(record_of(1, 3));
  }
  PipelineHistory second(files, "", create);
  second.ready(2, shader(22));
  second.ready(1, shader(21));
  for (int i = 0; made == 0 && i < 500; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  right &= check("the next one has it ready under its own handles", second.take(key_of(21, 22)).has_value());
  right &= check("once", !second.take(key_of(21, 22)));
  right &= check("one with a missing shader is not made", second.end().empty() && made == 1);
  PipelineHistory other(files, "plain", create);
  other.ready(1, shader(21));
  other.ready(2, shader(22));
  right &= check("another way to draw starts over", other.end().empty() && made == 1);
  return right;
}

} // namespace

} // namespace switchport::nvn

int main(int count, char **arguments) {
  return switchport::nvn::run(count > 1 ? arguments[1] : ".") ? 0 : 1;
}
