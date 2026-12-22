#include "switchport/ipc/session.h"

#include <lucent/log.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

namespace switchport::ipc {

namespace {

enum MessageType : std::uint32_t {
    Close = 2,
    LegacyRequest = 1,
    LegacyControl = 3,
    Command = 4,
    Control = 5,
    CommandWithContext = 6,
    ControlWithContext = 7,
    TinyClose = 15,
    TinyFirstCommand = 16,
};

inline constexpr std::uint32_t kReplyMagic = 0x4F434653;
inline constexpr std::uint32_t kReceiveListInline = 2;
inline constexpr std::uint16_t kPointerBufferBytes = 0x8000;
inline constexpr Result kUnknownCommand{10, 221};
inline constexpr Result kTargetNotFound{10, 261};

const lucent::Channel kMessages("ipc");

std::uint32_t word(const std::uint8_t* message, std::size_t index) {
    std::uint32_t value = 0;
    std::memcpy(&value, message + index * 4, sizeof(value));
    return value;
}

std::span<std::uint8_t> guest_span(std::uint64_t address, std::uint64_t size) {
    return {reinterpret_cast<std::uint8_t*>(address), static_cast<std::size_t>(size)}; // NOLINT(performance-no-int-to-ptr)
}

class ReplyWriter {
public:
    explicit ReplyWriter(std::uint8_t* message) : message_(message) {}

    void put(std::uint32_t value) {
        bytes(&value, sizeof(value));
    }
    void bytes(const void* data, std::size_t size) {
        std::memcpy(message_ + offset_, data, size);
        offset_ += size;
    }
    void align(std::size_t alignment) {
        while (offset_ % alignment != 0) {
            message_[offset_++] = 0;
        }
    }

private:
    std::uint8_t* message_;
    std::size_t offset_ = 0;
};

} // namespace

struct Session::Parsed {
    std::uint32_t type = 0;
    bool tiny = false;
    bool is_control = false;
    bool in_domain = false;
    bool closes_domain_object = false;
    std::uint32_t domain_object = 0;
    std::uint32_t command = 0;
    std::uint32_t token = 0;
};

void Session::handle_request(kernel::Process& process, kernel::Thread& thread, std::uint8_t* message, std::size_t size) {
    (void)size;
    auto request = std::make_shared<Request>(process, thread);
    Parsed parsed;
    const std::uint32_t head = word(message, 0);
    const std::uint32_t shape = word(message, 1);
    parsed.type = head & 0xFFFF;
    parsed.tiny = parsed.type >= TinyClose;
    std::size_t at = 2;

    if ((shape >> 31U) != 0) {
        const std::uint32_t special = word(message, at++);
        if ((special & 1U) != 0) {
            request->process_id = word(message, at) | static_cast<std::uint64_t>(word(message, at + 1)) << 32U;
            at += 2;
        }
        const std::uint32_t handle_count = (special >> 1U & 0xF) + (special >> 5U & 0xF);
        for (std::uint32_t index = 0; index < handle_count; ++index) {
            request->handles.push_back(word(message, at++));
        }
    }
    for (std::uint32_t index = 0; index < (head >> 16U & 0xF); ++index, at += 2) {
        const std::uint64_t info = word(message, at);
        const std::uint64_t address = word(message, at + 1) | (info >> 12U & 0xF) << 32U | (info >> 6U & 0x7) << 36U;
        request->pointers.push_back(guest_span(address, info >> 16U));
    }
    const auto read_mapped = [&](std::uint32_t count, std::vector<std::span<std::uint8_t>>& list) {
        for (std::uint32_t index = 0; index < count; ++index, at += 3) {
            const std::uint64_t high = word(message, at + 2);
            const std::uint64_t length = word(message, at) | (high >> 24U & 0xF) << 32U;
            const std::uint64_t address = word(message, at + 1) | (high >> 28U & 0xF) << 32U | (high >> 2U & 0x7) << 36U;
            list.push_back(guest_span(address, length));
        }
    };
    read_mapped(head >> 20U & 0xF, request->sends);
    read_mapped(head >> 24U & 0xF, request->receives);
    const std::size_t exchanges = head >> 28U & 0xF;
    read_mapped(static_cast<std::uint32_t>(exchanges), request->sends);
    std::copy_n(request->sends.end() - static_cast<std::ptrdiff_t>(exchanges), exchanges, std::back_inserter(request->receives));

    const std::size_t raw_words = shape & 0x3FF;
    const std::size_t raw_end = at + raw_words;
    const std::uint32_t list_kind = shape >> 10U & 0xF;
    const std::size_t list_count = list_kind < kReceiveListInline ? 0 : std::max<std::size_t>(list_kind - kReceiveListInline, 1);
    for (std::size_t index = 0; index < list_count; ++index) {
        const std::uint64_t entry = word(message, raw_end + index * 2) | static_cast<std::uint64_t>(word(message, raw_end + index * 2 + 1)) << 32U;
        request->receive_pointers.push_back(guest_span(entry & 0xFFFFFFFFFFFF, entry >> 48U));
    }

    if (parsed.type == Close || parsed.type == TinyClose) {
        const std::lock_guard lock(mutex_);
        domain_.clear();
        return;
    }
    if (parsed.tiny) {
        parsed.command = parsed.type - TinyFirstCommand;
        request->arguments.assign(message + at * 4, message + raw_end * 4);
        run_command(request, parsed, message);
        return;
    }

    std::uint8_t* raw = message + at * 4;
    const std::size_t skew = reinterpret_cast<std::uintptr_t>(raw) % 16;
    raw += skew == 0 ? 0 : 16 - skew;
    parsed.is_control = parsed.type == Control || parsed.type == ControlWithContext || parsed.type == LegacyControl;
    std::size_t payload_end = static_cast<std::size_t>(message + raw_end * 4 - raw);
    parsed.in_domain = is_domain_ && !parsed.is_control;
    if (parsed.in_domain) {
        const std::uint32_t info = word(raw, 0);
        parsed.closes_domain_object = (info & 0xFF) == 2;
        parsed.domain_object = word(raw, 1);
        const std::size_t object_count = info >> 8U & 0xFF;
        payload_end = info >> 16U;
        raw += 16;
        const std::lock_guard lock(mutex_);
        for (std::size_t index = 0; index < object_count; ++index) {
            const auto found = domain_.find(word(raw + payload_end, index));
            request->objects.push_back(found == domain_.end() ? nullptr : found->second);
        }
    }
    if (!parsed.closes_domain_object) {
        parsed.command = word(raw, 2);
        parsed.token = word(raw, 3);
        request->arguments.assign(raw + 16, raw + std::max<std::size_t>(payload_end, 16));
    }
    run_command(request, parsed, message);
}

void Session::run_command(const std::shared_ptr<Request>& request, const Parsed& parsed, std::uint8_t* message) {
    if (parsed.is_control) {
        write_reply(*request, parsed, control(*request, parsed.command), message);
        return;
    }
    std::shared_ptr<Service> target = service_;
    if (parsed.in_domain) {
        const std::lock_guard lock(mutex_);
        const auto found = domain_.find(parsed.domain_object);
        target = found == domain_.end() ? nullptr : found->second;
        if (parsed.closes_domain_object) {
            domain_.erase(parsed.domain_object);
        }
    }
    if (parsed.closes_domain_object) {
        write_reply(*request, parsed, kSuccess, message);
        return;
    }
    if (target == nullptr) {
        write_reply(*request, parsed, kTargetNotFound, message);
        return;
    }
    const Service::Command* command = target->find(parsed.command);
    if (command == nullptr) {
        lucent::error("ipc", "{} has no command {} ({} argument bytes)", target->name(), parsed.command, request->arguments.size());
        write_reply(*request, parsed, kUnknownCommand, message);
        return;
    }
    const Result result = command->handler(*request);
    lucent::debug(kMessages, "#{} {}.{} -> {:#x}", request->thread.id, target->name(), command->name, result.value);
    if (!request->deferred) {
        write_reply(*request, parsed, result, message);
        return;
    }
    request->process.scheduler().run_on_host(request->thread, [self = shared_from_this(), target, request, parsed, message] {
        self->write_reply(*request, parsed, request->deferred(), message);
        return kernel::WakeValues{};
    });
}

Result Session::control(Request& request, std::uint32_t command) {
    enum ControlCommand : std::uint32_t { ConvertToDomain = 0, CopyFromDomain = 1, Clone = 2, PointerBufferSize = 3, CloneEx = 4 };
    switch (command) {
    case ConvertToDomain:
        request.out(add_to_domain(service_));
        is_domain_ = true;
        return kSuccess;
    case Clone:
    case CloneEx: {
        // Domain objects are shared between the clones, so both ends are the same session.
        request.reply_moves.push_back(request.process.add_handle(std::make_shared<kernel::SessionObject>(shared_from_this())));
        return kSuccess;
    }
    case PointerBufferSize:
        request.out(kPointerBufferBytes);
        return kSuccess;
    default:
        lucent::error("ipc", "{}: control command {} is not implemented", service_->name(), command);
        return kUnknownCommand;
    }
}

std::uint32_t Session::add_to_domain(std::shared_ptr<Service> service) {
    const std::lock_guard lock(mutex_);
    const std::uint32_t id = next_domain_id_++;
    domain_[id] = std::move(service);
    return id;
}

void Session::write_reply(Request& request, const Parsed& parsed, Result result, std::uint8_t* message) {
    std::vector<std::uint32_t> domain_ids;
    for (const auto& object : request.reply_objects) {
        if (parsed.in_domain) {
            domain_ids.push_back(add_to_domain(object));
        } else {
            request.reply_moves.push_back(
                request.process.add_handle(std::make_shared<kernel::SessionObject>(std::make_shared<Session>(object))));
        }
    }
    while (request.reply.size() % 4 != 0) {
        request.reply.push_back(0);
    }
    const bool has_handles = !request.reply_copies.empty() || !request.reply_moves.empty();
    std::size_t raw_bytes = 4 + request.reply.size();
    if (!parsed.tiny) {
        constexpr std::size_t kPaddingAndHeader = 16 + 16;
        raw_bytes = kPaddingAndHeader + request.reply.size() + (parsed.in_domain ? 16 + domain_ids.size() * 4 : 0);
    }
    ReplyWriter writer(message);
    writer.put(parsed.tiny ? parsed.type : 0);
    writer.put(static_cast<std::uint32_t>(raw_bytes / 4) | (has_handles ? 1U << 31U : 0));
    if (has_handles) {
        writer.put(static_cast<std::uint32_t>(request.reply_copies.size() << 1U | request.reply_moves.size() << 5U));
        writer.bytes(request.reply_copies.data(), request.reply_copies.size() * 4);
        writer.bytes(request.reply_moves.data(), request.reply_moves.size() * 4);
    }
    if (parsed.tiny) {
        writer.put(result.value);
        writer.bytes(request.reply.data(), request.reply.size());
        return;
    }
    writer.align(16);
    if (parsed.in_domain) {
        writer.put(static_cast<std::uint32_t>(domain_ids.size()));
        writer.align(16);
    }
    writer.put(kReplyMagic);
    writer.put(0);
    writer.put(result.value);
    writer.put(parsed.token);
    writer.bytes(request.reply.data(), request.reply.size());
    writer.bytes(domain_ids.data(), domain_ids.size() * 4);
}

} // namespace switchport::ipc
