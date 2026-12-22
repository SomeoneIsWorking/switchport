#include "switchport/services/accounts.h"

#include "switchport/services/system.h"

namespace switchport::services {

namespace {

inline constexpr Result kNetworkAccountNotLinked{124, 200};
inline constexpr Result kInvalidUser{124, 22};

struct ProfileBase {
    UserId user;
    std::uint64_t edited_at = 0;
    std::array<char, 0x20> nickname{};
};
static_assert(sizeof(ProfileBase) == 0x38);

struct ProfileData {
    std::uint32_t version = 1;
    std::uint32_t icon = 0;
    std::uint8_t color = 0;
    std::array<std::uint8_t, 0x77> reserved{};
};
static_assert(sizeof(ProfileData) == 0x80);

class Profile final : public ipc::Service {
public:
    explicit Profile(const std::string& name) : Service("IProfile") {
        ProfileBase base;
        name.copy(base.nickname.data(), base.nickname.size() - 1);
        on(0, "Get", [base](ipc::Request& request) {
            request.write_output(0, ProfileData{});
            request.out(base);
            return kSuccess;
        });
        answer(1, "GetBase", base);
        answer(10, "GetImageSize", std::uint32_t{0});
        answer(11, "LoadImage", std::uint32_t{0});
    }
};

/// An operation that has already failed: there is no online account.
class FinishedOperation final : public ipc::Service {
public:
    FinishedOperation() : Service("IAsyncContext") {
        on(0, "GetSystemEvent", [](ipc::Request& request) {
            auto event = std::make_shared<kernel::Event>();
            request.process.scheduler().signal(*event);
            request.copy_handle(std::move(event));
            return kSuccess;
        });
        accept(1, "Cancel");
        answer(2, "HasDone", std::uint8_t{1});
        on(3, "GetResult", [](ipc::Request&) { return kNetworkAccountNotLinked; });
    }
};

class NetworkAccount final : public ipc::Service {
public:
    NetworkAccount() : Service("IManagerForApplication") {
        const auto refuse = [](ipc::Request&) { return kNetworkAccountNotLinked; };
        on(0, "CheckAvailability", refuse);
        on(1, "GetAccountId", refuse);
        open(2, "EnsureIdTokenCacheAsync", [] { return std::make_shared<FinishedOperation>(); });
        on(3, "LoadIdTokenCache", refuse);
        on(130, "GetNintendoAccountUserResourceCache", refuse);
        accept(160, "StoreOpenContext");
        open(170, "LoadNetworkServiceLicenseKindAsync", [] { return std::make_shared<FinishedOperation>(); });
    }
};

class Accounts final : public ipc::Service {
public:
    explicit Accounts(std::string name) : Service("acc:u0") {
        const auto list = [](ipc::Request& request) {
            const auto target = request.output();
            std::ranges::fill(target, std::uint8_t{0});
            request.write_output(0, UserId{});
            return kSuccess;
        };
        const auto network = [] { return std::make_shared<NetworkAccount>(); };
        answer(0, "GetUserCount", std::int32_t{1});
        on(1, "GetUserExistence", [](ipc::Request& request) {
            request.out(static_cast<std::uint8_t>(request.in<UserId>() == UserId{}));
            return kSuccess;
        });
        on(2, "ListAllUsers", list);
        on(3, "ListOpenUsers", list);
        answer(4, "GetLastOpenedUser", UserId{});
        on(5, "GetProfile", [name = std::move(name)](ipc::Request& request) {
            if (request.in<UserId>() != UserId{}) {
                return kInvalidUser;
            }
            request.move_object(std::make_shared<Profile>(name));
            return kSuccess;
        });
        answer(50, "IsUserRegistrationRequestPermitted", std::uint8_t{0});
        answer(51, "TrySelectUserWithoutInteraction", UserId{});
        accept(100, "InitializeApplicationInfo");
        open(101, "GetBaasAccountManagerForApplication", network);
        open(103, "CheckNetworkServiceAvailabilityAsync", [] { return std::make_shared<FinishedOperation>(); });
        accept(110, "StoreSaveDataThumbnail");
        accept(111, "ClearSaveDataThumbnail");
        open(130, "LoadOpenContext", network);
        on(131, "ListOpenContextStoredUsers", list);
        accept(140, "InitializeApplicationInfoRestricted");
        on(141, "ListQualifiedUsers", list);
        answer(150, "IsUserAccountSwitchLocked", std::uint8_t{0});
        accept(160, "InitializeApplicationInfoV2");
    }
};

} // namespace

std::shared_ptr<ipc::Service> create_accounts(std::string user_name) {
    return std::make_shared<Accounts>(std::move(user_name));
}

} // namespace switchport::services
