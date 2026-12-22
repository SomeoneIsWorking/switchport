#pragma once

#include "switchport/ipc/service.h"

namespace switchport::services {

/// Sockets on a console with no network: every call answers that the network is down.
[[nodiscard]] std::shared_ptr<ipc::Service> create_sockets();
/// Name lookup that finds no host.
[[nodiscard]] std::shared_ptr<ipc::Service> create_name_lookup();
/// The server name directory, which leaves every name as it is.
[[nodiscard]] std::shared_ptr<ipc::Service> create_server_names();
/// TLS with an empty certificate store.
[[nodiscard]] std::shared_ptr<ipc::Service> create_tls();

} // namespace switchport::services
