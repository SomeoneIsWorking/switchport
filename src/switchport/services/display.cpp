#include "switchport/services/display.h"

#include "switchport/services/ticker.h"

#include <lucent/log.h>

namespace switchport::services {

namespace {

inline constexpr std::uint64_t kDisplayId = 1;
inline constexpr std::uint64_t kLayerId = 1;
inline constexpr std::chrono::nanoseconds kRefreshPeriod{16'666'667};

/// A flattened reference to the layer's buffer queue, as the native window code expects it.
struct WindowParcel {
    std::uint32_t payload_size = 0x28;
    std::uint32_t payload_offset = 0x10;
    std::uint32_t objects_size = 4;
    std::uint32_t objects_offset = 0x38;
    std::uint32_t type = 2;
    std::uint32_t flags = 0;
    std::uint64_t binder = 1;
    std::uint64_t cookie = 0;
    std::array<char, 8> service = {'d', 'i', 's', 'p', 'd', 'r', 'v'};
    std::uint64_t reserved = 0;
    std::uint32_t object = 0;
    std::uint32_t padding = 0;
};
static_assert(sizeof(WindowParcel) == 0x40);

class BufferQueues final : public ipc::Service {
public:
    BufferQueues(std::uint32_t width, std::uint32_t height) : Service("IHOSBinderDriver") {
        const auto transact = [width, height](ipc::Request& request) {
            enum Code : std::uint32_t { kQuery = 9, kConnect = 10, kDisconnect = 11, kSetPreallocatedBuffer = 14 };
            (void)request.in<std::uint32_t>();
            const auto code = request.in<std::uint32_t>();
            struct Reply {
                std::array<std::uint32_t, 4> header{};
                std::array<std::uint32_t, 5> values{};
            } reply;
            switch (code) {
            case kConnect:
                reply.header = {20, 16, 0, 36};
                reply.values = {width, height, 0, 0, 0};
                break;
            case kQuery:
                reply.header = {8, 16, 0, 24};
                break;
            case kDisconnect:
            case kSetPreallocatedBuffer:
                reply.header = {4, 16, 0, 20};
                break;
            default:
                lucent::error("services", "buffer queue call {} reached the display service", code);
                break;
            }
            request.write_output(0, reply);
            return kSuccess;
        };
        on(0, "TransactParcel", transact);
        accept(1, "AdjustRefcount");
        on(2, "GetNativeHandle", [](ipc::Request& request) {
            request.copy_handle(std::make_shared<kernel::Event>());
            return kSuccess;
        });
        on(3, "TransactParcelAuto", transact);
    }
};

class Displays final : public ipc::Service {
public:
    Displays(std::uint32_t width, std::uint32_t height) : Service("IApplicationDisplayService"), refresh_(std::make_shared<kernel::Event>()) {
        const auto queues = [width, height] { return std::make_shared<BufferQueues>(width, height); };
        const auto open_layer = [](ipc::Request& request) {
            request.write_output(0, WindowParcel{});
            request.out(std::uint64_t{sizeof(WindowParcel)});
            return kSuccess;
        };
        open(100, "GetRelayService", queues);
        open(103, "GetIndirectDisplayTransactionService", queues);
        on(1000, "ListDisplays", [width, height](ipc::Request& request) {
            struct DisplayInfo {
                std::array<char, 0x40> name = {'D', 'e', 'f', 'a', 'u', 'l', 't'};
                std::uint64_t has_layer_limit = 1;
                std::uint64_t layer_limit = 1;
                std::uint64_t width = 0;
                std::uint64_t height = 0;
            };
            request.write_output(0, DisplayInfo{.width = width, .height = height});
            request.out(std::uint64_t{1});
            return kSuccess;
        });
        answer(1010, "OpenDisplay", kDisplayId);
        answer(1011, "OpenDefaultDisplay", kDisplayId);
        accept(1020, "CloseDisplay");
        accept(1101, "SetDisplayEnabled");
        answer(1102, "GetDisplayResolution", std::uint64_t{width}, std::uint64_t{height});
        on(2020, "OpenLayer", open_layer);
        accept(2021, "CloseLayer");
        on(2030, "CreateStrayLayer", [open_layer](ipc::Request& request) {
            request.out(kLayerId);
            return open_layer(request);
        });
        accept(2031, "DestroyStrayLayer");
        accept(2101, "SetLayerScalingMode");
        on(5202, "GetDisplayVsyncEvent", [this](ipc::Request& request) {
            if (ticker_ == nullptr) {
                auto& scheduler = request.process.scheduler();
                ticker_ = std::make_unique<Ticker>(kRefreshPeriod, [&scheduler, event = refresh_] { scheduler.signal(*event); });
            }
            request.copy_handle(refresh_);
            return kSuccess;
        });
    }

private:
    std::shared_ptr<kernel::Event> refresh_;
    std::unique_ptr<Ticker> ticker_;
};

class DisplayRoot final : public ipc::Service {
public:
    DisplayRoot(std::uint32_t width, std::uint32_t height) : Service("vi:u") {
        const auto displays = [displays = std::make_shared<Displays>(width, height)] { return displays; };
        open(0, "GetDisplayService", displays);
        open(1, "GetDisplayServiceWithProxyNameExchange", displays);
    }
};

} // namespace

std::shared_ptr<ipc::Service> create_display(std::uint32_t width, std::uint32_t height) {
    return std::make_shared<DisplayRoot>(width, height);
}

} // namespace switchport::services
