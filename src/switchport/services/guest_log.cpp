#include "switchport/services/guest_log.h"

#include <lucent/log.h>

namespace switchport::services {

namespace {

struct PacketHeader {
    std::uint64_t process_id = 0;
    std::uint64_t thread_id = 0;
    std::uint8_t flags = 0;
    std::uint8_t padding = 0;
    std::uint8_t severity = 0;
    std::uint8_t verbosity = 0;
    std::uint32_t payload_bytes = 0;
};
static_assert(sizeof(PacketHeader) == 0x18);

/// Walks a packet's fields: each is a key, a length and its bytes, the first two in LEB128.
class PacketReader {
public:
    explicit PacketReader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    [[nodiscard]] bool at_end() const {
        return bytes_.empty();
    }
    std::uint64_t number() {
        std::uint64_t value = 0;
        unsigned shift = 0;
        while (!bytes_.empty() && shift < 64) {
            const std::uint8_t byte = bytes_.front();
            bytes_ = bytes_.subspan(1);
            value |= std::uint64_t{byte & 0x7Fu} << shift;
            shift += 7;
            if ((byte & 0x80u) == 0) {
                break;
            }
        }
        return value;
    }
    std::string_view field() {
        const std::size_t size = std::min<std::size_t>(number(), bytes_.size());
        const std::string_view text(reinterpret_cast<const char*>(bytes_.data()), size);
        bytes_ = bytes_.subspan(size);
        return text;
    }

private:
    std::span<const std::uint8_t> bytes_;
};

class Logger final : public ipc::Service {
public:
    Logger() : Service("ILogger") {
        on(0, "Log", [this](ipc::Request& request) {
            take(request.input());
            return kSuccess;
        });
        accept(1, "SetDestination");
    }

private:
    void take(std::span<const std::uint8_t> packet) {
        enum Key : std::uint64_t { kText = 2 };
        enum Flag : std::uint8_t { kTail = 2 };
        enum Severity : std::uint8_t { kError = 3 };
        if (packet.size() < sizeof(PacketHeader)) {
            return;
        }
        PacketHeader header;
        std::memcpy(&header, packet.data(), sizeof(header));
        PacketReader reader(packet.subspan(sizeof(header)));
        while (!reader.at_end()) {
            const std::uint64_t key = reader.number();
            const std::string_view value = reader.field();
            if (key == kText) {
                text_ += value;
            }
        }
        if ((header.flags & kTail) == 0) {
            return;
        }
        while (!text_.empty() && (text_.back() == '\n' || text_.back() == '\0')) {
            text_.pop_back();
        }
        if (header.severity >= kError) {
            lucent::error("guest", "{}", text_);
        } else {
            lucent::debug("guest", "{}", text_);
        }
        text_.clear();
    }

    std::string text_;
};

class LogService final : public ipc::Service {
public:
    LogService() : Service("lm") {
        open(0, "OpenLogger", [] { return std::make_shared<Logger>(); });
    }
};

class ErrorContextRegistrar final : public ipc::Service {
public:
    ErrorContextRegistrar() : Service("IContextRegistrar") {
        answer(0, "Complete", std::uint32_t{1});
        answer(1, "CommitContext", std::uint32_t{1});
    }
};

class ErrorContextWriter final : public ipc::Service {
public:
    ErrorContextWriter() : Service("ectx:aw") {
        open(0, "CreateContextRegistrar", [] { return std::make_shared<ErrorContextRegistrar>(); });
        accept(1, "CommitContext");
    }
};

} // namespace

std::shared_ptr<ipc::Service> create_guest_log() {
    return std::make_shared<LogService>();
}

std::shared_ptr<ipc::Service> create_error_context() {
    return std::make_shared<ErrorContextWriter>();
}

} // namespace switchport::services
