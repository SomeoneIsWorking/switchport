#include "switchport/services/time.h"

#include <array>
#include <chrono>
#include <ctime>

namespace switchport::services {

namespace {

inline constexpr std::array<std::uint64_t, 2> kClockSource = {0x53574954434850, 0x4F5254};
inline constexpr std::size_t kPageBytes = 0x1000;
inline constexpr std::size_t kSteadyContextOffset = 0x00;
inline constexpr std::size_t kLocalContextOffset = 0x38;
inline constexpr std::size_t kNetworkContextOffset = 0x80;
inline constexpr std::size_t kAutomaticCorrectionOffset = 0xC8;
inline constexpr std::size_t kAdjustmentOffset = 0xD0;
inline constexpr std::string_view kLocationName = "UTC";

struct SteadyContext {
    std::uint64_t internal_offset = 0;
    std::array<std::uint64_t, 2> source = kClockSource;
};

struct Adjustment {
    std::uint64_t clock_offset = 0;
    std::int64_t multiplier = 1;
    std::int64_t divisor_log2 = 0;
    ClockContext context;
};

struct CalendarTime {
    std::int16_t year = 0;
    std::int8_t month = 0;
    std::int8_t day = 0;
    std::int8_t hour = 0;
    std::int8_t minute = 0;
    std::int8_t second = 0;
    std::int8_t reserved = 0;
};

struct CalendarInfo {
    std::uint32_t day_of_week = 0;
    std::uint32_t day_of_year = 0;
    std::array<char, 8> zone{};
    std::uint32_t is_daylight_saving = 0;
    std::int32_t offset_seconds = 0;
};

struct ClockSnapshot {
    ClockContext user_context;
    ClockContext network_context;
    std::int64_t user_time = 0;
    std::int64_t network_time = 0;
    CalendarTime user_calendar;
    CalendarTime network_calendar;
    CalendarInfo user_info;
    CalendarInfo network_info;
    SteadyPoint steady;
    std::array<char, 0x24> location{};
    std::uint8_t automatic_correction = 0;
    std::uint8_t type = 0;
    std::uint16_t reserved = 0;
};
static_assert(sizeof(ClockSnapshot) == 0xD0);

/// The guest reads the copy the counter's low bit names, so a change never shows half done.
template <typename Value> void publish(std::uint8_t* page, std::size_t offset, std::size_t padding, const Value& value) {
    auto* counter = reinterpret_cast<std::uint32_t*>(page + offset);
    const std::uint32_t next = *counter + 1;
    std::memcpy(page + offset + sizeof(*counter) + padding + (next & 1U) * sizeof(Value), &value, sizeof(Value));
    std::atomic_ref(*counter).store(next, std::memory_order_release);
}

std::tm local_time(std::int64_t seconds) {
    const auto time = static_cast<std::time_t>(seconds);
    std::tm parts{};
#ifdef _WIN32
    localtime_s(&parts, &time);
#else
    localtime_r(&time, &parts);
#endif
    return parts;
}

CalendarTime calendar_time(const std::tm& parts) {
    return {.year = static_cast<std::int16_t>(parts.tm_year + 1900),
            .month = static_cast<std::int8_t>(parts.tm_mon + 1),
            .day = static_cast<std::int8_t>(parts.tm_mday),
            .hour = static_cast<std::int8_t>(parts.tm_hour),
            .minute = static_cast<std::int8_t>(parts.tm_min),
            .second = static_cast<std::int8_t>(parts.tm_sec)};
}

CalendarInfo calendar_info(const std::tm& parts, std::int64_t seconds) {
    std::tm as_utc = parts;
#ifdef _WIN32
    const std::int64_t offset = _mkgmtime(&as_utc) - seconds;
#else
    const std::int64_t offset = timegm(&as_utc) - seconds;
#endif
    CalendarInfo info{.day_of_week = static_cast<std::uint32_t>(parts.tm_wday),
                      .day_of_year = static_cast<std::uint32_t>(parts.tm_yday),
                      .is_daylight_saving = parts.tm_isdst > 0 ? 1U : 0U,
                      .offset_seconds = static_cast<std::int32_t>(offset)};
    kLocationName.copy(info.zone.data(), info.zone.size() - 1);
    return info;
}

class SystemClock final : public ipc::Service {
public:
    explicit SystemClock(const std::shared_ptr<Clock>& clock) : Service("ISystemClock") {
        on(0, "GetCurrentTime", [clock](ipc::Request& request) {
            request.out(clock->now());
            return kSuccess;
        });
        answer(2, "GetSystemClockContext", clock->context());
        on(4, "GetOperationEventReadableHandle", [](ipc::Request& request) {
            request.copy_handle(std::make_shared<kernel::Event>());
            return kSuccess;
        });
    }
};

class SteadyClock final : public ipc::Service {
public:
    explicit SteadyClock(const std::shared_ptr<Clock>& clock) : Service("ISteadyClock") {
        on(0, "GetCurrentTimePoint", [clock](ipc::Request& request) {
            request.out(clock->steady());
            return kSuccess;
        });
        answer(2, "GetTestOffset", std::int64_t{0});
        answer(101, "IsRtcResetDetected", std::uint8_t{0});
        answer(102, "GetSetupResultValue", std::uint32_t{0});
        answer(200, "GetInternalOffset", std::int64_t{0});
    }
};

class TimeZones final : public ipc::Service {
public:
    TimeZones() : Service("ITimeZoneService") {
        std::array<char, 0x24> name{};
        kLocationName.copy(name.data(), name.size() - 1);
        const auto to_calendar = [](ipc::Request& request) {
            const auto seconds = request.in<std::int64_t>();
            const std::tm parts = local_time(seconds);
            request.out(calendar_time(parts));
            request.out(calendar_info(parts, seconds));
            return kSuccess;
        };
        const auto to_posix = [](ipc::Request& request) {
            const auto calendar = request.in<CalendarTime>();
            std::tm parts{};
            parts.tm_year = calendar.year - 1900;
            parts.tm_mon = calendar.month - 1;
            parts.tm_mday = calendar.day;
            parts.tm_hour = calendar.hour;
            parts.tm_min = calendar.minute;
            parts.tm_sec = calendar.second;
            parts.tm_isdst = -1;
            request.write_output(0, static_cast<std::int64_t>(std::mktime(&parts)));
            request.out(std::uint32_t{1});
            return kSuccess;
        };
        answer(0, "GetDeviceLocationName", name);
        answer(2, "GetTotalLocationNameCount", std::uint32_t{1});
        // The rule's content is never read by the guest itself: it hands it back to this service.
        accept(4, "LoadTimeZoneRule");
        on(100, "ToCalendarTime", to_calendar);
        on(101, "ToCalendarTimeWithMyRule", to_calendar);
        on(201, "ToPosixTime", to_posix);
        on(202, "ToPosixTimeWithMyRule", to_posix);
    }
};

class Time final : public ipc::Service {
public:
    explicit Time(const std::shared_ptr<Clock>& clock) : Service("time:u") {
        const auto system_clock = [clock] { return std::make_shared<SystemClock>(clock); };
        open(0, "GetStandardUserSystemClock", system_clock);
        open(1, "GetStandardNetworkSystemClock", system_clock);
        open(2, "GetStandardSteadyClock", [clock] { return std::make_shared<SteadyClock>(clock); });
        open(3, "GetTimeZoneService", [] { return std::make_shared<TimeZones>(); });
        open(4, "GetStandardLocalSystemClock", system_clock);
        open(5, "GetEphemeralNetworkSystemClock", system_clock);
        on(20, "GetSharedMemoryNativeHandle", [clock](ipc::Request& request) {
            request.copy_handle(clock->page());
            return kSuccess;
        });
        answer(100, "IsStandardUserSystemClockAutomaticCorrectionEnabled", std::uint8_t{0});
        answer(200, "IsStandardNetworkSystemClockAccuracySufficient", std::uint8_t{0});
        on(300, "CalculateMonotonicSystemClockBaseTimePoint", [clock](ipc::Request& request) {
            const auto context = request.in<ClockContext>();
            const auto uptime = static_cast<std::int64_t>(cpu::system_tick() / cpu::kTicksPerSecond);
            request.out(context.offset + clock->steady().seconds - uptime);
            return kSuccess;
        });
        on(400, "GetClockSnapshot", [clock](ipc::Request& request) {
            write_snapshot(*clock, request, clock->context(), clock->context());
            return kSuccess;
        });
        on(401, "GetClockSnapshotFromSystemClockContext", [clock](ipc::Request& request) {
            (void)request.in<std::uint8_t>();
            const auto user = request.in<ClockContext>();
            const auto network = request.in<ClockContext>();
            write_snapshot(*clock, request, user, network);
            return kSuccess;
        });
        const auto difference = [](ipc::Request& request) {
            constexpr std::int64_t kNanoseconds = 1'000'000'000;
            ClockSnapshot from;
            ClockSnapshot to;
            std::memcpy(&from, request.input(0).data(), std::min(request.input(0).size(), sizeof(from)));
            std::memcpy(&to, request.input(1).data(), std::min(request.input(1).size(), sizeof(to)));
            request.out((to.user_time - from.user_time) * kNanoseconds);
            return kSuccess;
        };
        on(500, "CalculateStandardUserSystemClockDifferenceByUser", difference);
        on(501, "CalculateSpanBetween", difference);
    }

private:
    static void write_snapshot(const Clock& clock, ipc::Request& request, const ClockContext& user, const ClockContext& network) {
        const SteadyPoint steady = clock.steady();
        ClockSnapshot snapshot;
        snapshot.user_context = user;
        snapshot.network_context = network;
        snapshot.user_time = user.offset + steady.seconds;
        snapshot.network_time = network.offset + steady.seconds;
        snapshot.steady = steady;
        const std::tm user_parts = local_time(snapshot.user_time);
        const std::tm network_parts = local_time(snapshot.network_time);
        snapshot.user_calendar = calendar_time(user_parts);
        snapshot.network_calendar = calendar_time(network_parts);
        snapshot.user_info = calendar_info(user_parts, snapshot.user_time);
        snapshot.network_info = calendar_info(network_parts, snapshot.network_time);
        kLocationName.copy(snapshot.location.data(), snapshot.location.size() - 1);
        request.write_output(0, snapshot);
    }
};

} // namespace

Clock::Clock() : page_(std::make_shared<kernel::SharedMemory>(kPageBytes)) {
    const auto host_now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    context_ = {.offset = host_now - steady().seconds, .point = {.seconds = 0, .source = kClockSource}};
    std::uint8_t* page = page_->data();
    publish(page, kSteadyContextOffset, 4, SteadyContext{});
    publish(page, kLocalContextOffset, 4, context_);
    publish(page, kNetworkContextOffset, 4, context_);
    publish(page, kAutomaticCorrectionOffset, 0, std::uint8_t{0});
    publish(page, kAdjustmentOffset, 4, Adjustment{.context = {.offset = 0, .point = {.seconds = 0, .source = kClockSource}}});
}

SteadyPoint Clock::steady() const {
    return {.seconds = static_cast<std::int64_t>(cpu::system_tick() / cpu::kTicksPerSecond), .source = kClockSource};
}

std::int64_t Clock::now() const {
    return context_.offset + steady().seconds;
}

std::shared_ptr<ipc::Service> create_time(std::shared_ptr<Clock> clock) {
    return std::make_shared<Time>(clock);
}

} // namespace switchport::services
