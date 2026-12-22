#pragma once

#include "switchport/kernel/process.h"
#include "switchport/nvn/frame.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace switchport::nvn {

/// NVN for one process: takes the place of the graphics driver inside the guest's SDK.
class Driver {
public:
    /// Finds an SDK function by its linker name.
    using FindExport = std::function<std::optional<std::uint64_t>(std::string_view name)>;

    /// Throws `std::runtime_error` when the graphics card cannot be used. Call before the process starts.
    Driver(kernel::Process& process, const FindExport& find_export);
    ~Driver();
    Driver(const Driver&) = delete;
    Driver& operator=(const Driver&) = delete;

    /// The next picture the program presents.
    [[nodiscard]] std::optional<Frame> capture(std::chrono::milliseconds timeout);
    /// What the renderer has done so far, for a maintainer to read.
    [[nodiscard]] std::string describe() const;

private:
    class Parts;
    std::unique_ptr<Parts> parts_;
};

} // namespace switchport::nvn
