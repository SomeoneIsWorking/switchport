#pragma once

#include "switchport/ipc/service.h"

namespace switchport::services {

/// The console's Opus decoder.
[[nodiscard]] std::shared_ptr<ipc::Service> create_opus_decoders();

} // namespace switchport::services
