#pragma once

#include "switchport/ipc/service.h"

namespace switchport::services {

/// The console's log service: what the program logs comes out under the `guest` channel.
[[nodiscard]] std::shared_ptr<ipc::Service> create_guest_log();
/// Where the program registers details of an error it may show later.
[[nodiscard]] std::shared_ptr<ipc::Service> create_error_context();

} // namespace switchport::services
