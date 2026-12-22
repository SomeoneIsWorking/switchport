#include "switchport/services/network.h"

namespace switchport::services {

namespace {

inline constexpr Result kNoInternetConnection{110, 300};

class ConnectionRequest final : public ipc::Service {
public:
    ConnectionRequest() : Service("IRequest") {
        enum State : std::uint32_t { kFree = 1 };
        const auto offline = [](ipc::Request&) { return kNoInternetConnection; };
        answer(0, "GetRequestState", kFree);
        on(1, "GetResult", offline);
        on(2, "GetSystemEventReadableHandles", [](ipc::Request& request) {
            request.copy_handle(std::make_shared<kernel::Event>());
            request.copy_handle(std::make_shared<kernel::Event>());
            return kSuccess;
        });
        accept(3, "Cancel");
        accept(4, "Submit");
        accept(5, "SetRequirement");
        accept(6, "SetRequirementPreset");
        accept(8, "SetPriority");
        accept(9, "SetNetworkProfileId");
        accept(10, "SetRejectable");
        accept(11, "SetConnectionConfirmationOption");
        accept(12, "SetPersistent");
        accept(13, "SetInstant");
        on(21, "GetAppletInfo", offline);
        accept(23, "SetKeptInSleep");
    }
};

class Network final : public ipc::Service {
public:
    Network() : Service("IGeneralService") {
        const auto offline = [](ipc::Request&) { return kNoInternetConnection; };
        on(1, "GetClientId", [](ipc::Request& request) {
            request.write_output(0, std::uint32_t{1});
            return kSuccess;
        });
        open(4, "CreateRequest", [] { return std::make_shared<ConnectionRequest>(); });
        on(5, "GetCurrentNetworkProfile", offline);
        on(12, "GetCurrentIpAddress", offline);
        on(15, "GetCurrentIpConfigInfo", offline);
        answer(17, "IsWirelessCommunicationEnabled", std::uint8_t{0});
        on(18, "GetInternetConnectionStatus", offline);
        answer(20, "IsEthernetCommunicationEnabled", std::uint8_t{0});
        answer(21, "IsAnyInternetRequestAccepted", std::uint8_t{0});
        answer(22, "IsAnyForegroundRequestAccepted", std::uint8_t{0});
    }
};

class NetworkFactory final : public ipc::Service {
public:
    NetworkFactory() : Service("nifm:u") {
        open(4, "CreateGeneralServiceOld", [] { return std::make_shared<Network>(); });
        open(5, "CreateGeneralService", [] { return std::make_shared<Network>(); });
    }
};

class ParentalControl final : public ipc::Service {
public:
    ParentalControl() : Service("IParentalControlService") {
        accept(1, "Initialize");
        accept(1001, "CheckFreeCommunicationPermission");
        accept(1002, "ConfirmLaunchApplicationPermission");
        accept(1003, "ConfirmResumeApplicationPermission");
        accept(1004, "ConfirmSnsPostPermission");
        accept(1013, "ConfirmStereoVisionPermission");
        accept(1017, "EndFreeCommunication");
        answer(1018, "IsFreeCommunicationAvailable", std::uint8_t{1});
        answer(1031, "IsRestrictionEnabled", std::uint8_t{0});
        answer(1032, "GetSafetyLevel", std::uint32_t{0});
        accept(1061, "ConfirmStereoVisionRestrictionConfigurable");
        answer(1062, "GetStereoVisionRestriction", std::uint8_t{0});
        answer(1065, "IsStereoVisionPermitted", std::uint8_t{1});
        answer(1403, "IsUserAccountRestricted", std::uint8_t{0});
        answer(1453, "IsPlayTimerEnabled", std::uint8_t{0});
    }
};

class ParentalControlFactory final : public ipc::Service {
public:
    ParentalControlFactory() : Service("pctl") {
        open(0, "CreateService", [] { return std::make_shared<ParentalControl>(); });
        open(1, "CreateServiceWithoutInitialize", [] { return std::make_shared<ParentalControl>(); });
    }
};

} // namespace

std::shared_ptr<ipc::Service> create_network() {
    return std::make_shared<NetworkFactory>();
}

std::shared_ptr<ipc::Service> create_parental_control() {
    return std::make_shared<ParentalControlFactory>();
}

} // namespace switchport::services
