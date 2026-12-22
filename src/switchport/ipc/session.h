#pragma once

#include "switchport/ipc/service.h"

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>

namespace switchport::ipc {

inline constexpr std::size_t kThreadMessageBytes = 0x100;

/// A guest's connection to a service, or to a whole domain of them.
class Session : public std::enable_shared_from_this<Session> {
public:
    explicit Session(std::shared_ptr<Service> service) : service_(std::move(service)) {}

    void handle_request(kernel::Process& process, kernel::Thread& thread, std::uint8_t* message, std::size_t size);

private:
    struct Parsed;

    void run_command(const std::shared_ptr<Request>& request, const Parsed& parsed, std::uint8_t* message);
    Result control(Request& request, std::uint32_t command);
    std::uint32_t add_to_domain(std::shared_ptr<Service> service);
    void write_reply(Request& request, const Parsed& parsed, Result result, std::uint8_t* message);

    std::mutex mutex_;
    std::shared_ptr<Service> service_;
    bool is_domain_ = false;
    std::uint32_t next_domain_id_ = 1;
    std::map<std::uint32_t, std::shared_ptr<Service>> domain_;
};

} // namespace switchport::ipc
