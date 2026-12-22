#pragma once

#include "switchport/ipc/service.h"

namespace switchport::services {

/// The network interface manager of a console that is offline.
[[nodiscard]] std::shared_ptr<ipc::Service> create_network();
/// Parental control with no restriction set.
[[nodiscard]] std::shared_ptr<ipc::Service> create_parental_control();

} // namespace switchport::services
