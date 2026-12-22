#pragma once

#include "switchport/nvn/binder.h"
#include "switchport/nvn/objects.h"

#include <string>
#include <string_view>
#include <unordered_map>

namespace switchport::nvn {

/// The NVN functions the guest can look up, by name.
class Functions {
public:
    template <typename Function> void add(std::string_view name, Function function) {
        by_name_[std::string(name)] = bind(std::move(function));
    }
    void add_raw(std::string_view name, kernel::HostFunction function) {
        by_name_[std::string(name)] = std::move(function);
    }
    [[nodiscard]] const std::unordered_map<std::string, kernel::HostFunction>& all() const {
        return by_name_;
    }
    [[nodiscard]] const kernel::HostFunction* find(const std::string& name) const {
        const auto found = by_name_.find(name);
        return found == by_name_.end() ? nullptr : &found->second;
    }

private:
    std::unordered_map<std::string, kernel::HostFunction> by_name_;
};

/// Where a piece of a pool's memory is in the guest: command memory is told apart by it.
[[nodiscard]] std::uint64_t command_memory_place(const NVNmemoryPool* pool, std::int64_t offset);
/// A descriptor pool's place names it.
[[nodiscard]] std::uint64_t descriptor_pool_place(const DescriptorPoolRecord& pool);

/// Blend, depth, vertex and the other small states the program fills in and binds by value.
void add_state_functions(Functions& functions);

} // namespace switchport::nvn
