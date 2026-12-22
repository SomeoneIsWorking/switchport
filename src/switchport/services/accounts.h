#pragma once

#include "switchport/ipc/service.h"

namespace switchport::services {

/// The account service with one local user, always signed in, and no online account.
[[nodiscard]] std::shared_ptr<ipc::Service> create_accounts(std::string user_name);

} // namespace switchport::services
