#include "switchport/memory/address_space.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <stdexcept>

namespace switchport::memory {

namespace {

inline constexpr std::uint64_t kAddressSpaceBase = 0x0080000000;
inline constexpr std::uint64_t kAddressSpaceEnd = std::uint64_t{1} << 39;

inline constexpr std::uint64_t kCodeBase = 0x0080000000;
inline constexpr std::uint64_t kCodeSize = 0x0080000000;
inline constexpr std::uint64_t kAliasBase = 0x1000000000;
inline constexpr std::uint64_t kAliasSize = 0x1000000000;
inline constexpr std::uint64_t kHeapBase = 0x2000000000;
inline constexpr std::uint64_t kHeapSize = 0x0200000000;
inline constexpr std::uint64_t kStackBase = 0x3000000000;
inline constexpr std::uint64_t kStackSize = 0x0080000000;
inline constexpr std::uint64_t kThreadLocalBase = 0x3100000000;
inline constexpr std::uint64_t kThreadLocalSize = 0x0010000000;
/// What a region's start is a multiple of when it has to move.
inline constexpr std::uint64_t kRegionAlignment = 0x0010000000;

/// The alias region is halved where the host system leaves too few addresses for all of it.
std::uint64_t alias_size(const std::vector<host::Reservation> &pieces) {
  std::uint64_t most = 0;
  for (const host::Reservation &piece : pieces) {
    most = std::max(most, piece.size);
  }
  return most > kAliasSize ? kAliasSize : kAliasSize / 2;
}

} // namespace

AddressSpace::AddressSpace()
    : reserved_(host::reserve(kAddressSpaceBase, kAddressSpaceEnd - kAddressSpaceBase)),
      whole_{kAddressSpaceBase, kAddressSpaceEnd - kAddressSpaceBase},
      code_(room({.base = kCodeBase, .size = kCodeSize})),
      alias_(room({.base = std::max(kAliasBase, code_.end()), .size = alias_size(reserved_)})),
      heap_(room({.base = std::max(kHeapBase, alias_.end()), .size = kHeapSize})),
      stack_(room({.base = std::max(kStackBase, heap_.end()), .size = kStackSize})),
      thread_local_(room({.base = std::max(kThreadLocalBase, stack_.end()), .size = kThreadLocalSize})) {
  blocks_[0] = {.kind = Kind::Inaccessible};
  for (const host::Reservation &piece : reserved_) {
    blocks_[piece.base] = {};
    blocks_[piece.base + piece.size] = {.kind = Kind::Inaccessible};
  }
}

AddressSpace::~AddressSpace() {
  for (const host::Reservation &piece : reserved_) {
    host::unreserve(piece.base, piece.size);
  }
}

Range AddressSpace::room(Range wanted) const {
  for (const host::Reservation &piece : reserved_) {
    std::uint64_t base = wanted.base;
    if (base < piece.base) {
      base = (piece.base + kRegionAlignment - 1) / kRegionAlignment * kRegionAlignment;
    }
    if (Range{.base = piece.base, .size = piece.size}.contains(base, wanted.size)) {
      return {.base = base, .size = wanted.size};
    }
  }
  throw std::runtime_error(std::format("no room for {:#x} bytes of the console's memory", wanted.size));
}

void AddressSpace::split(std::uint64_t address) {
  auto after = blocks_.upper_bound(address);
  const auto holder = std::prev(after);
  if (holder->first != address) {
    blocks_.emplace_hint(after, address, holder->second);
  }
}

void AddressSpace::merge(std::uint64_t base, std::uint64_t end) {
  auto it = blocks_.find(base);
  if (it != blocks_.begin()) {
    --it;
  }
  while (it != blocks_.end() && it->first <= end) {
    auto next = std::next(it);
    if (next == blocks_.end()) {
      break;
    }
    if (next->second == it->second) {
      blocks_.erase(next);
    } else {
      it = next;
    }
  }
}

template <typename Change> void AddressSpace::change(std::uint64_t base, std::uint64_t size, Change &&apply) {
  split(base);
  split(base + size);
  for (auto it = blocks_.find(base); it->first < base + size; ++it) {
    const std::uint64_t block_size = std::next(it)->first - it->first;
    committed_ -= it->second.committed() ? block_size : 0;
    apply(it->first, block_size, it->second);
    committed_ += it->second.committed() ? block_size : 0;
  }
  merge(base, base + size);
}

void AddressSpace::commit(std::uint64_t base, std::uint64_t size, Kind kind, std::uint32_t permission) {
  const std::lock_guard lock(mutex_);
  change(base, size, [&](std::uint64_t block, std::uint64_t length, State &state) {
    if (state.kind == Kind::Free) {
      host::commit(block, length);
    }
    host::protect(block, length, (permission & kRead) != 0, (permission & kWrite) != 0);
    state = {.kind = kind, .permission = permission};
  });
}

void AddressSpace::release(std::uint64_t base, std::uint64_t size) {
  const std::lock_guard lock(mutex_);
  change(base, size, [](std::uint64_t block, std::uint64_t length, State &state) {
    if (state.kind != Kind::Free) {
      host::decommit(block, length);
    }
    state = {};
  });
}

void AddressSpace::protect(std::uint64_t base, std::uint64_t size, std::uint32_t permission) {
  const std::lock_guard lock(mutex_);
  change(base, size, [&](std::uint64_t block, std::uint64_t length, State &state) {
    host::protect(block, length, (permission & kRead) != 0, (permission & kWrite) != 0);
    state.permission = permission;
  });
}

void AddressSpace::set_kind(std::uint64_t base, std::uint64_t size, Kind kind, std::uint32_t permission) {
  const std::lock_guard lock(mutex_);
  change(base, size, [&](std::uint64_t block, std::uint64_t length, State &state) {
    host::protect(block, length, (permission & kRead) != 0, (permission & kWrite) != 0);
    state.kind = kind;
    state.permission = permission;
  });
}

void AddressSpace::set_attribute(std::uint64_t base, std::uint64_t size, std::uint32_t mask, std::uint32_t value) {
  const std::lock_guard lock(mutex_);
  change(base, size, [&](std::uint64_t, std::uint64_t, State &state) {
    state.attribute = (state.attribute & ~mask) | value;
  });
}

void AddressSpace::move(std::uint64_t destination, std::uint64_t source, std::uint64_t size, Kind kind) {
  const std::lock_guard lock(mutex_);
  change(source, size, [&](std::uint64_t block, std::uint64_t length, State &state) {
    host::move(destination + (block - source), block, length);
    state.permission = kNone;
    state.attribute |= kAttributeLocked;
  });
  change(destination, size, [&](std::uint64_t, std::uint64_t, State &state) {
    state = {.kind = kind, .permission = kRead | kWrite};
  });
}

void AddressSpace::move_back(std::uint64_t destination, std::uint64_t source, std::uint64_t size) {
  const std::lock_guard lock(mutex_);
  host::move(source, destination, size);
  change(destination, size, [](std::uint64_t, std::uint64_t, State &state) {
    state = {};
  });
  change(source, size, [](std::uint64_t, std::uint64_t, State &state) {
    state.permission = kRead | kWrite;
    state.attribute &= ~kAttributeLocked;
  });
}

Block AddressSpace::query(std::uint64_t address) const {
  const std::lock_guard lock(mutex_);
  if (address >= kAddressSpaceEnd) {
    return {.base = kAddressSpaceEnd, .size = 0 - kAddressSpaceEnd, .kind = Kind::Inaccessible};
  }
  const auto next = blocks_.upper_bound(address);
  const auto holder = std::prev(next);
  return {.base = holder->first,
          .size = next->first - holder->first,
          .kind = holder->second.kind,
          .permission = holder->second.permission,
          .attribute = holder->second.attribute};
}

bool AddressSpace::is_free(std::uint64_t base, std::uint64_t size) const {
  const Block block = query(base);
  return block.kind == Kind::Free && block.base + block.size >= base + size;
}

std::uint64_t AddressSpace::committed_bytes() const {
  const std::lock_guard lock(mutex_);
  return committed_;
}

bool AddressSpace::try_read(std::uint64_t address, void *destination, std::size_t size) const {
  std::uint64_t cursor = address;
  while (cursor < address + size) {
    const Block block = query(cursor);
    if ((block.permission & kRead) == 0) {
      return false;
    }
    cursor = block.base + block.size;
  }
  std::memcpy(destination, reinterpret_cast<const void *>(address), size); // NOLINT(performance-no-int-to-ptr)
  return true;
}

} // namespace switchport::memory
