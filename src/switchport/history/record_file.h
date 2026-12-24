#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace switchport::history {

using Record = std::vector<std::uint8_t>;

/// All records of a file, and the hash of the key they were written for.
struct Records {
  std::uint64_t key = 0;
  std::vector<Record> records;
  /// Bytes of the file up to its first damage.
  std::size_t sound_bytes = 0;
};
[[nodiscard]] std::uint64_t hash_key(std::string_view key);
/// Nothing when there is no such file or it is another kind of file.
[[nodiscard]] std::optional<Records> read_records(const std::filesystem::path &path);
/// Throws `std::runtime_error` when it cannot be written.
void write_records(const std::filesystem::path &path, const Records &records);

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
  std::filesystem::path path_;
  std::vector<Record> records_;
  std::mutex mutex_;
};

} // namespace switchport::history
