#pragma once

#include "switchport/ipc/service.h"

namespace switchport::services {

/// Opens audio renderers and tells of the console's sound devices.
[[nodiscard]] std::shared_ptr<ipc::Service> create_audio_renderers(bool audible);
/// Opens plain sample queues.
[[nodiscard]] std::shared_ptr<ipc::Service> create_audio_outputs(bool audible);

} // namespace switchport::services
