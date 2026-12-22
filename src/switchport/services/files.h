#pragma once

#include "switchport/ipc/service.h"
#include "switchport/loader/game_packages.h"
#include "switchport/services/save_store.h"

namespace switchport::services {

/// The file system service: the game's own files and add-ons, read only, and its saves.
[[nodiscard]] std::shared_ptr<ipc::Service> create_file_systems(std::uint64_t program_id, const loader::GamePackages& packages,
                                                                std::shared_ptr<SaveStore> saves);

} // namespace switchport::services
