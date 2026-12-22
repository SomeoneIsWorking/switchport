#pragma once

#include "switchport/services/files.h"
#include "switchport/services/system.h"

namespace switchport::services {

/// The application's link to the home menu: focus, operation mode, save creation, library applets.
[[nodiscard]] std::shared_ptr<ipc::Service> create_application_proxies(const SystemOptions &options,
                                                                       std::shared_ptr<SaveStore> saves);
[[nodiscard]] std::shared_ptr<ipc::Service> create_performance_manager();

} // namespace switchport::services
