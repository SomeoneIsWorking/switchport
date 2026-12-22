#include "switchport/services/files.h"

#include "switchport/services/add_ons.h"

#include <lucent/log.h>

#include <fstream>
#include <system_error>

namespace switchport::services {

namespace fs = std::filesystem;

namespace {

inline constexpr Result kPathNotFound{2, 1};
inline constexpr Result kPathExists{2, 2};
inline constexpr Result kDirectoryNotEmpty{2, 8};
inline constexpr Result kTargetNotFound{2, 1002};
inline constexpr Result kHostFailure{2, 5000};
inline constexpr Result kOutOfRange{2, 3005};

enum EntryType : std::uint32_t { kDirectory = 0, kFile = 1 };

Result to_result(const std::error_code& error) {
    if (!error) {
        return kSuccess;
    }
    if (error == std::errc::no_such_file_or_directory) {
        return kPathNotFound;
    }
    if (error == std::errc::file_exists) {
        return kPathExists;
    }
    if (error == std::errc::directory_not_empty) {
        return kDirectoryNotEmpty;
    }
    lucent::error("services", "save files: {}", error.message());
    return kHostFailure;
}

class StorageService final : public ipc::Service {
public:
    explicit StorageService(const std::shared_ptr<const loader::PackageStorage>& storage) : Service("IStorage") {
        on(0, "Read", [storage](ipc::Request& request) {
            const auto offset = request.in<std::int64_t>();
            const auto size = static_cast<std::size_t>(request.in<std::uint64_t>());
            const auto target = request.output();
            if (offset < 0 || size > target.size()) {
                return kOutOfRange;
            }
            request.defer([storage, offset, part = target.first(size)] { return Result(storage->read(offset, part)); });
            return kSuccess;
        });
        accept(2, "Flush");
        answer(4, "GetSize", storage->size());
        on(5, "OperateRange", [](ipc::Request& request) {
            request.out(std::array<std::uint64_t, 8>{});
            return kSuccess;
        });
    }
};

class FileService final : public ipc::Service {
public:
    explicit FileService(const fs::path& path) : Service("IFile"), path_(path), file_(path, std::ios::binary | std::ios::in | std::ios::out) {
        on(0, "Read", [this](ipc::Request& request) {
            (void)request.in<std::uint32_t>();
            const auto offset = request.in<std::int64_t>();
            const auto size = static_cast<std::size_t>(request.in<std::uint64_t>());
            const auto target = request.output();
            if (offset < 0 || size > target.size()) {
                return kOutOfRange;
            }
            const std::lock_guard lock(mutex_);
            file_.clear();
            file_.seekg(offset);
            file_.read(reinterpret_cast<char*>(target.data()), static_cast<std::streamsize>(size));
            request.out(static_cast<std::uint64_t>(std::max<std::streamsize>(file_.gcount(), 0)));
            return kSuccess;
        });
        on(1, "Write", [this](ipc::Request& request) {
            (void)request.in<std::uint32_t>();
            const auto offset = request.in<std::int64_t>();
            const auto size = static_cast<std::size_t>(request.in<std::uint64_t>());
            const auto source = request.input();
            if (offset < 0 || size > source.size()) {
                return kOutOfRange;
            }
            const std::lock_guard lock(mutex_);
            file_.clear();
            file_.seekp(offset);
            file_.write(reinterpret_cast<const char*>(source.data()), static_cast<std::streamsize>(size));
            file_.flush();
            return file_.good() ? kSuccess : kHostFailure;
        });
        accept(2, "Flush");
        on(3, "SetSize", [this](ipc::Request& request) {
            const std::lock_guard lock(mutex_);
            std::error_code error;
            fs::resize_file(path_, request.in<std::uint64_t>(), error);
            return to_result(error);
        });
        on(4, "GetSize", [this](ipc::Request& request) {
            std::error_code error;
            request.out(static_cast<std::uint64_t>(fs::file_size(path_, error)));
            return to_result(error);
        });
    }

private:
    std::mutex mutex_;
    fs::path path_;
    std::fstream file_;
};

class DirectoryService final : public ipc::Service {
public:
    DirectoryService(const fs::path& path, std::uint32_t filter) : Service("IDirectory") {
        enum Filter : std::uint32_t { kDirectories = 1, kFiles = 2 };
        for (const auto& item : fs::directory_iterator(path)) {
            const bool is_directory = item.is_directory();
            if ((filter & (is_directory ? kDirectories : kFiles)) == 0) {
                continue;
            }
            Entry entry;
            item.path().filename().string().copy(entry.name.data(), entry.name.size() - 1);
            entry.type = is_directory ? kDirectory : kFile;
            entry.size = is_directory ? 0 : item.file_size();
            entries_.push_back(entry);
        }
        on(0, "Read", [this](ipc::Request& request) {
            const auto target = request.output();
            const std::size_t count = std::min(target.size() / sizeof(Entry), entries_.size() - next_);
            std::memcpy(target.data(), entries_.data() + next_, count * sizeof(Entry));
            next_ += count;
            request.out(static_cast<std::uint64_t>(count));
            return kSuccess;
        });
        answer(1, "GetEntryCount", static_cast<std::uint64_t>(entries_.size()));
    }

private:
    struct Entry {
        std::array<char, 0x301> name{};
        std::array<std::uint8_t, 3> reserved{};
        std::uint8_t type = 0;
        std::array<std::uint8_t, 3> reserved_after{};
        std::uint64_t size = 0;
    };
    static_assert(sizeof(Entry) == 0x310);

    std::vector<Entry> entries_;
    std::size_t next_ = 0;
};

class SaveFileSystem final : public ipc::Service {
public:
    SaveFileSystem(std::shared_ptr<SaveStore> saves, fs::path root) : Service("IFileSystem"), root_(std::move(root)) {
        on(0, "CreateFile", [this](ipc::Request& request) {
            (void)request.in<std::uint32_t>();
            const auto size = request.in<std::uint64_t>();
            const fs::path path = host_path(request);
            if (fs::exists(path)) {
                return kPathExists;
            }
            if (!std::ofstream(path, std::ios::binary).good()) {
                return kPathNotFound;
            }
            std::error_code error;
            fs::resize_file(path, size, error);
            return to_result(error);
        });
        const auto remove = [this](ipc::Request& request) {
            std::error_code error;
            const bool removed = fs::remove(host_path(request), error);
            return !removed && !error ? kPathNotFound : to_result(error);
        };
        on(1, "DeleteFile", remove);
        on(2, "CreateDirectory", [this](ipc::Request& request) {
            std::error_code error;
            const bool created = fs::create_directory(host_path(request), error);
            return !created && !error ? kPathExists : to_result(error);
        });
        on(3, "DeleteDirectory", remove);
        on(4, "DeleteDirectoryRecursively", [this](ipc::Request& request) {
            const fs::path path = host_path(request);
            std::error_code error;
            return fs::remove_all(path, error) == 0 && !error ? kPathNotFound : to_result(error);
        });
        const auto rename = [this](ipc::Request& request) {
            const fs::path target = host_path(request, 1);
            if (fs::exists(target)) {
                return kPathExists;
            }
            std::error_code error;
            fs::rename(host_path(request), target, error);
            return to_result(error);
        };
        on(5, "RenameFile", rename);
        on(6, "RenameDirectory", rename);
        on(7, "GetEntryType", [this](ipc::Request& request) {
            const fs::path path = host_path(request);
            if (!fs::exists(path)) {
                return kPathNotFound;
            }
            request.out(fs::is_directory(path) ? kDirectory : kFile);
            return kSuccess;
        });
        on(8, "OpenFile", [this](ipc::Request& request) {
            const fs::path path = host_path(request);
            if (!fs::is_regular_file(path)) {
                return kPathNotFound;
            }
            request.move_object(std::make_shared<FileService>(path));
            return kSuccess;
        });
        on(9, "OpenDirectory", [this](ipc::Request& request) {
            const auto filter = request.in<std::uint32_t>();
            const fs::path path = host_path(request);
            if (!fs::is_directory(path)) {
                return kPathNotFound;
            }
            request.move_object(std::make_shared<DirectoryService>(path, filter));
            return kSuccess;
        });
        on(10, "Commit", [this, saves = std::move(saves)](ipc::Request&) {
            try {
                saves->commit(root_);
            } catch (const fs::filesystem_error& error) {
                return to_result(error.code());
            }
            return kSuccess;
        });
        answer(11, "GetFreeSpaceSize", kReportedSpace);
        answer(12, "GetTotalSpaceSize", kReportedSpace);
        on(13, "CleanDirectoryRecursively", [this](ipc::Request& request) {
            std::error_code error;
            for (const auto& item : fs::directory_iterator(host_path(request), error)) {
                fs::remove_all(item.path(), error);
            }
            return to_result(error);
        });
        answer(14, "GetFileTimeStampRaw", std::array<std::uint64_t, 4>{});
    }

private:
    static constexpr std::uint64_t kReportedSpace = 0x40000000;

    [[nodiscard]] fs::path host_path(const ipc::Request& request, std::size_t index = 0) const {
        const auto bytes = request.input(index);
        const auto* text = reinterpret_cast<const char*>(bytes.data());
        const std::string_view guest(text, strnlen(text, bytes.size()));
        fs::path path = root_;
        for (const auto& part : fs::path(guest).relative_path()) {
            if (part != ".." && part != ".") {
                path /= part;
            }
        }
        return path;
    }

    fs::path root_;
};

/// Names a save: whose it is and what for.
struct SaveAttribute {
    std::uint64_t program_id = 0;
    std::array<std::uint64_t, 2> user{};
    std::uint64_t system_save_id = 0;
    SaveKind kind = SaveKind::System;
    std::uint8_t rank = 0;
    std::uint16_t index = 0;
    std::array<std::uint32_t, 7> reserved{};
};
static_assert(sizeof(SaveAttribute) == 0x40);

class FileSystems final : public ipc::Service {
public:
    FileSystems(std::uint64_t program_id, const loader::GamePackages& packages, const std::shared_ptr<SaveStore>& saves) : Service("fsp-srv") {
        accept(1, "SetCurrentProcess");
        on(22, "CreateSaveDataFileSystem", [saves](ipc::Request& request) {
            const auto attribute = request.in<SaveAttribute>();
            saves->create(attribute.kind, attribute.index);
            return kSuccess;
        });
        const auto open_save = [saves](ipc::Request& request) {
            (void)request.in<std::uint64_t>();
            const auto attribute = request.in<SaveAttribute>();
            if (attribute.kind == SaveKind::Temporary) {
                saves->create(attribute.kind, attribute.index);
            }
            auto root = saves->open(attribute.kind, attribute.index);
            if (!root) {
                return kTargetNotFound;
            }
            request.move_object(std::make_shared<SaveFileSystem>(saves, std::move(*root)));
            return kSuccess;
        };
        on(51, "OpenSaveDataFileSystem", open_save);
        on(53, "OpenReadOnlySaveDataFileSystem", open_save);
        const auto open_program = [&packages](ipc::Request& request) { return open_files(request, packages, 0); };
        on(200, "OpenDataStorageByCurrentProcess", open_program);
        on(202, "OpenDataStorageByDataId", [program_id, &packages](ipc::Request& request) {
            (void)request.in<std::uint8_t>();
            const auto id = request.in<std::uint64_t>();
            const std::uint64_t base = add_on_base_id(program_id);
            if (id < base || id >= base + 0x1000) {
                lucent::warn("services", "system data {:#x} is not available", id);
                return kTargetNotFound;
            }
            return open_files(request, packages, static_cast<int>(id - base));
        });
        on(203, "OpenPatchDataStorageByCurrentProcess", open_program);
        on(400, "OpenDataStorageByCurrentProcess", open_program);
        accept(1003, "DisableAutoSaveDataCreation");
        accept(1004, "SetGlobalAccessLogMode");
        answer(1005, "GetGlobalAccessLogMode", std::uint32_t{0});
        accept(1006, "OutputAccessLogToSdCard");
        answer(1011, "GetProgramIndexForAccessLog", std::uint32_t{0}, std::uint32_t{1});
    }

private:
    static Result open_files(ipc::Request& request, const loader::GamePackages& packages, int add_on) {
        auto storage = packages.open_files(add_on);
        if (storage == nullptr) {
            return kTargetNotFound;
        }
        request.move_object(std::make_shared<StorageService>(storage));
        return kSuccess;
    }
};

} // namespace

std::shared_ptr<ipc::Service> create_file_systems(std::uint64_t program_id, const loader::GamePackages& packages,
                                                  std::shared_ptr<SaveStore> saves) {
    return std::make_shared<FileSystems>(program_id, packages, saves);
}

} // namespace switchport::services
