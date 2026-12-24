#include "switchport/loader/module_placement.h"

#include "switchport/loader/program_image.h"

#include <array>
#include <cstring>
#include <format>
#include <stdexcept>
#include <string_view>

namespace switchport::loader {

namespace {

/// In load order.
constexpr std::array<std::string_view, 13> kModuleNames = {"rtld",
                                                           "main",
                                                           "subsdk0",
                                                           "subsdk1",
                                                           "subsdk2",
                                                           "subsdk3",
                                                           "subsdk4",
                                                           "subsdk5",
                                                           "subsdk6",
                                                           "subsdk7",
                                                           "subsdk8",
                                                           "subsdk9",
                                                           "sdk"};

constexpr std::uint64_t page_align(std::uint64_t value) {
  return (value + memory::kPageSize - 1) & ~(memory::kPageSize - 1);
}

} // namespace

std::vector<PlacedModule> place_modules(const GamePackages &packages, memory::AddressSpace &memory) {
  using memory::Kind;
  std::vector<PlacedModule> modules;
  std::uint64_t base = memory.code().base;
  for (const std::string_view name : kModuleNames) {
    const auto file = packages.read_file(std::string(name));
    if (!file) {
      continue;
    }
    const ProgramImage image = unpack_program(std::string(name), *file);
    const std::uint64_t size = page_align(image.memory_size());
    memory.commit(base, size, Kind::CodeStatic, memory::kRead | memory::kWrite);
    std::memcpy(
        reinterpret_cast<void *>(base), image.bytes.data(), image.bytes.size()); // NOLINT(performance-no-int-to-ptr)
    memory.set_kind(base, image.read_only.offset, Kind::CodeStatic, memory::kRead | memory::kExecute);
    memory.set_kind(
        base + image.read_only.offset, image.data.offset - image.read_only.offset, Kind::CodeStatic, memory::kRead);
    memory.set_kind(
        base + image.data.offset, size - image.data.offset, Kind::CodeMutable, memory::kRead | memory::kWrite);
    PlacedModule &placed = modules.emplace_back(PlacedModule{.name = image.name,
                                                             .build_id = image.build_id,
                                                             .base = base,
                                                             .text_size = image.text.size,
                                                             .size = size,
                                                             .exports = {}});
    for (const auto &[symbol, offset] : image.exports()) {
      placed.exports.emplace(symbol, base + offset);
    }
    base += size;
  }
  if (modules.empty()) {
    throw std::runtime_error("the packages have no program modules");
  }
  return modules;
}

std::string code_identity(const std::vector<PlacedModule> &modules) {
  std::string identity;
  for (const PlacedModule &module : modules) {
    identity += std::format("{} {} {:x}\n", module.name, module.build_id, module.base);
  }
  return identity;
}

} // namespace switchport::loader
