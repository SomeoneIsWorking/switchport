#pragma once

#include "switchport/loader/game_packages.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace switchport::loader {

/// The files of a package's file system (RomFS) by name, for the port's own use while no program runs.
class PackageFiles {
public:
  struct File {
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
  };

  /// Throws `std::runtime_error` when the file system cannot be read.
  explicit PackageFiles(std::shared_ptr<const PackageStorage> storage);

  /// `path` as "folder/file"; nothing when there is no such file.
  [[nodiscard]] std::optional<File> find(std::string_view path) const;
  /// Fills `destination` from `offset` within the file. Throws `std::runtime_error` past its end or on damage.
  void read(const File &file, std::uint64_t offset, std::span<std::uint8_t> destination) const;

private:
  [[nodiscard]] std::vector<std::uint8_t> read_table(std::uint64_t offset, std::uint64_t size) const;
  void read_storage(std::uint64_t offset, std::span<std::uint8_t> destination) const;

  std::shared_ptr<const PackageStorage> storage_;
  std::vector<std::uint8_t> folders_;
  std::vector<std::uint8_t> files_;
  std::uint64_t data_ = 0;
};

} // namespace switchport::loader
