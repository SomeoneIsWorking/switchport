#pragma once

#include "switchport/kernel/objects.h"
#include "switchport/kernel/process.h"

#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace switchport::ipc {

class Service;

/// One command sent to a service: its arguments, buffers and handles, and the reply being built.
class Request {
public:
    Request(kernel::Process& process, kernel::Thread& thread) : process(process), thread(thread) {}

    kernel::Process& process;
    kernel::Thread& thread;

    /// Reads the next argument, aligned to its own size as the message format lays them out.
    template <typename Value> Value in() {
        static_assert(std::is_trivially_copyable_v<Value>);
        in_offset_ = (in_offset_ + alignof(Value) - 1) / alignof(Value) * alignof(Value);
        Value value{};
        if (in_offset_ + sizeof(Value) <= arguments.size()) {
            std::memcpy(&value, arguments.data() + in_offset_, sizeof(Value));
        }
        in_offset_ += sizeof(Value);
        return value;
    }
    template <typename Value> void out(const Value& value) {
        static_assert(std::is_trivially_copyable_v<Value>);
        const std::size_t offset = (reply.size() + alignof(Value) - 1) / alignof(Value) * alignof(Value);
        reply.resize(offset + sizeof(Value));
        std::memcpy(reply.data() + offset, &value, sizeof(Value));
    }

    /// The n-th buffer the guest passes in, whichever of the two kinds it used.
    [[nodiscard]] std::span<std::uint8_t> input(std::size_t index = 0) const;
    /// The n-th buffer the guest wants filled.
    [[nodiscard]] std::span<std::uint8_t> output(std::size_t index = 0) const;
    template <typename Value> void write_output(std::size_t index, const Value& value) const {
        const auto target = output(index);
        std::memcpy(target.data(), &value, std::min(target.size(), sizeof(Value)));
    }

    void copy_handle(std::shared_ptr<kernel::Object> object);
    void move_object(std::shared_ptr<Service> service) {
        reply_objects.push_back(std::move(service));
    }

    /// Finishes the command on a host thread, for work that may block. The guest thread waits.
    void defer(std::function<Result()> work) {
        deferred = std::move(work);
    }

    std::vector<std::uint8_t> arguments;
    std::uint64_t process_id = 0;
    std::vector<kernel::Handle> handles;
    std::vector<std::span<std::uint8_t>> sends;
    std::vector<std::span<std::uint8_t>> receives;
    std::vector<std::span<std::uint8_t>> pointers;
    std::vector<std::span<std::uint8_t>> receive_pointers;
    std::vector<std::shared_ptr<Service>> objects;

    std::vector<std::uint8_t> reply;
    std::vector<kernel::Handle> reply_copies;
    std::vector<kernel::Handle> reply_moves;
    std::vector<std::shared_ptr<Service>> reply_objects;
    std::function<Result()> deferred;

private:
    std::size_t in_offset_ = 0;
};

/// A system service the guest talks to: a name and numbered commands.
class Service : public std::enable_shared_from_this<Service> {
public:
    using Handler = std::function<Result(Request&)>;
    struct Command {
        std::string_view name;
        Handler handler;
    };

    explicit Service(std::string name) : name_(std::move(name)) {}
    virtual ~Service() = default;
    Service(const Service&) = delete;
    Service& operator=(const Service&) = delete;

    [[nodiscard]] const std::string& name() const {
        return name_;
    }
    [[nodiscard]] const Command* find(std::uint32_t id) const;

protected:
    void on(std::uint32_t id, std::string_view name, Handler handler);
    /// A command that only has to succeed.
    void accept(std::uint32_t id, std::string_view name);
    /// A command that returns the given values.
    template <typename... Values> void answer(std::uint32_t id, std::string_view name, Values... values) {
        on(id, name, [=](Request& request) {
            (request.out(values), ...);
            return kSuccess;
        });
    }
    /// A command that hands out another service.
    template <typename Create> void open(std::uint32_t id, std::string_view name, Create create) {
        on(id, name, [create = std::move(create)](Request& request) {
            request.move_object(create());
            return kSuccess;
        });
    }

private:
    std::string name_;
    std::unordered_map<std::uint32_t, Command> commands_;
};

} // namespace switchport::ipc
