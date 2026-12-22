#pragma once

#include "switchport/kernel/result.h"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>

namespace switchport::services {

enum class SaveKind : std::uint8_t { System = 0, Account = 1, Bcat = 2, Device = 3, Temporary = 4, Cache = 5 };

/// The player's saves as plain folders. The guest writes to a working copy; `commit` replaces the
/// kept copy in one step, so an interrupted save leaves the last finished one.
class SaveStore {
public:
    explicit SaveStore(std::filesystem::path folder) : folder_(std::move(folder)) {}

    void create(SaveKind kind, std::uint16_t index);
    /// The working copy of a save, started from the kept one; nothing when it was never created.
    [[nodiscard]] std::optional<std::filesystem::path> open(SaveKind kind, std::uint16_t index);
    void commit(const std::filesystem::path& working);

private:
    [[nodiscard]] std::filesystem::path save_folder(SaveKind kind, std::uint16_t index) const;
    static void recover(const std::filesystem::path& save);

    std::mutex mutex_;
    std::filesystem::path folder_;
};

} // namespace switchport::services
