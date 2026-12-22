#pragma once

#include <array>
#include <cstdint>

namespace switchport::input {

enum Button : std::uint64_t {
    kA = 1U << 0U,
    kB = 1U << 1U,
    kX = 1U << 2U,
    kY = 1U << 3U,
    kStickL = 1U << 4U,
    kStickR = 1U << 5U,
    kL = 1U << 6U,
    kR = 1U << 7U,
    kZL = 1U << 8U,
    kZR = 1U << 9U,
    kPlus = 1U << 10U,
    kMinus = 1U << 11U,
    kLeft = 1U << 12U,
    kUp = 1U << 13U,
    kRight = 1U << 14U,
    kDown = 1U << 15U,
};

inline constexpr std::size_t kPlayers = 8;
inline constexpr std::int32_t kStickRange = 0x7FFF;

struct Stick {
    std::int32_t x = 0;
    std::int32_t y = 0;
};

/// A console controller as the guest sees it. Y points up.
struct ControllerState {
    bool connected = false;
    std::uint64_t buttons = 0;
    Stick left{};
    Stick right{};
};

using ControllerStates = std::array<ControllerState, kPlayers>;

struct Rumble {
    float low_amplitude = 0;
    float low_frequency = 0;
    float high_amplitude = 0;
    float high_frequency = 0;
};

/// Where the guest's controllers come from and its rumble goes.
class ControllerSource {
public:
    ControllerSource() = default;
    virtual ~ControllerSource() = default;
    ControllerSource(const ControllerSource&) = delete;
    ControllerSource& operator=(const ControllerSource&) = delete;

    /// Called a few hundred times a second from one thread.
    virtual ControllerStates sample() = 0;
    virtual void rumble(std::size_t player, bool right_side, const Rumble& value) = 0;
};

} // namespace switchport::input
