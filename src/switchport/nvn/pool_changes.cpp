#include "switchport/nvn/pool_changes.h"

#include "switchport/memory/host_pages.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <utility>

namespace switchport::nvn {

namespace {

constexpr std::uint64_t kBits = 64;
/// Changes closer than this go to the card as one.
constexpr std::uint64_t kNear = 64;

/// The bits of word `word` for the blocks from `first` to `last`.
std::uint64_t mask_of(std::uint64_t word, std::uint64_t first, std::uint64_t last) {
  const std::uint64_t from = first / kBits == word ? ~0ULL << (first % kBits) : ~0ULL;
  const std::uint64_t to = last / kBits == word ? ~0ULL >> (kBits - 1 - last % kBits) : ~0ULL;
  return from & to;
}

void add(std::vector<PoolChanges::Range> &changes, std::uint64_t begin, std::uint64_t end, std::uint64_t near) {
  if (!changes.empty() && begin <= changes.back().end + near) {
    changes.back().end = end;
  } else {
    changes.push_back({.begin = begin, .end = end});
  }
}

} // namespace

PoolChanges::PoolChanges(std::uint8_t *memory, std::uint64_t size, bool told)
    : memory_(memory), size_(size), told_(told),
      known_(reinterpret_cast<std::uint8_t *>(memory::host::allocate(size))), // NOLINT(performance-no-int-to-ptr)
      wrote_(size / (kBlock * kBits) + 1), used_(wrote_.size()), sent_(wrote_.size()), looked_at_(wrote_.size()),
      first_used_(wrote_.size()) {}

PoolChanges::~PoolChanges() {
  memory::host::unreserve(reinterpret_cast<std::uint64_t>(known_), size_);
}

PoolChanges::Range PoolChanges::clip(std::uint64_t offset, std::uint64_t size) const {
  const std::uint64_t begin = std::min(offset, size_);
  return {.begin = begin, .end = begin + std::min(size, size_ - begin)};
}

void PoolChanges::program_wrote(std::uint64_t offset, std::uint64_t size) {
  const Range range = clip(offset, size);
  if (range.begin == range.end) {
    return;
  }
  const std::uint64_t first = range.begin / kBlock;
  const std::uint64_t last = (range.end - 1) / kBlock;
  for (std::uint64_t word = first / kBits; word <= last / kBits; ++word) {
    wrote_[word].fetch_or(mask_of(word, first, last), std::memory_order_release);
  }
}

void PoolChanges::use(const Range &range) {
  if (range.begin == range.end) {
    return;
  }
  const std::uint64_t first = range.begin / kBlock;
  const std::uint64_t last = (range.end - 1) / kBlock;
  for (std::uint64_t word = first / kBits; word <= last / kBits; ++word) {
    used_[word] |= mask_of(word, first, last);
  }
  first_used_ = std::min(first_used_, first / kBits);
  last_used_ = std::max(last_used_, last / kBits);
}

void PoolChanges::will_read(std::uint64_t offset, std::uint64_t size) {
  use(clip(offset, size));
}

void PoolChanges::will_write(std::uint64_t offset, std::uint64_t size, Writes writes) {
  Range range = clip(offset, size);
  if (writes == Writes::Somewhere) {
    range.begin = range.begin / kWord * kWord;
    range.end = std::min((range.end + kWord - 1) / kWord * kWord, size_);
  }
  use(range);
  if (range.begin != range.end) {
    writes_.push_back({.range = range, .writes = writes});
  }
}

bool PoolChanges::is_owed(const Range &range) const {
  return std::ranges::any_of(owed_, [&range](const Owed &each) {
    return each.written.range.begin < range.end && range.begin < each.written.range.end;
  });
}

void PoolChanges::compare_block(std::uint64_t begin, std::vector<Range> &changes) {
  const std::uint64_t size = block_size(begin);
  std::uint8_t *known = known_ + begin;
  if (std::memcmp(memory_ + begin, known, size) == 0) {
    return;
  }
  // The program may be writing other parts of the block, so what counts as changed is what was read once.
  std::array<std::uint8_t, kBlock> now;
  std::memcpy(now.data(), memory_ + begin, size);
  // What lies between two changes may be the card's own result, which the program does not have yet.
  const bool owed = is_owed({.begin = begin - std::min(begin, kNear), .end = begin + size});
  for (std::uint64_t at = 0; at < size; at += kWord) {
    const std::uint64_t bytes = std::min(kWord, size - at);
    if (std::memcmp(now.data() + at, known + at, bytes) != 0) {
      add(changes, begin + at, begin + at + bytes, owed ? 0 : kNear);
      if (owed) {
        keep_for_owed(begin + at);
      }
    }
  }
  std::memcpy(known, now.data(), size);
}

void PoolChanges::keep_for_owed(std::uint64_t at) {
  for (Owed &each : owed_) {
    if (each.written.writes == Writes::Somewhere && at >= each.written.range.begin && at < each.written.range.end) {
      // What was there first is what the batch found.
      each.before.try_emplace(at, word_at(known_ + at));
    }
  }
}

std::uint32_t PoolChanges::word_at(const std::uint8_t *place) {
  std::uint32_t word = 0;
  std::memcpy(&word, place, sizeof(word));
  return word;
}

void PoolChanges::next_picture() {
  std::ranges::fill(looked_at_, 0);
}

std::vector<PoolChanges::Range> PoolChanges::take_changes() {
  std::vector<Range> changes;
  const std::lock_guard lock(mutex_);
  for (std::uint64_t word = first_used_; word <= last_used_ && word < used_.size(); ++word) {
    const std::uint64_t used = std::exchange(used_[word], 0);
    if (used == 0) {
      continue;
    }
    // Forgotten before it is read: a write that comes in between is noted again.
    const std::uint64_t wrote =
        (wrote_[word].load(std::memory_order_relaxed) & used) == 0 ? 0 : wrote_[word].fetch_and(~used);
    const std::uint64_t unsent = used & ~sent_[word];
    for (std::uint64_t left = told_ ? ((wrote | ~looked_at_[word]) & used) | unsent : used; left != 0;
         left &= left - 1) {
      const auto bit = static_cast<std::uint64_t>(std::countr_zero(left));
      const std::uint64_t begin = (word * kBits + bit) * kBlock;
      if ((unsent >> bit & 1U) == 0) {
        compared_ += block_size(begin);
        compare_block(begin, changes);
        continue;
      }
      const std::uint64_t end = std::min(begin + kBlock, size_);
      std::memcpy(known_ + begin, memory_ + begin, end - begin);
      add(changes, begin, end, 0);
    }
    sent_[word] |= used;
    looked_at_[word] |= used;
  }
  first_used_ = used_.size();
  last_used_ = 0;
  return changes;
}

std::vector<PoolChanges::Written> PoolChanges::take_writes() {
  std::vector<Written> joined;
  std::ranges::sort(writes_, [](const Written &a, const Written &b) {
    return a.writes != b.writes ? a.writes < b.writes : a.range.begin < b.range.begin;
  });
  for (const Written &each : writes_) {
    if (!joined.empty() && joined.back().writes == each.writes && each.range.begin <= joined.back().range.end) {
      joined.back().range.end = std::max(joined.back().range.end, each.range.end);
    } else {
      joined.push_back(each);
    }
  }
  writes_.clear();
  const std::lock_guard lock(mutex_);
  for (const Written &each : joined) {
    owed_.push_back({.written = each, .before = {}});
  }
  return joined;
}

void PoolChanges::take_over(std::uint64_t offset, std::span<const std::uint8_t> bytes) {
  std::memcpy(memory_ + offset, bytes.data(), bytes.size());
  std::memcpy(known_ + offset, bytes.data(), bytes.size());
  const std::uint64_t end = offset + bytes.size();
  // Batches already on their way found these bytes there; without this they would look like their own.
  for (Owed &later : owed_) {
    later.before.erase(later.before.lower_bound(offset), later.before.lower_bound(end));
  }
}

void PoolChanges::bring_back(std::span<const std::uint8_t> result) {
  const std::lock_guard lock(mutex_);
  const Owed owed = std::move(owed_.front());
  owed_.pop_front();
  const std::uint64_t begin = owed.written.range.begin;
  if (owed.written.writes == Writes::Whole) {
    take_over(begin, result);
    return;
  }
  const auto differs = [&](std::uint64_t at) {
    if (at + kWord > result.size()) {
      return std::memcmp(result.data() + at, known_ + begin + at, result.size() - at) != 0;
    }
    const auto kept = owed.before.find(begin + at);
    return word_at(result.data() + at) != (kept == owed.before.end() ? word_at(known_ + begin + at) : kept->second);
  };
  for (std::uint64_t block = 0; block < result.size(); block += kBlock) {
    const std::uint64_t end = std::min<std::uint64_t>(block + kBlock, result.size());
    if (std::memcmp(result.data() + block, known_ + begin + block, end - block) == 0 &&
        owed.before.lower_bound(begin + block) == owed.before.lower_bound(begin + end)) {
      continue;
    }
    for (std::uint64_t at = block; at < end;) {
      if (!differs(at)) {
        at += kWord;
        continue;
      }
      const std::uint64_t from = at;
      while (at < end && differs(at)) {
        at += kWord;
      }
      at = std::min(at, end);
      take_over(begin + from, result.subspan(from, at - from));
    }
  }
}

} // namespace switchport::nvn
