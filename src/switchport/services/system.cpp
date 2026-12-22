#include "switchport/services/system.h"

#include "switchport/services/accounts.h"
#include "switchport/services/add_ons.h"
#include "switchport/services/applet.h"
#include "switchport/services/controllers.h"
#include "switchport/services/display.h"
#include "switchport/services/files.h"
#include "switchport/services/guest_log.h"
#include "switchport/services/internet.h"
#include "switchport/services/network.h"
#include "switchport/services/opus.h"
#include "switchport/services/settings.h"
#include "switchport/services/sound.h"
#include "switchport/services/time.h"

#include <lucent/log.h>

#include <algorithm>

namespace switchport::services {

namespace {

inline constexpr Result kNotRegistered{21, 7};
inline constexpr Result kNotAllowed{21, 8};

class ServiceManager final : public ipc::Service {
public:
    explicit ServiceManager(const System& system) : Service("sm:") {
        accept(0, "RegisterClient");
        on(1, "GetServiceHandle", [&system](ipc::Request& request) {
            const auto packed = request.in<std::array<char, 8>>();
            const std::string name(packed.data(), strnlen(packed.data(), packed.size()));
            if (!system.allows(name)) {
                // The reader finds the result behind a handle, so there is always one.
                request.reply_moves.push_back(0);
                return kNotAllowed;
            }
            auto service = system.open(name);
            if (service == nullptr) {
                lucent::error("services", "the program asked for {}, which is not there", name);
                request.reply_moves.push_back(0);
                return kNotRegistered;
            }
            request.move_object(std::move(service));
            return kSuccess;
        });
        accept(4, "DetachClient");
    }
};

} // namespace

System::System(SystemOptions options, const loader::GamePackages& packages, input::ControllerSource& controllers)
    : options_(std::move(options)) {
    const auto saves = std::make_shared<SaveStore>(options_.save_folder);
    // The console makes the player's save before it starts a program.
    saves->create(SaveKind::Account, 0);
    const auto clock = std::make_shared<Clock>();
    const auto pads = std::make_shared<ControllerPanel>(controllers);
    provide("set", [this] { return create_settings(options_.language); });
    provide("apm", [] { return create_performance_manager(); });
    provide("appletOE", [this, saves] { return create_application_proxies(options_, saves); });
    provide("acc:u0", [this] { return create_accounts(options_.user_name); });
    provide("aoc:u", [this, &packages] { return create_add_ons(options_.program_id, packages.add_ons()); });
    provide("audout:u", [this] { return create_audio_outputs(options_.audible); });
    provide("audren:u", [this] { return create_audio_renderers(options_.audible); });
    provide("fsp-srv", [this, saves, &packages] { return create_file_systems(options_.program_id, packages, saves); });
    provide("hwopus", [] { return create_opus_decoders(); });
    provide("hid", [pads] { return create_controllers(pads); });
    provide("bsd:u", [] { return create_sockets(); });
    provide("sfdnsres", [] { return create_name_lookup(); });
    provide("nsd:u", [] { return create_server_names(); });
    provide("ssl", [] { return create_tls(); });
    provide("ectx:aw", [] { return create_error_context(); });
    provide("lm", [] { return create_guest_log(); });
    provide("nifm:u", [] { return create_network(); });
    provide("pctl", [] { return create_parental_control(); });
    provide("pctl:a", [] { return create_parental_control(); });
    provide("time:u", [clock] { return create_time(clock); });
    provide("vi:u", [this] { return create_display(options_.display_width, options_.display_height); });
}

System::~System() = default;

std::shared_ptr<ipc::Session> System::connect(std::string_view port) const {
    return port == "sm:" ? std::make_shared<ipc::Session>(std::make_shared<ServiceManager>(*this)) : nullptr;
}

void System::provide(std::string name, CreateService create) {
    services_[std::move(name)] = std::move(create);
}

bool System::allows(std::string_view name) const {
    return std::ranges::any_of(options_.allowed_services, [name](std::string_view allowed) {
        return allowed.ends_with('*') ? name.starts_with(allowed.substr(0, allowed.size() - 1)) : name == allowed;
    });
}

std::shared_ptr<ipc::Service> System::open(const std::string& name) const {
    const auto found = services_.find(name);
    return found == services_.end() ? nullptr : found->second();
}

} // namespace switchport::services
