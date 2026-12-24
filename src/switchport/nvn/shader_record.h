#pragma once

#include "switchport/history/record_file.h"

#include <cstdint>
#include <optional>

namespace switchport::nvn {

// Records of `ShaderHistory`, for tools that know nothing of shaders.

/// A record without the shader's code, as the port may carry it; nothing when it is damaged.
[[nodiscard]] std::optional<history::Record> without_code(const history::Record &record);
/// The same for records of one translation.
[[nodiscard]] std::optional<std::uint64_t> identity_of(const history::Record &record);

} // namespace switchport::nvn
