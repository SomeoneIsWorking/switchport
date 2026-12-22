#pragma once

#include "switchport/input/controller_state.h"
#include "switchport/ipc/service.h"
#include "switchport/services/ticker.h"

namespace switchport::services {

/// The page of controller states the guest reads directly, kept up to date from the host's.
class ControllerPanel {
public:
    explicit ControllerPanel(input::ControllerSource& source);

    void begin_updates();
    [[nodiscard]] const std::shared_ptr<kernel::SharedMemory>& page() const {
        return page_;
    }
    [[nodiscard]] input::ControllerSource& source() const {
        return source_;
    }

private:
    void update();

    input::ControllerSource& source_;
    std::shared_ptr<kernel::SharedMemory> page_;
    std::uint64_t sample_ = 0;
    std::mutex mutex_;
    std::unique_ptr<Ticker> ticker_;
};

[[nodiscard]] std::shared_ptr<ipc::Service> create_controllers(std::shared_ptr<ControllerPanel> panel);

} // namespace switchport::services
