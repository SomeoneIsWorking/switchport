#include "switchport/loader/package_files.h"

#include <array>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace switchport::loader {

namespace {

/// Offsets and sizes of a RomFS, all from its start.
struct Header {
  std::uint64_t size;
  std::uint64_t folder_buckets;
  std::uint64_t folder_buckets_size;
  std::uint64_t folders;
  std::uint64_t folders_size;
  std::uint64_t file_buckets;
  std::uint64_t file_buckets_size;
  std::uint64_t files;
  std::uint64_t files_size;
  std::uint64_t data;
};

inline constexpr std::uint32_t kNone = 0xFFFFFFFF;
/// More than the names of any game take.
inline constexpr std::uint64_t kMostTableBytes = 256U << 20U;

struct Folder {
  std::uint32_t parent;
  std::uint32_t next;
  std::uint32_t first_folder;
  std::uint32_t first_file;
  std::uint32_t same_bucket;
  std::uint32_t name_size;
};

struct StoredFile {
  std::uint32_t folder;
  std::uint32_t next;
  std::uint64_t offset;
  std::uint64_t size;
  std::uint32_t same_bucket;
  std::uint32_t name_size;
};

[[noreturn]] void throw_damaged() {
  throw std::runtime_error("the package's list of files is damaged");
}

/// The entry at a place of a table, whose name follows it.
template <typename Entry>
std::pair<Entry, std::string_view> entry_at(const std::vector<std::uint8_t> &table, std::uint32_t at) {
  Entry entry;
  if (std::uint64_t{at} + sizeof(entry) > table.size()) {
    throw_damaged();
  }
  std::memcpy(&entry, table.data() + at, sizeof(entry));
  const std::size_t name = std::size_t{at} + sizeof(entry);
  if (name + entry.name_size > table.size()) {
    throw_damaged();
  }
  return {entry, std::string_view(reinterpret_cast<const char *>(table.data()) + name, entry.name_size)};
}

/// The entry of that name in the chain that starts at `at`.
template <typename Entry>
std::optional<Entry> find_in_chain(const std::vector<std::uint8_t> &table, std::uint32_t at, std::string_view name) {
  for (std::size_t steps = 0; at != kNone; ++steps) {
    const auto [entry, own_name] = entry_at<Entry>(table, at);
    if (own_name == name) {
      return entry;
    }
    if (steps > table.size() / sizeof(Entry)) {
      throw_damaged();
    }
    at = entry.next;
  }
  return std::nullopt;
}

} // namespace

PackageFiles::PackageFiles(std::shared_ptr<const PackageStorage> storage) : storage_(std::move(storage)) {
  std::array<std::uint8_t, sizeof(Header)> bytes{};
  read_storage(0, bytes);
  Header header{};
  std::memcpy(&header, bytes.data(), sizeof(header));
  if (header.size != sizeof(header)) {
    throw_damaged();
  }
  folders_ = read_table(header.folders, header.folders_size);
  files_ = read_table(header.files, header.files_size);
  data_ = header.data;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): an offset and a size
std::vector<std::uint8_t> PackageFiles::read_table(std::uint64_t offset, std::uint64_t size) const {
  if (size > kMostTableBytes) {
    throw_damaged();
  }
  std::vector<std::uint8_t> table(size);
  read_storage(offset, table);
  return table;
}

void PackageFiles::read_storage(std::uint64_t offset, std::span<std::uint8_t> destination) const {
  if (storage_->read(static_cast<std::int64_t>(offset), destination) != 0) {
    throw std::runtime_error("the package cannot be read");
  }
}

std::optional<PackageFiles::File> PackageFiles::find(std::string_view path) const {
  Folder folder = entry_at<Folder>(folders_, 0).first;
  for (std::size_t end = path.find('/'); end != std::string_view::npos; end = path.find('/')) {
    const std::optional<Folder> inner = find_in_chain<Folder>(folders_, folder.first_folder, path.substr(0, end));
    if (!inner) {
      return std::nullopt;
    }
    folder = *inner;
    path.remove_prefix(end + 1);
  }
  const std::optional<StoredFile> file = find_in_chain<StoredFile>(files_, folder.first_file, path);
  if (!file) {
    return std::nullopt;
  }
  return File{.offset = data_ + file->offset, .size = file->size};
}

void PackageFiles::read(const File &file, std::uint64_t offset, std::span<std::uint8_t> destination) const {
  if (offset > file.size || destination.size() > file.size - offset) {
    throw_damaged();
  }
  read_storage(file.offset + offset, destination);
}

} // namespace switchport::loader
