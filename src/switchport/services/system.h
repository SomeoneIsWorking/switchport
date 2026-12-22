#pragma once

#include "switchport/input/controller_state.h"
#include "switchport/ipc/session.h"
#include "switchport/kernel/process.h"
#include "switchport/loader/game_packages.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace switchport::services {

/// The one console user.
struct UserId {
    std::uint64_t low = 1;
    std::uint64_t high = 0;
    bool operator==(const UserId&) const = default;
};

struct SystemOptions {
    std::uint64_t program_id = 0;
    std::string version;
    /// A console language code such as "en-US".
    std::string language = "en-US";
    std::string user_name = "Player";
    std::filesystem::path save_folder;
    /// The services the program may use, as its metadata names them.
    std::vector<std::string> allowed_services;
    /// False keeps the run silent.
    bool audible = true;
    std::uint32_t display_width = 1920;
    std::uint32_t display_height = 1080;
};

/// The console's system services as one unit: a port creates it and gives `connect` to the process.
class System {
public:
    System(SystemOptions options, const loader::GamePackages& packages, input::ControllerSource& controllers);
    ~System();
    System(const System&) = delete;
    System& operator=(const System&) = delete;

    /// For `kernel::Process`: a session with a named kernel port, or null.
    [[nodiscard]] std::shared_ptr<ipc::Session> connect(std::string_view port) const;

    using CreateService = std::function<std::shared_ptr<ipc::Service>()>;
    /// Adds or replaces a service the guest finds by name.
    void provide(std::string name, CreateService create);
    [[nodiscard]] bool allows(std::string_view name) const;
    [[nodiscard]] std::shared_ptr<ipc::Service> open(const std::string& name) const;

    [[nodiscard]] const SystemOptions& options() const {
        return options_;
    }

private:
    SystemOptions options_;
    std::map<std::string, CreateService> services_;
};

} // namespace switchport::services
