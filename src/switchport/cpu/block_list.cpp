#include "switchport/cpu/block_list.h"

#include <algorithm>

namespace switchport::cpu {

namespace {

// Seven bits a byte, the lowest first; the top bit says that more follow.
inline constexpr std::uint64_t kSeven = 0x7F;
inline constexpr std::uint8_t kMore = 0x80;

} // namespace

history::Record pack_blocks(std::vector<std::uint64_t> locations) {
  std::ranges::sort(locations);
  history::Record record;
  std::uint64_t before = 0;
  for (const std::uint64_t location : locations) {
    std::uint64_t distance = location - before;
    before = location;
    for (; distance > kSeven; distance >>= 7U) {
      record.push_back(static_cast<std::uint8_t>(distance & kSeven) | kMore);
    }
    record.push_back(static_cast<std::uint8_t>(distance));
  }
  return record;
}

void unpack_blocks(std::span<const std::uint8_t> record, std::vector<std::uint64_t> &locations) {
  std::uint64_t location = 0;
  std::uint64_t distance = 0;
  unsigned shift = 0;
  for (const std::uint8_t byte : record) {
    distance |= (byte & kSeven) << shift;
    shift = (shift + 7) % 64;
    if ((byte & kMore) == 0) {
      location += distance;
      locations.push_back(location);
      distance = 0;
      shift = 0;
    }
  }
}

} // namespace switchport::cpu
