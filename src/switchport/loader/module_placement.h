#pragma once

#include "switchport/loader/game_packages.h"
#include "switchport/memory/address_space.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace switchport::loader {

/// A program module as it lies in guest memory.
struct PlacedModule {
  std::string name;
  std::string build_id;
  std::uint64_t base = 0;
  std::uint64_t text_size = 0;
  std::uint64_t size = 0;
  /// Guest addresses of what the module exports.
  std::unordered_map<std::string, std::uint64_t> exports;
};

/// Puts the program's modules into memory as the console does; the first one's code is the program's entry.
/// Throws `std::runtime_error` when the packages have none.
[[nodiscard]] std::vector<PlacedModule> place_modules(const GamePackages &packages, memory::AddressSpace &memory);

/// The same for the same code at the same addresses.
[[nodiscard]] std::string code_identity(const std::vector<PlacedModule> &modules);

} // namespace switchport::loader
