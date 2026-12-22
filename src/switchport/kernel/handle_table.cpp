#include "switchport/kernel/objects.h"

namespace switchport::kernel {

namespace {
inline constexpr std::uint32_t kIndexBits = 15;
inline constexpr std::uint32_t kIndexMask = (1U << kIndexBits) - 1;
inline constexpr std::uint16_t kGenerationMask = 0x7FFF;
} // namespace

Handle HandleTable::add(std::shared_ptr<Object> object) {
    std::uint32_t index = 0;
    if (free_.empty()) {
        index = static_cast<std::uint32_t>(slots_.size());
        slots_.emplace_back();
    } else {
        index = free_.back();
        free_.pop_back();
    }
    Slot& slot = slots_[index];
    slot.object = std::move(object);
    return static_cast<Handle>(slot.generation) << kIndexBits | index;
}

bool HandleTable::close(Handle handle) {
    if (!find(handle)) {
        return false;
    }
    Slot& slot = slots_[handle & kIndexMask];
    slot.object.reset();
    slot.generation = static_cast<std::uint16_t>(slot.generation % kGenerationMask + 1);
    free_.push_back(handle & kIndexMask);
    return true;
}

std::shared_ptr<Object> HandleTable::find(Handle handle) const {
    const std::uint32_t index = handle & kIndexMask;
    if (index >= slots_.size() || slots_[index].generation != handle >> kIndexBits) {
        return nullptr;
    }
    return slots_[index].object;
}

std::size_t HandleTable::count() const {
    return slots_.size() - free_.size();
}

} // namespace switchport::kernel
