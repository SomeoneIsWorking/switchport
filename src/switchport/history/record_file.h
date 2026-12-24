#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <span>
#include <string_view>
#include <vector>

namespace switchport::history {

using Record = std::vector<std::uint8_t>;

/// Records of earlier runs, kept to prepare the next one. Losing the file costs time and nothing else.
class RecordFile {
public:
  /// Remembers nothing.
  RecordFile() = default;
  /// Starts over when the file was written for another `key`. A damaged end is cut off.
  RecordFile(std::filesystem::path path, std::string_view key);

  /// What earlier runs left, in their order; empty the second time.
  [[nodiscard]] std::vector<Record> take_records();
  /// Callable from any thread.
  void append(std::span<const std::uint8_t> record);

private:
  /// Reads the records and returns how many bytes of the file are sound.
  std::size_t read(std::span<const std::uint8_t> file, std::uint64_t key);

  std::filesystem::path path_;
  std::vector<Record> records_;
  std::mutex mutex_;
};

} // namespace switchport::history
