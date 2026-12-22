#pragma once

#include <cstdint>

namespace switchport {

/// A Horizon result code: module in the low 9 bits, description above. Zero is success.
struct Result {
    std::uint32_t value = 0;

    constexpr Result() = default;
    constexpr explicit Result(std::uint32_t raw) : value(raw) {}
    constexpr Result(std::uint32_t module, std::uint32_t description) : value(module | description << 9U) {}

    [[nodiscard]] constexpr bool ok() const {
        return value == 0;
    }
    constexpr bool operator==(const Result&) const = default;
};

inline constexpr Result kSuccess{};

namespace kernel::result {
inline constexpr Result kInvalidSize{1, 101};
inline constexpr Result kInvalidAddress{1, 102};
inline constexpr Result kOutOfMemory{1, 104};
inline constexpr Result kInvalidCurrentMemory{1, 106};
inline constexpr Result kInvalidMemoryRegion{1, 110};
inline constexpr Result kInvalidPriority{1, 112};
inline constexpr Result kInvalidCore{1, 113};
inline constexpr Result kInvalidHandle{1, 114};
inline constexpr Result kInvalidCombination{1, 116};
inline constexpr Result kTimedOut{1, 117};
inline constexpr Result kCancelled{1, 118};
inline constexpr Result kOutOfRange{1, 119};
inline constexpr Result kInvalidEnumValue{1, 120};
inline constexpr Result kNotFound{1, 121};
inline constexpr Result kSessionClosed{1, 123};
inline constexpr Result kInvalidState{1, 125};
} // namespace kernel::result

} // namespace switchport
