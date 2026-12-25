#pragma once

#include "switchport/audio/output.h"
#include "switchport/ipc/service.h"

namespace switchport::services {

/// Opens audio renderers and tells of the console's sound devices.
[[nodiscard]] std::shared_ptr<ipc::Service> create_audio_renderers(const audio::OutputOptions &output);
/// Opens plain sample queues.
[[nodiscard]] std::shared_ptr<ipc::Service> create_audio_outputs(const audio::OutputOptions &output);

} // namespace switchport::services
