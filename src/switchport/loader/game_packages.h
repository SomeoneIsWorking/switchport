#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace switchport::loader {

/// Read-only bytes inside the player's packages. Reads are safe from several threads.
class PackageStorage {
public:
  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters): a handle and its size
  PackageStorage(std::intptr_t handle, std::int64_t size) : handle_(handle), size_(size) {}
  ~PackageStorage();
  PackageStorage(const PackageStorage &) = delete;
  PackageStorage &operator=(const PackageStorage &) = delete;

  [[nodiscard]] std::int64_t size() const {
    return size_;
  }
  /// Returns a Horizon result code.
  [[nodiscard]] std::uint32_t read(std::int64_t offset, std::span<std::uint8_t> destination) const;

private:
  std::intptr_t handle_;
  std::int64_t size_;
};

/// What a file is, and the titles it holds.
struct PackageSurvey {
  enum class Form : std::uint8_t { None, Card, Package };
  Form form = Form::None;
  /// Those of the tickets, which need no key; with a key file those of the contents too.
  std::vector<std::uint64_t> titles;
};

/// Looks at a file without opening the game; `key_file` may be empty. Throws `std::runtime_error` with the reason when
/// a package cannot be read.
[[nodiscard]] PackageSurvey survey_package(const std::filesystem::path &key_file, const std::filesystem::path &file);

/// The player's XCI and NSP files of one game: base, update and add-ons.
class GamePackages {
public:
  /// `key_file` is the console's prod.keys; a title.keys beside it is read too. Throws `std::runtime_error` with the
  /// reason when they cannot be opened.
  GamePackages(const std::filesystem::path &key_file, std::span<const std::filesystem::path> files);
  ~GamePackages();
  GamePackages(const GamePackages &) = delete;
  GamePackages &operator=(const GamePackages &) = delete;

  [[nodiscard]] std::uint64_t program_id() const;
  [[nodiscard]] std::vector<int> add_ons() const;
  /// The program's file system for 0, an add-on's otherwise.
  [[nodiscard]] std::shared_ptr<const PackageStorage> open_files(int add_on) const;
  /// A program file ("main", "main.npdm") or a control file ("control:/control.nacp").
  [[nodiscard]] std::optional<std::vector<std::uint8_t>> read_file(const std::string &name) const;

private:
  std::intptr_t handle_;
};

} // namespace switchport::loader
