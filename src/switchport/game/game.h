#pragma once

#include "switchport/kernel/process.h"
#include "switchport/loader/game_packages.h"
#include "switchport/loader/program_image.h"
#include "switchport/services/system.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace switchport {

struct GameOptions {
    std::filesystem::path key_folder;
    std::vector<std::filesystem::path> packages;
    std::filesystem::path save_folder;
    std::string language = "en-US";
    std::string user_name = "Player";
    std::uint32_t display_width = 1920;
    std::uint32_t display_height = 1080;
};

/// One game: its packages opened, its program loaded and the system it runs on.
class Game {
public:
    /// Throws `std::runtime_error` with the reason when the packages cannot be used.
    Game(const GameOptions& options, input::ControllerSource& controllers);

    [[nodiscard]] kernel::Process& process() {
        return *process_;
    }
    [[nodiscard]] services::System& system() {
        return *system_;
    }
    [[nodiscard]] const std::string& version() const {
        return system_->options().version;
    }

    /// The guest address of a function a module exports, by its linker name.
    [[nodiscard]] std::optional<std::uint64_t> find_export(std::string_view name) const;
    [[nodiscard]] const kernel::Module& module(std::string_view name) const;

    void start();

private:
    void load_modules();

    loader::GamePackages packages_;
    std::unique_ptr<services::System> system_;
    std::unique_ptr<kernel::Process> process_;
    std::unordered_map<std::string, std::uint64_t> exports_;
    std::uint64_t entry_ = 0;
};

} // namespace switchport
