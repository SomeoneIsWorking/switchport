#include "switchport/services/add_ons.h"

#include <algorithm>

namespace switchport::services {

namespace {

inline constexpr Result kNothingPurchased{166, 32};

class PurchaseEvents final : public ipc::Service {
public:
    PurchaseEvents() : Service("IPurchaseEventManager") {
        accept(0, "SetDefaultDeliveryTarget");
        accept(1, "SetDeliveryTarget");
        on(2, "GetPurchasedEventReadableHandle", [](ipc::Request& request) {
            request.copy_handle(std::make_shared<kernel::Event>());
            return kSuccess;
        });
        on(3, "PopPurchasedProductInfo", [](ipc::Request&) { return kNothingPurchased; });
    }
};

class AddOns final : public ipc::Service {
public:
    AddOns(std::uint64_t program_id, std::vector<int> installed) : Service("aoc:u") {
        const auto changed = [event = std::make_shared<kernel::Event>()](ipc::Request& request) {
            request.copy_handle(event);
            return kSuccess;
        };
        answer(2, "CountAddOnContent", static_cast<std::uint32_t>(installed.size()));
        on(3, "ListAddOnContent", [installed = std::move(installed)](ipc::Request& request) {
            const auto start = request.in<std::uint32_t>();
            const auto capacity = request.in<std::uint32_t>();
            const auto target = request.output();
            std::uint32_t count = 0;
            for (std::size_t index = start; index < installed.size() && count < capacity && (count + 1) * 4 <= target.size(); ++index) {
                const auto id = static_cast<std::uint32_t>(installed[index]);
                std::memcpy(target.data() + std::size_t{count} * sizeof(id), &id, sizeof(id));
                ++count;
            }
            request.out(count);
            return kSuccess;
        });
        answer(5, "GetAddOnContentBaseId", add_on_base_id(program_id));
        accept(7, "PrepareAddOnContent");
        on(8, "GetAddOnContentListChangedEvent", changed);
        answer(9, "GetAddOnContentLostErrorCode", std::uint64_t{0});
        on(10, "GetAddOnContentListChangedEventWithProcessId", changed);
        accept(11, "NotifyMountAddOnContent");
        accept(12, "NotifyUnmountAddOnContent");
        accept(50, "CheckAddOnContentMountStatus");
        open(100, "CreateEcPurchasedEventManager", [] { return std::make_shared<PurchaseEvents>(); });
        open(101, "CreatePermanentEcPurchasedEventManager", [] { return std::make_shared<PurchaseEvents>(); });
    }
};

} // namespace

std::shared_ptr<ipc::Service> create_add_ons(std::uint64_t program_id, std::vector<int> installed) {
    return std::make_shared<AddOns>(program_id, std::move(installed));
}

} // namespace switchport::services
