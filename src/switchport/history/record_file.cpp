#include "switchport/history/record_file.h"

#include "switchport/memory/content_hash.h"

#include <lucent/log.h>

#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <stdexcept>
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

void write_record(std::ostream &file, std::span<const std::uint8_t> record) {
  write_header(file, RecordHeader{.bytes = record.size(), .hash = memory::content_hash(record.data(), record.size())});
  file.write(reinterpret_cast<const char *>(record.data()), static_cast<std::streamsize>(record.size()));
}

} // namespace

std::uint64_t hash_key(std::string_view key) {
  return memory::content_hash(key.data(), key.size());
}

std::optional<Records> read_records(const std::filesystem::path &path) {
  const Record content = read_file(path);
  const std::span<const std::uint8_t> file(content);
  FileHeader header;
  if (file.size() < sizeof(header)) {
    return std::nullopt;
  }
  std::memcpy(&header, file.data(), sizeof(header));
  if (header.magic != kMagic) {
    return std::nullopt;
  }
  Records result{.key = header.key, .records = {}, .sound_bytes = sizeof(header)};
  RecordHeader record;
  while (file.size() - result.sound_bytes >= sizeof(record)) {
    std::memcpy(&record, &file[result.sound_bytes], sizeof(record));
    const auto rest = file.subspan(result.sound_bytes + sizeof(record));
    if (record.bytes > rest.size()) {
      break;
    }
    const auto bytes = rest.first(record.bytes);
    if (memory::content_hash(bytes.data(), bytes.size()) != record.hash) {
      break;
    }
    result.records.emplace_back(bytes.begin(), bytes.end());
    result.sound_bytes += sizeof(record) + bytes.size();
  }
  return result;
}

void write_records(const std::filesystem::path &path, const Records &records) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  write_header(file, FileHeader{.key = records.key});
  for (const Record &record : records.records) {
    write_record(file, record);
  }
  if (!file.flush()) {
    throw std::runtime_error(std::format("cannot write {}", path.string()));
  }
}

RecordFile::RecordFile(std::filesystem::path path, std::string_view key) : path_(std::move(path)) {
  const std::uint64_t key_hash = hash_key(key);
  std::error_code error;
  if (auto known = read_records(path_); known && known->key == key_hash) {
    records_ = std::move(known->records);
    // What follows damage can never be read again, so new records go in its place.
    std::filesystem::resize_file(path_, known->sound_bytes, error);
    if (error) {
      lucent::warn("history", "{} cannot be written: {}", path_.string(), error.message());
      path_.clear();
    }
    return;
  }
  std::filesystem::create_directories(path_.parent_path(), error);
  try {
    write_records(path_, {.key = key_hash, .records = {}});
  } catch (const std::runtime_error &failure) {
    lucent::warn("history", "{}", failure.what());
    path_.clear();
  }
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
  write_record(file, record);
  if (!file.flush()) {
    lucent::warn("history", "{} cannot be written any more", path_.string());
    path_.clear();
  }
}

} // namespace switchport::history
