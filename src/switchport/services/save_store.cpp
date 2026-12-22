#include "switchport/services/save_store.h"

#include <format>

namespace switchport::services {

namespace fs = std::filesystem;

namespace {

inline constexpr const char* kKept = "kept";
inline constexpr const char* kWorking = "working";
inline constexpr const char* kIncoming = "incoming";
inline constexpr const char* kReady = "ready";

} // namespace

fs::path SaveStore::save_folder(SaveKind kind, std::uint16_t index) const {
    switch (kind) {
    case SaveKind::Account:
        return folder_ / "account";
    case SaveKind::Device:
        return folder_ / "device";
    case SaveKind::Bcat:
        return folder_ / "bcat";
    case SaveKind::Temporary:
        return folder_ / "temporary";
    case SaveKind::Cache:
        return folder_ / std::format("cache-{}", index);
    case SaveKind::System:
        break;
    }
    return folder_ / "system";
}

void SaveStore::create(SaveKind kind, std::uint16_t index) {
    const std::lock_guard lock(mutex_);
    fs::create_directories(save_folder(kind, index) / kKept);
}

/// "ready" is a complete new copy whose switch to "kept" was interrupted.
void SaveStore::recover(const fs::path& save) {
    if (fs::exists(save / kReady)) {
        fs::remove_all(save / kKept);
        fs::rename(save / kReady, save / kKept);
    }
}

std::optional<fs::path> SaveStore::open(SaveKind kind, std::uint16_t index) {
    const std::lock_guard lock(mutex_);
    const fs::path save = save_folder(kind, index);
    recover(save);
    if (!fs::exists(save / kKept)) {
        return std::nullopt;
    }
    fs::remove_all(save / kWorking);
    fs::copy(save / kKept, save / kWorking, fs::copy_options::recursive);
    return save / kWorking;
}

void SaveStore::commit(const fs::path& working) {
    const std::lock_guard lock(mutex_);
    const fs::path save = working.parent_path();
    fs::remove_all(save / kIncoming);
    fs::copy(working, save / kIncoming, fs::copy_options::recursive);
    fs::rename(save / kIncoming, save / kReady);
    recover(save);
}

} // namespace switchport::services
