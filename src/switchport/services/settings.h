#pragma once

#include "switchport/ipc/service.h"

namespace switchport::services {

/// The console's name for a language, packed as it appears in messages.
[[nodiscard]] std::uint64_t language_code(std::string_view language);

[[nodiscard]] std::shared_ptr<ipc::Service> create_settings(std::string_view language);

} // namespace switchport::services
