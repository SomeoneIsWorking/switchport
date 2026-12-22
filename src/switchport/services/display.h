#pragma once

#include "switchport/ipc/service.h"

namespace switchport::services {

/// The display service. Its layers only name the screen: images reach it through NVN, which is not
/// guest code here and never queues buffers.
[[nodiscard]] std::shared_ptr<ipc::Service> create_display(std::uint32_t width, std::uint32_t height);

} // namespace switchport::services
