#include "switchport/history/record_file.h"

#include "switchport/memory/content_hash.h"

#include <lucent/log.h>

#include <cstring>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace switchport::history {

namespace {

inline constexpr std::uint64_t kMagic = 0x3130'5453'4948'5053;

struct FileHeader {
  std::uint64_t magic = kMagic;
  std::uint64_t key = 0;
};
struct RecordHeader {
  std::uint64_t bytes = 0;
  std::uint64_t hash = 0;
};

template <typename Header> void write_header(std::ostream &file, const Header &header) {
  file.write(reinterpret_cast<const char *>(&header), sizeof(header));
}

Record read_file(const std::filesystem::path &path) {
  std::ifstream file(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

} // namespace

RecordFile::RecordFile(std::filesystem::path path, std::string_view key) : path_(std::move(path)) {
  const std::uint64_t key_hash = memory::content_hash(key.data(), key.size());
  const Record file = read_file(path_);
  const std::size_t sound = read(file, key_hash);
  std::error_code error;
  if (sound != 0) {
    if (sound != file.size()) {
      std::filesystem::resize_file(path_, sound, error);
    }
  } else {
    std::filesystem::create_directories(path_.parent_path(), error);
    std::ofstream fresh(path_, std::ios::binary | std::ios::trunc);
    write_header(fresh, FileHeader{.key = key_hash});
    if (!fresh) {
      error = std::make_error_code(std::errc::io_error);
    }
  }
  if (error) {
    lucent::warn("history", "{} cannot be written: {}", path_.string(), error.message());
    path_.clear();
  }
}

std::size_t RecordFile::read(std::span<const std::uint8_t> file, std::uint64_t key) {
  FileHeader header;
  if (file.size() < sizeof(header)) {
    return 0;
  }
  std::memcpy(&header, file.data(), sizeof(header));
  if (header.magic != kMagic || header.key != key) {
    return 0;
  }
  std::size_t sound = sizeof(header);
  RecordHeader record;
  while (file.size() - sound >= sizeof(record)) {
    std::memcpy(&record, &file[sound], sizeof(record));
    const auto rest = file.subspan(sound + sizeof(record));
    if (record.bytes > rest.size()) {
      break;
    }
    const auto content = rest.first(record.bytes);
    if (memory::content_hash(content.data(), content.size()) != record.hash) {
      break;
    }
    records_.emplace_back(content.begin(), content.end());
    sound += sizeof(record) + content.size();
  }
  return sound;
}

std::vector<Record> RecordFile::take_records() {
  return std::exchange(records_, {});
}

void RecordFile::append(std::span<const std::uint8_t> record) {
  const std::lock_guard lock(mutex_);
  if (path_.empty()) {
    return;
  }
  std::ofstream file(path_, std::ios::binary | std::ios::app);
  write_header(file, RecordHeader{.bytes = record.size(), .hash = memory::content_hash(record.data(), record.size())});
  file.write(reinterpret_cast<const char *>(record.data()), static_cast<std::streamsize>(record.size()));
  if (!file.flush()) {
    lucent::warn("history", "{} cannot be written any more", path_.string());
    path_.clear();
  }
}

} // namespace switchport::history
