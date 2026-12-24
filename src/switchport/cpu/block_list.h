#pragma once

#include "switchport/history/record_file.h"

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace switchport::cpu {

/// In front of the key of every file with such records; changes with their layout.
inline constexpr std::string_view kBlockFormat = "blocks 2\n";

/// Locations of translated blocks as a record: sorted, each as its distance from the one before.
[[nodiscard]] history::Record pack_blocks(std::vector<std::uint64_t> locations);
/// Adds the locations of a record to `locations`.
void unpack_blocks(std::span<const std::uint8_t> record, std::vector<std::uint64_t> &locations);

} // namespace switchport::cpu
