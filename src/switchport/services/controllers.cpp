#include "switchport/services/controllers.h"

#include <array>

namespace switchport::services {

namespace {

inline constexpr std::size_t kPageBytes = 0x40000;
inline constexpr std::chrono::milliseconds kSamplePeriod{4};

inline constexpr std::size_t kDebugPad = 0x0;
inline constexpr std::size_t kTouchScreen = 0x400;
inline constexpr std::size_t kMouse = 0x3400;
inline constexpr std::size_t kKeyboard = 0x3800;
inline constexpr std::size_t kPads = 0x9A00;
inline constexpr std::size_t kPadStride = 0x5000;
inline constexpr std::size_t kPadCount = 10;

inline constexpr std::size_t kPadStates = 0x28;
inline constexpr std::size_t kPadStateRing = 0x350;
inline constexpr std::size_t kPadStateRings = 7;
inline constexpr std::size_t kFullKeyRing = 0;
inline constexpr std::size_t kSystemRing = 6;
inline constexpr std::size_t kSixAxisRing = 0x708;
inline constexpr std::size_t kSixAxisRings = 6;
inline constexpr std::size_t kPadDevice = kPadStates + kPadStateRings * kPadStateRing + kSixAxisRings * kSixAxisRing;

enum Style : std::uint32_t { kFullKey = 1 };
enum Attribute : std::uint32_t { kConnected = 1, kWired = 2 };
enum SystemProperty : std::uint64_t { kSupportsAbxy = 1U << 13U, kSupportsPlus = 1U << 14U, kSupportsMinus = 1U << 15U };

inline constexpr std::uint64_t kRingEntries = 17;

struct RingHeader {
    std::uint64_t reserved = 0;
    std::uint64_t capacity = kRingEntries;
    std::uint64_t newest = 0;
    std::uint64_t count = 0;
};

struct PadState {
    std::uint64_t sample = 0;
    std::uint64_t buttons = 0;
    input::Stick left;
    input::Stick right;
    std::uint32_t attributes = 0;
    std::uint32_t reserved = 0;
};
static_assert(sizeof(RingHeader) + kRingEntries * (sizeof(PadState) + 8) == kPadStateRing);

struct PadHead {
    std::uint32_t styles = 0;
    std::uint32_t joy_assignment = 0;
    std::uint32_t color_state = 0;
    std::uint32_t body_color = 0xFF2D2D2D;
    std::uint32_t button_color = 0xFFE6E6E6;
};

void push(std::uint8_t* ring, const PadState& state) {
    auto* header = reinterpret_cast<RingHeader*>(ring);
    const std::uint64_t next = (header->newest + 1) % kRingEntries;
    std::uint8_t* entry = ring + sizeof(RingHeader) + next * (sizeof(PadState) + sizeof(std::uint64_t));
    std::atomic_ref(*reinterpret_cast<std::uint64_t*>(entry)).store(state.sample, std::memory_order_release);
    std::memcpy(entry + sizeof(std::uint64_t), &state, sizeof(state));
    std::atomic_ref(header->newest).store(next, std::memory_order_release);
    if (header->count < kRingEntries - 1) {
        std::atomic_ref(header->count).fetch_add(1, std::memory_order_release);
    }
}

std::uint64_t with_stick_directions(const input::ControllerState& state) {
    constexpr std::int32_t kThreshold = input::kStickRange / 2;
    const auto directions = [](const input::Stick& stick, unsigned shift) {
        std::uint64_t bits = 0;
        bits |= stick.x < -kThreshold ? 1U << shift : 0;
        bits |= stick.y > kThreshold ? 2U << shift : 0;
        bits |= stick.x > kThreshold ? 4U << shift : 0;
        bits |= stick.y < -kThreshold ? 8U << shift : 0;
        return bits;
    };
    return state.buttons | directions(state.left, 16) | directions(state.right, 20);
}

/// Names one vibration motor or motion sensor of one controller.
struct DeviceHandle {
    std::uint8_t style = 0;
    std::uint8_t player = 0;
    std::uint8_t position = 0;
    std::uint8_t reserved = 0;
};

class AppletResource final : public ipc::Service {
public:
    explicit AppletResource(const std::shared_ptr<ControllerPanel>& panel) : Service("IAppletResource") {
        on(0, "GetSharedMemoryHandle", [panel](ipc::Request& request) {
            request.copy_handle(panel->page());
            panel->begin_updates();
            return kSuccess;
        });
    }
};

class ActiveMotors final : public ipc::Service {
public:
    ActiveMotors() : Service("IActiveVibrationDeviceList") {
        accept(0, "ActivateVibrationDevice");
    }
};

class Controllers final : public ipc::Service {
public:
    explicit Controllers(const std::shared_ptr<ControllerPanel>& panel) : Service("hid") {
        open(0, "CreateAppletResource", [panel] { return std::make_shared<AppletResource>(panel); });
        accept(1, "ActivateDebugPad");
        accept(11, "ActivateTouchScreen");
        accept(21, "ActivateMouse");
        accept(31, "ActivateKeyboard");
        accept(91, "ActivateGesture");
        add_motion_sensors();
        add_pads();
        add_motors(panel);
    }

private:
    void add_motion_sensors() {
        accept(66, "StartSixAxisSensor");
        accept(67, "StopSixAxisSensor");
        answer(68, "IsSixAxisSensorFusionEnabled", std::uint8_t{0});
        accept(69, "EnableSixAxisSensorFusion");
        accept(70, "SetSixAxisSensorFusionParameters");
        accept(72, "ResetSixAxisSensorFusionParameters");
        accept(79, "SetGyroscopeZeroDriftMode");
        answer(80, "GetGyroscopeZeroDriftMode", std::uint32_t{1});
        accept(81, "ResetGyroscopeZeroDriftMode");
        answer(82, "IsSixAxisSensorAtRest", std::uint8_t{1});
        answer(83, "IsFirmwareUpdateAvailableForSixAxisSensor", std::uint8_t{0});
        accept(300, "ActivateConsoleSixAxisSensor");
        accept(301, "StartConsoleSixAxisSensor");
        accept(302, "StopConsoleSixAxisSensor");
    }

    void add_pads() {
        on(100, "SetSupportedNpadStyleSet", [this](ipc::Request& request) {
            styles_ = request.in<std::uint32_t>();
            return kSuccess;
        });
        on(101, "GetSupportedNpadStyleSet", [this](ipc::Request& request) {
            request.out(styles_);
            return kSuccess;
        });
        accept(102, "SetSupportedNpadIdType");
        accept(103, "ActivateNpad");
        accept(104, "DeactivateNpad");
        on(106, "AcquireNpadStyleSetUpdateEventHandle", [](ipc::Request& request) {
            auto event = std::make_shared<kernel::Event>();
            request.process.scheduler().signal(*event);
            request.copy_handle(std::move(event));
            return kSuccess;
        });
        accept(107, "DisconnectNpad");
        on(108, "GetPlayerLedPattern", [](ipc::Request& request) {
            static constexpr std::array<std::uint64_t, 8> kPatterns = {1, 3, 7, 15, 9, 5, 13, 6};
            const auto player = request.in<std::uint32_t>();
            request.out(player < kPatterns.size() ? kPatterns[player] : std::uint64_t{0});
            return kSuccess;
        });
        accept(109, "ActivateNpadWithRevision");
        on(120, "SetNpadJoyHoldType", [this](ipc::Request& request) {
            (void)request.in<std::uint64_t>();
            hold_ = request.in<std::uint64_t>();
            return kSuccess;
        });
        on(121, "GetNpadJoyHoldType", [this](ipc::Request& request) {
            request.out(hold_);
            return kSuccess;
        });
        accept(122, "SetNpadJoyAssignmentModeSingleByDefault");
        accept(123, "SetNpadJoyAssignmentModeSingle");
        accept(124, "SetNpadJoyAssignmentModeDual");
        accept(125, "MergeSingleJoyAsDualJoy");
        accept(126, "StartLrAssignmentMode");
        accept(127, "StopLrAssignmentMode");
        accept(128, "SetNpadHandheldActivationMode");
        answer(129, "GetNpadHandheldActivationMode", std::uint64_t{0});
        accept(130, "SwapNpadAssignment");
        answer(131, "IsUnintendedHomeButtonInputProtectionEnabled", std::uint8_t{0});
        accept(132, "EnableUnintendedHomeButtonInputProtection");
        answer(133, "SetNpadJoyAssignmentModeSingleWithDestination", std::uint8_t{0}, std::uint32_t{0});
        accept(134, "SetNpadAnalogStickUseCenterClamp");
        accept(1000, "SetNpadCommunicationMode");
        answer(1001, "GetNpadCommunicationMode", std::uint64_t{0});
        accept(1002, "SetTouchScreenConfiguration");
    }

    void add_motors(const std::shared_ptr<ControllerPanel>& panel) {
        on(200, "GetVibrationDeviceInfo", [](ipc::Request& request) {
            enum Kind : std::uint32_t { kLinearResonant = 1 };
            const auto device = request.in<DeviceHandle>();
            request.out(kLinearResonant);
            request.out(std::uint32_t{device.position} + 1);
            return kSuccess;
        });
        on(201, "SendVibrationValue", [panel](ipc::Request& request) {
            const auto device = request.in<DeviceHandle>();
            panel->source().rumble(device.player, device.position != 0, request.in<input::Rumble>());
            return kSuccess;
        });
        answer(202, "GetActualVibrationValue", input::Rumble{});
        open(203, "CreateActiveVibrationDeviceList", [] { return std::make_shared<ActiveMotors>(); });
        accept(204, "PermitVibration");
        answer(205, "IsVibrationPermitted", std::uint8_t{1});
        on(206, "SendVibrationValues", [panel](ipc::Request& request) {
            const auto devices = request.input(0);
            const auto values = request.input(1);
            for (std::size_t index = 0; (index + 1) * sizeof(DeviceHandle) <= devices.size() && (index + 1) * sizeof(input::Rumble) <= values.size();
                 ++index) {
                DeviceHandle device;
                input::Rumble value;
                std::memcpy(&device, devices.data() + index * sizeof(device), sizeof(device));
                std::memcpy(&value, values.data() + index * sizeof(value), sizeof(value));
                panel->source().rumble(device.player, device.position != 0, value);
            }
            return kSuccess;
        });
        accept(209, "BeginPermitVibrationSession");
        accept(210, "EndPermitVibrationSession");
        answer(211, "IsVibrationDeviceMounted", std::uint8_t{1});
    }

    std::uint32_t styles_ = kFullKey;
    std::uint64_t hold_ = 0;
};

} // namespace

ControllerPanel::ControllerPanel(input::ControllerSource& source)
    : source_(source), page_(std::make_shared<kernel::SharedMemory>(kPageBytes)) {
    std::uint8_t* page = page_->data();
    const auto empty_ring = [page](std::size_t offset) {
        const RingHeader header;
        std::memcpy(page + offset, &header, sizeof(header));
    };
    for (const std::size_t offset : {kDebugPad, kTouchScreen, kMouse, kKeyboard}) {
        empty_ring(offset);
    }
    for (std::size_t pad = 0; pad < kPadCount; ++pad) {
        const std::size_t base = kPads + pad * kPadStride + kPadStates;
        for (std::size_t ring = 0; ring < kPadStateRings; ++ring) {
            empty_ring(base + ring * kPadStateRing);
        }
        for (std::size_t ring = 0; ring < kSixAxisRings; ++ring) {
            empty_ring(base + kPadStateRings * kPadStateRing + ring * kSixAxisRing);
        }
    }
}

void ControllerPanel::begin_updates() {
    const std::lock_guard lock(mutex_);
    if (ticker_ == nullptr) {
        ticker_ = std::make_unique<Ticker>(kSamplePeriod, [this] { update(); });
    }
}

void ControllerPanel::update() {
    const input::ControllerStates states = source_.sample();
    ++sample_;
    for (std::size_t player = 0; player < states.size(); ++player) {
        const input::ControllerState& state = states[player];
        std::uint8_t* pad = page_->data() + kPads + player * kPadStride;
        const PadHead head{.styles = state.connected ? kFullKey : 0U};
        std::memcpy(pad, &head, sizeof(head));
        const std::uint32_t device = state.connected ? kFullKey : 0U;
        std::memcpy(pad + kPadDevice, &device, sizeof(device));
        const std::uint64_t properties = state.connected ? kSupportsAbxy | kSupportsPlus | kSupportsMinus : 0U;
        std::memcpy(pad + kPadDevice + 8, &properties, sizeof(properties));
        const PadState entry{.sample = sample_,
                             .buttons = with_stick_directions(state),
                             .left = state.left,
                             .right = state.right,
                             .attributes = state.connected ? kConnected | kWired : 0U};
        push(pad + kPadStates + kFullKeyRing * kPadStateRing, entry);
        push(pad + kPadStates + kSystemRing * kPadStateRing, entry);
    }
}

std::shared_ptr<ipc::Service> create_controllers(std::shared_ptr<ControllerPanel> panel) {
    return std::make_shared<Controllers>(panel);
}

} // namespace switchport::services
