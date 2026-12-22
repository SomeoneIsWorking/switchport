#pragma once

#include "switchport/ipc/service.h"

namespace switchport::services {

[[nodiscard]] constexpr std::uint64_t add_on_base_id(std::uint64_t program_id) {
    return program_id + 0x1000;
}

/// Reports the installed add-ons, by index.
[[nodiscard]] std::shared_ptr<ipc::Service> create_add_ons(std::uint64_t program_id, std::vector<int> installed);

} // namespace switchport::services
