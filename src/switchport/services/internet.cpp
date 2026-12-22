#include "switchport/services/internet.h"

#include <algorithm>
#include <array>
#include <utility>

namespace switchport::services {

namespace {

inline constexpr std::array<std::pair<std::uint32_t, std::string_view>, 25> kSocketCalls = {{
    {2, "Socket"},      {3, "SocketExempt"}, {4, "Open"},         {7, "Sysctl"},      {8, "Recv"},
    {9, "RecvFrom"},    {10, "Send"},        {11, "SendTo"},      {12, "Accept"},     {13, "Bind"},
    {14, "Connect"},    {15, "GetPeerName"}, {16, "GetSockName"}, {17, "GetSockOpt"}, {18, "Listen"},
    {19, "Ioctl"},      {20, "Fcntl"},       {21, "SetSockOpt"},  {22, "Shutdown"},   {24, "Write"},
    {25, "Read"},       {26, "Close"},       {27, "DuplicateSocket"}, {29, "RecvMMsg"}, {30, "SendMMsg"},
}};

class Sockets final : public ipc::Service {
public:
    Sockets() : Service("bsd:u") {
        enum Error : std::uint32_t { kNone = 0, kNetworkDown = 50 };
        answer(0, "RegisterClient", kNone);
        accept(1, "StartMonitoring");
        answer(5, "Select", std::int32_t{0}, kNone);
        answer(6, "Poll", std::int32_t{0}, kNone);
        answer(23, "ShutdownAllSockets", std::int32_t{0}, kNone);
        for (const auto& [id, name] : kSocketCalls) {
            answer(id, name, std::int32_t{-1}, kNetworkDown, std::uint32_t{0});
        }
    }
};

class NameLookup final : public ipc::Service {
public:
    NameLookup() : Service("sfdnsres") {
        enum LookupError : std::uint32_t { kHostNotFound = 1, kTryAgain = 2 };
        constexpr std::uint32_t kNoSystemError = 0;
        constexpr std::uint32_t kNoBytes = 0;
        answer(2, "GetHostByNameRequest", kHostNotFound, kNoSystemError, kNoBytes);
        answer(3, "GetHostByAddrRequest", kHostNotFound, kNoSystemError, kNoBytes);
        answer(6, "GetAddrInfoRequest", kNoSystemError, kTryAgain, kNoBytes);
        answer(8, "GetCancelHandleRequest", std::uint32_t{1});
        accept(9, "CancelRequest");
        answer(10, "GetHostByNameRequestWithOptions", kNoBytes, kHostNotFound, kNoSystemError);
        answer(11, "GetHostByAddrRequestWithOptions", kNoBytes, kHostNotFound, kNoSystemError);
        answer(12, "GetAddrInfoRequestWithOptions", kNoBytes, kTryAgain, kNoSystemError, std::uint32_t{0});
        answer(14, "ResolverSetOptionRequest", std::int32_t{0}, kNoSystemError);
    }
};

class ServerNames final : public ipc::Service {
public:
    ServerNames() : Service("nsd:u") {
        const auto copy_name = [](const ipc::Request& request) {
            const auto from = request.input();
            const auto to = request.output();
            std::copy_n(from.begin(), std::min(from.size(), to.size()), to.begin());
        };
        on(11, "GetEnvironmentIdentifier", [](ipc::Request& request) {
            request.write_output(0, std::array<char, 8>{'l', 'p', '1'});
            return kSuccess;
        });
        on(20, "Resolve", [copy_name](ipc::Request& request) {
            copy_name(request);
            return kSuccess;
        });
        on(21, "ResolveEx", [copy_name](ipc::Request& request) {
            copy_name(request);
            request.out(std::uint32_t{0});
            return kSuccess;
        });
    }
};

class TlsConnection final : public ipc::Service {
public:
    TlsConnection() : Service("ISslConnection") {
        const auto no_socket = [](ipc::Request&) { return Result{123, 103}; };
        answer(0, "SetSocketDescriptor", std::int32_t{-1});
        accept(1, "SetHostName");
        accept(2, "SetVerifyOption");
        accept(3, "SetIoMode");
        answer(4, "GetSocketDescriptor", std::int32_t{-1});
        on(8, "DoHandshake", no_socket);
        on(9, "DoHandshakeGetServerCert", no_socket);
        on(10, "Read", no_socket);
        on(11, "Write", no_socket);
        answer(12, "Pending", std::int32_t{0});
        on(13, "Peek", no_socket);
        on(14, "Poll", no_socket);
        on(15, "GetVerifyCertError", no_socket);
        answer(16, "GetNeededServerCertBufferSize", std::uint32_t{0});
        accept(17, "SetSessionCacheMode");
        accept(19, "FlushSessionCache");
        accept(20, "SetRenegotiationMode");
        accept(22, "SetOption");
    }
};

class TlsContext final : public ipc::Service {
public:
    TlsContext() : Service("ISslContext") {
        accept(0, "SetOption");
        answer(1, "GetOption", std::uint32_t{0});
        open(2, "CreateConnection", [] { return std::make_shared<TlsConnection>(); });
        answer(3, "GetConnectionCount", std::uint32_t{0});
        answer(4, "ImportServerPki", std::uint64_t{1});
        answer(5, "ImportClientPki", std::uint64_t{1});
        accept(6, "RemoveServerPki");
        accept(7, "RemoveClientPki");
    }
};

class Tls final : public ipc::Service {
public:
    Tls() : Service("ssl") {
        open(0, "CreateContext", [] { return std::make_shared<TlsContext>(); });
        answer(1, "GetContextCount", std::uint32_t{0});
        on(2, "GetCertificates", [](ipc::Request& request) {
            const auto ids = request.input();
            const auto target = request.output();
            const std::size_t count = std::min(ids.size() / sizeof(std::uint32_t), target.size() / sizeof(Certificate));
            std::uint32_t found = 0;
            for (std::size_t index = 0; index < count; ++index) {
                Certificate certificate;
                std::memcpy(&certificate.id, ids.data() + index * sizeof(certificate.id), sizeof(certificate.id));
                std::memcpy(target.data() + index * sizeof(certificate), &certificate, sizeof(certificate));
                found += certificate.id == kAllCertificates ? 0 : 1;
            }
            request.out(found);
            return kSuccess;
        });
        on(3, "GetCertificateBufSize", [](ipc::Request& request) {
            request.out(static_cast<std::uint32_t>(request.input().size() / sizeof(std::uint32_t) * sizeof(Certificate)));
            return kSuccess;
        });
        accept(5, "SetInterfaceVersion");
    }

private:
    static constexpr std::uint32_t kAllCertificates = 0xFFFFFFFF;
    struct Certificate {
        std::uint32_t id = 0;
        std::int32_t status = -1;
        std::uint64_t bytes = 0;
        std::uint64_t offset = 0;
    };
};

} // namespace

std::shared_ptr<ipc::Service> create_sockets() {
    return std::make_shared<Sockets>();
}

std::shared_ptr<ipc::Service> create_name_lookup() {
    return std::make_shared<NameLookup>();
}

std::shared_ptr<ipc::Service> create_server_names() {
    return std::make_shared<ServerNames>();
}

std::shared_ptr<ipc::Service> create_tls() {
    return std::make_shared<Tls>();
}

} // namespace switchport::services
