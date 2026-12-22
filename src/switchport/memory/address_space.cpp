#include "switchport/memory/address_space.h"

#include "switchport/memory/host_pages.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <stdexcept>

namespace switchport::memory {

namespace {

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

} // namespace

AddressSpace::AddressSpace() {
    blocks_[0] = {};
    blocks_[kAddressSpaceEnd] = {.kind = Kind::Inaccessible};
    reserve(code_, kCodeBase, kCodeSize);
    reserve(alias_, kAliasBase, kAliasSize);
    reserve(heap_, kHeapBase, kHeapSize);
    reserve(stack_, kStackBase, kStackSize);
    reserve(thread_local_, kThreadLocalBase, kThreadLocalSize);
}

AddressSpace::~AddressSpace() {
    for (const Range& range : {code_, alias_, heap_, stack_, thread_local_}) {
        host::unreserve(range.base, range.size);
    }
}

void AddressSpace::reserve(Range& range, std::uint64_t base, std::uint64_t size) {
    host::reserve(base, size);
    range = {.base = base, .size = size};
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

template <typename Change> void AddressSpace::change(std::uint64_t base, std::uint64_t size, Change&& apply) {
    split(base);
    split(base + size);
    for (auto it = blocks_.find(base); it->first < base + size; ++it) {
        const std::uint64_t block_size = std::next(it)->first - it->first;
        apply(it->first, block_size, it->second);
    }
    merge(base, base + size);
}

void AddressSpace::commit(std::uint64_t base, std::uint64_t size, Kind kind, std::uint32_t permission) {
    const std::lock_guard lock(mutex_);
    change(base, size, [&](std::uint64_t block, std::uint64_t length, State& state) {
        if (state.kind == Kind::Free) {
            host::commit(block, length);
        }
        host::protect(block, length, (permission & kRead) != 0, (permission & kWrite) != 0);
        state = {.kind = kind, .permission = permission};
    });
}

void AddressSpace::release(std::uint64_t base, std::uint64_t size) {
    const std::lock_guard lock(mutex_);
    change(base, size, [](std::uint64_t block, std::uint64_t length, State& state) {
        if (state.kind != Kind::Free) {
            host::decommit(block, length);
        }
        state = {};
    });
}

void AddressSpace::protect(std::uint64_t base, std::uint64_t size, std::uint32_t permission) {
    const std::lock_guard lock(mutex_);
    change(base, size, [&](std::uint64_t block, std::uint64_t length, State& state) {
        host::protect(block, length, (permission & kRead) != 0, (permission & kWrite) != 0);
        state.permission = permission;
    });
}

void AddressSpace::set_kind(std::uint64_t base, std::uint64_t size, Kind kind, std::uint32_t permission) {
    const std::lock_guard lock(mutex_);
    change(base, size, [&](std::uint64_t block, std::uint64_t length, State& state) {
        host::protect(block, length, (permission & kRead) != 0, (permission & kWrite) != 0);
        state.kind = kind;
        state.permission = permission;
    });
}

void AddressSpace::set_attribute(std::uint64_t base, std::uint64_t size, std::uint32_t mask, std::uint32_t value) {
    const std::lock_guard lock(mutex_);
    change(base, size, [&](std::uint64_t, std::uint64_t, State& state) { state.attribute = (state.attribute & ~mask) | value; });
}

void AddressSpace::move(std::uint64_t destination, std::uint64_t source, std::uint64_t size, Kind kind) {
    const std::lock_guard lock(mutex_);
    change(source, size, [&](std::uint64_t block, std::uint64_t length, State& state) {
        host::move(destination + (block - source), block, length);
        state.permission = kNone;
        state.attribute |= kAttributeLocked;
    });
    change(destination, size, [&](std::uint64_t, std::uint64_t, State& state) { state = {.kind = kind, .permission = kRead | kWrite}; });
}

void AddressSpace::move_back(std::uint64_t destination, std::uint64_t source, std::uint64_t size) {
    const std::lock_guard lock(mutex_);
    host::move(source, destination, size);
    change(destination, size, [](std::uint64_t, std::uint64_t, State& state) { state = {}; });
    change(source, size, [](std::uint64_t, std::uint64_t, State& state) {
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
    std::uint64_t total = 0;
    for (auto it = blocks_.begin(); std::next(it) != blocks_.end(); ++it) {
        if (it->second.kind != Kind::Free && (it->second.attribute & kAttributeLocked) == 0) {
            total += std::next(it)->first - it->first;
        }
    }
    return total;
}

bool AddressSpace::try_read(std::uint64_t address, void* destination, std::size_t size) const {
    std::uint64_t cursor = address;
    while (cursor < address + size) {
        const Block block = query(cursor);
        if ((block.permission & kRead) == 0) {
            return false;
        }
        cursor = block.base + block.size;
    }
    std::memcpy(destination, reinterpret_cast<const void*>(address), size); // NOLINT(performance-no-int-to-ptr)
    return true;
}

} // namespace switchport::memory
