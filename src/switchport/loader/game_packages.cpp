#include "switchport/loader/game_packages.h"

#include <algorithm>
#include <array>
#include <stdexcept>

extern "C" {
// Exported by managed/packages.
int spm_last_error(std::uint8_t* buffer, int capacity);
std::intptr_t spm_packages_open(const char* key_folder, const char* files);
std::uint64_t spm_packages_program_id(std::intptr_t packages);
int spm_packages_add_ons(std::intptr_t packages, int* indices, int capacity);
std::int64_t spm_packages_read_file(std::intptr_t packages, const char* name, std::uint8_t* buffer, std::int64_t capacity);
std::intptr_t spm_romfs_open(std::intptr_t packages, int index, std::int64_t* size);
std::uint32_t spm_storage_read(std::intptr_t storage, std::int64_t offset, std::uint8_t* buffer, std::int64_t size);
void spm_close(std::intptr_t handle);
}

namespace switchport::loader {

namespace {

inline constexpr std::int64_t kFileFailed = -2;

[[noreturn]] void throw_last_error() {
    std::string message(1024, '\0');
    const int length = spm_last_error(reinterpret_cast<std::uint8_t*>(message.data()), static_cast<int>(message.size()));
    message.resize(static_cast<std::size_t>(std::min<int>(length, static_cast<int>(message.size()))));
    throw std::runtime_error(message);
}

} // namespace

PackageStorage::~PackageStorage() {
    spm_close(handle_);
}

std::uint32_t PackageStorage::read(std::int64_t offset, std::span<std::uint8_t> destination) const {
    return spm_storage_read(handle_, offset, destination.data(), static_cast<std::int64_t>(destination.size()));
}

GamePackages::GamePackages(const std::filesystem::path& key_folder, std::span<const std::filesystem::path> files) {
    std::string list;
    for (const std::filesystem::path& file : files) {
        list += file.string() + '\n';
    }
    handle_ = spm_packages_open(key_folder.string().c_str(), list.c_str());
    if (handle_ == 0) {
        throw_last_error();
    }
}

GamePackages::~GamePackages() {
    spm_close(handle_);
}

std::uint64_t GamePackages::program_id() const {
    return spm_packages_program_id(handle_);
}

std::vector<int> GamePackages::add_ons() const {
    std::vector<int> indices(static_cast<std::size_t>(spm_packages_add_ons(handle_, nullptr, 0)));
    spm_packages_add_ons(handle_, indices.data(), static_cast<int>(indices.size()));
    return indices;
}

std::shared_ptr<const PackageStorage> GamePackages::open_files(int add_on) const {
    std::int64_t size = 0;
    const std::intptr_t storage = spm_romfs_open(handle_, add_on, &size);
    if (storage == 0) {
        throw_last_error();
    }
    return std::make_shared<PackageStorage>(storage, size);
}

std::optional<std::vector<std::uint8_t>> GamePackages::read_file(const std::string& name) const {
    const std::int64_t size = spm_packages_read_file(handle_, name.c_str(), nullptr, 0);
    if (size == kFileFailed) {
        throw_last_error();
    }
    if (size < 0) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (spm_packages_read_file(handle_, name.c_str(), bytes.data(), size) != size) {
        throw_last_error();
    }
    return bytes;
}

} // namespace switchport::loader
