#pragma once

#include <filesystem>

namespace switchport::history {

/// Where what earlier runs needed is kept; empty paths for nowhere.
struct Files {
  /// Of this player's own runs; read and added to.
  std::filesystem::path own;
  /// Comes with the port; only read.
  std::filesystem::path shipped;
};

} // namespace switchport::history
