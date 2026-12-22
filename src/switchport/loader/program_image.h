#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace switchport::loader {

/// A program module file (NSO) unpacked: its three segments laid out as in memory.
struct ProgramImage {
    struct Segment {
        std::uint32_t offset = 0;
        std::uint32_t size = 0;
    };

    std::string name;
    std::string build_id;
    std::vector<std::uint8_t> bytes;
    Segment text;
    Segment read_only;
    Segment data;
    std::uint32_t bss_size = 0;

    /// Offsets of the functions and variables the module exports.
    [[nodiscard]] std::unordered_map<std::string_view, std::uint32_t> exports() const;
    [[nodiscard]] std::uint32_t memory_size() const;
};

/// Throws `std::runtime_error` naming the module when the file is not a valid NSO.
[[nodiscard]] ProgramImage unpack_program(std::string name, std::span<const std::uint8_t> file);

/// What the program's metadata (NPDM) asks of the system.
struct ProgramMetadata {
    std::uint64_t program_id = 0;
    std::uint32_t system_resource_size = 0;
    std::uint32_t main_stack_size = 0;
    int main_priority = 0;
    int main_core = 0;
    /// Services the console lets the program use; one ending in '*' stands for all that start so.
    std::vector<std::string> services;
};

[[nodiscard]] ProgramMetadata parse_metadata(std::span<const std::uint8_t> file);

} // namespace switchport::loader
