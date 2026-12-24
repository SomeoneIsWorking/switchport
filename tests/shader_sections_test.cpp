#include "switchport/nvn/shader_sections.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <vector>

namespace switchport::nvn {

namespace {

constexpr std::uint32_t kGraphicsMark = 0x12345678;
constexpr std::uint32_t kComputeMark = 0x12345679;
/// A word that schedules three instructions, as compute code of SDK 4 starts.
constexpr std::uint32_t kSchedule = 0xE2200711;
constexpr std::uint32_t kCodeBytes = 0x300;
constexpr std::uint32_t kConstantsAt = 0x280;

void put(std::vector<std::uint8_t> &bytes, std::size_t at, std::uint32_t value) {
  std::memcpy(bytes.data() + at, &value, sizeof(value));
}

struct Shader {
  std::vector<std::uint8_t> control = std::vector<std::uint8_t>(0x800);
  std::vector<std::uint8_t> code = std::vector<std::uint8_t>(kCodeBytes);

  Shader(NVNshaderStage stage, std::uint32_t first_word) {
    put(control, 0, 0x98761234);
    put(control, 0x700, kConstantsAt);
    put(control, 0x704, kCodeBytes);
    put(control, 0x714, stage);
    put(control, 0x748, 8);
    put(control, 0x74C, 4);
    put(control, 0x750, 2);
    put(control, 0x754, 0x600);
    put(code, 0, first_word);
  }

  [[nodiscard]] std::optional<ShaderSections> read() const {
    return read_shader(control.data(), code.data());
  }
};

/// Counts what does not hold.
class Checks {
public:
  void expect(bool holds, std::string_view what) {
    if (!holds) {
      ++failed_;
      std::fprintf(stderr, "not so: %.*s\n", static_cast<int>(what.size()), what.data());
    }
  }
  [[nodiscard]] int failed() const {
    return failed_;
  }

private:
  int failed_ = 0;
};

struct ComputeLayout {
  std::string_view name;
  std::uint32_t first_word;
  std::size_t start;
};

void check_compute(Checks &checks, const ComputeLayout &layout) {
  const Shader shader(NVN_SHADER_STAGE_COMPUTE, layout.first_word);
  const auto sections = shader.read();
  checks.expect(sections.has_value(), layout.name);
  if (!sections) {
    return;
  }
  checks.expect(sections->stage == NVN_SHADER_STAGE_COMPUTE, "its stage is compute");
  checks.expect(sections->code.data() == shader.code.data() + layout.start &&
                    sections->code.size() == kCodeBytes - layout.start,
                "its instructions start behind the header, if it has one");
  checks.expect(sections->constants.data() == shader.code.data() + kConstantsAt &&
                    sections->constants.size() == kCodeBytes - kConstantsAt,
                "its constants are where the control section says");
  checks.expect(sections->workgroup == std::array<std::int32_t, 3>{8, 4, 2}, "its workgroup is 8x4x2");
  checks.expect(sections->shared_memory == 0x600, "it shares 0x600 bytes");
}

void check_vertex(Checks &checks) {
  Shader shader(NVN_SHADER_STAGE_VERTEX, kGraphicsMark);
  put(shader.code, 0x30, 1U << 10U);
  put(shader.code, 0x30 + 0x18, 0xF);
  const auto sections = shader.read();
  checks.expect(sections && sections->stage == NVN_SHADER_STAGE_VERTEX, "a graphics shader has its header's stage");
  checks.expect(sections && sections->code.data() == shader.code.data() + 0x30, "the hardware's header stays");
  checks.expect(sections && sections->reads[0] == 0xF, "it reads what its header says");
}

void check_refused(Checks &checks) {
  checks.expect(!Shader(NVN_SHADER_STAGE_FRAGMENT, kSchedule).read(), "graphics code without a mark is refused");
  Shader other(NVN_SHADER_STAGE_COMPUTE, kSchedule);
  put(other.control, 0, 0);
  checks.expect(!other.read(), "another control section is refused");
  Shader short_code(NVN_SHADER_STAGE_COMPUTE, kComputeMark);
  put(short_code.control, 0x704, 0x100);
  checks.expect(!short_code.read(), "a header without code is refused");
}

} // namespace

} // namespace switchport::nvn

int main() {
  switchport::nvn::Checks checks;
  check_compute(
      checks,
      {.name = "compute code with a header is read", .first_word = switchport::nvn::kComputeMark, .start = 0x100});
  check_compute(
      checks, {.name = "compute code without a header is read", .first_word = switchport::nvn::kSchedule, .start = 0});
  check_vertex(checks);
  check_refused(checks);
  return checks.failed() == 0 ? 0 : 1;
}
