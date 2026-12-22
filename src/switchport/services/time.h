#pragma once

#include "switchport/ipc/service.h"

namespace switchport::services {

struct SteadyPoint {
    std::int64_t seconds = 0;
    std::array<std::uint64_t, 2> source{};
};

/// Turns steady time into calendar time: seconds to add, valid for one clock source.
struct ClockContext {
    std::int64_t offset = 0;
    SteadyPoint point;
};

/// The console's clocks, set from the host's, and the memory page the guest reads them from.
class Clock {
public:
    Clock();

    [[nodiscard]] SteadyPoint steady() const;
    [[nodiscard]] const ClockContext& context() const {
        return context_;
    }
    [[nodiscard]] std::int64_t now() const;
    [[nodiscard]] const std::shared_ptr<kernel::SharedMemory>& page() const {
        return page_;
    }

private:
    std::shared_ptr<kernel::SharedMemory> page_;
    ClockContext context_;
};

[[nodiscard]] std::shared_ptr<ipc::Service> create_time(std::shared_ptr<Clock> clock);

} // namespace switchport::services
