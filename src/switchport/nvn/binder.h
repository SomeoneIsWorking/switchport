#pragma once

#include "switchport/cpu/core.h"
#include "switchport/kernel/process.h"

#include <bit>
#include <cstdint>
#include <cstring>
#include <tuple>
#include <type_traits>
#include <utility>

namespace switchport::nvn {

/// Reads a guest call's arguments as the ARM64 procedure call standard lays them out: integers and pointers in
/// x0-x7, floats in v0-v7, small structs by value in integer registers, the rest on the stack.
class ArgumentReader {
public:
    explicit ArgumentReader(const cpu::Core& core) : core_(core), stack_(core.sp()) {}

    template <typename Value> Value next() {
        static_assert(std::is_trivially_copyable_v<Value> && sizeof(Value) <= 8);
        std::uint64_t raw = 0;
        if constexpr (std::is_floating_point_v<Value>) {
            raw = float_ < kRegisters ? core_.v(float_++)[0] : pop();
        } else {
            raw = integer_ < kRegisters ? core_.x(integer_++) : pop();
        }
        Value value;
        std::memcpy(&value, &raw, sizeof(value));
        return value;
    }

private:
    static constexpr std::size_t kRegisters = 8;

    std::uint64_t pop() {
        std::uint64_t value = 0;
        std::memcpy(&value, reinterpret_cast<const void*>(stack_), sizeof(value)); // NOLINT(performance-no-int-to-ptr)
        stack_ += sizeof(value);
        return value;
    }

    const cpu::Core& core_;
    std::uint64_t stack_;
    std::size_t integer_ = 0;
    std::size_t float_ = 0;
};

template <typename Value> void return_value(cpu::Core& core, const Value& value) {
    static_assert(std::is_trivially_copyable_v<Value> && sizeof(Value) <= 8);
    std::uint64_t raw = 0;
    std::memcpy(&raw, &value, sizeof(value));
    if constexpr (std::is_floating_point_v<Value>) {
        core.set_v(0, {raw, 0});
    } else {
        core.set_x(0, raw);
    }
}

namespace detail {

template <typename Signature> struct Call;

template <typename Return, typename... Arguments> struct Call<Return(Arguments...)> {
    template <typename Function> static kernel::HostFunction wrap(Function function) {
        return [function = std::move(function)](cpu::Core& core) {
            ArgumentReader reader(core);
            // Braces fix the order the arguments are read in.
            std::tuple<Arguments...> arguments{reader.next<Arguments>()...};
            if constexpr (std::is_void_v<Return>) {
                std::apply(function, arguments);
            } else {
                return_value(core, std::apply(function, arguments));
            }
        };
    }
};

template <typename Function> struct Signature : Signature<decltype(&Function::operator())> {};
template <typename Return, typename... Arguments> struct Signature<Return (*)(Arguments...)> {
    using Type = Return(Arguments...);
};
template <typename Owner, typename Return, typename... Arguments> struct Signature<Return (Owner::*)(Arguments...) const> {
    using Type = Return(Arguments...);
};
template <typename Owner, typename Return, typename... Arguments> struct Signature<Return (Owner::*)(Arguments...)> {
    using Type = Return(Arguments...);
};

} // namespace detail

/// Makes a C++ function or lambda callable from guest code.
template <typename Function> kernel::HostFunction bind(Function function) {
    using Type = typename detail::Signature<Function>::Type;
    return detail::Call<Type>::wrap(std::move(function));
}

} // namespace switchport::nvn
