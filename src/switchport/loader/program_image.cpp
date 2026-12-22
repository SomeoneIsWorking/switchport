#include "switchport/loader/program_image.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <stdexcept>

namespace switchport::loader {

namespace {

inline constexpr std::uint32_t kNsoMagic = 0x304F534E;
inline constexpr std::uint32_t kMetaMagic = 0x4154454D;
inline constexpr std::uint32_t kPageSize = 0x1000;

template <typename Value> Value read(std::span<const std::uint8_t> bytes, std::size_t offset) {
    if (offset > bytes.size() || bytes.size() - offset < sizeof(Value)) {
        throw std::runtime_error("file ends early");
    }
    Value value;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}

/// Decompresses one raw LZ4 block.
void decompress(std::span<const std::uint8_t> source, std::span<std::uint8_t> target) {
    std::size_t in = 0;
    std::size_t out = 0;
    const auto next = [&]() -> std::uint8_t {
        if (in >= source.size()) {
            throw std::runtime_error("compressed segment ends early");
        }
        return source[in++];
    };
    const auto length = [&](std::size_t nibble) {
        if (nibble == 15) {
            std::uint8_t more = 255;
            while (more == 255) {
                more = next();
                nibble += more;
            }
        }
        return nibble;
    };
    while (in < source.size()) {
        const std::uint8_t token = next();
        const std::size_t literals = length(token >> 4U);
        if (literals > source.size() - in || literals > target.size() - out) {
            throw std::runtime_error("compressed segment is damaged");
        }
        std::memcpy(target.data() + out, source.data() + in, literals);
        in += literals;
        out += literals;
        if (in == source.size()) {
            break;
        }
        const std::size_t distance = next() | static_cast<std::size_t>(next()) << 8U;
        const std::size_t match = length(token & 15U) + 4;
        if (distance == 0 || distance > out || match > target.size() - out) {
            throw std::runtime_error("compressed segment is damaged");
        }
        for (std::size_t end = out + match; out < end; ++out) {
            target[out] = target[out - distance];
        }
    }
    if (out != target.size()) {
        throw std::runtime_error("compressed segment has the wrong size");
    }
}

} // namespace

std::uint32_t ProgramImage::memory_size() const {
    const std::uint32_t end = data.offset + data.size + bss_size;
    return (end + kPageSize - 1) & ~(kPageSize - 1);
}

ProgramImage unpack_program(std::string name, std::span<const std::uint8_t> file) {
    try {
        if (read<std::uint32_t>(file, 0) != kNsoMagic) {
            throw std::runtime_error("not a program module");
        }
        ProgramImage image;
        const auto flags = read<std::uint32_t>(file, 0xC);
        const std::array<ProgramImage::Segment*, 3> segments = {&image.text, &image.read_only, &image.data};
        for (std::size_t index = 0; index < segments.size(); ++index) {
            const std::size_t header = 0x10 + index * 0x10;
            const auto file_offset = read<std::uint32_t>(file, header);
            segments[index]->offset = read<std::uint32_t>(file, header + 4);
            segments[index]->size = read<std::uint32_t>(file, header + 8);
            const auto stored = read<std::uint32_t>(file, 0x60 + index * 4);
            if (file_offset > file.size() || stored > file.size() - file_offset) {
                throw std::runtime_error("file ends early");
            }
            const std::size_t end = std::size_t{segments[index]->offset} + segments[index]->size;
            image.bytes.resize(std::max(image.bytes.size(), end));
            const std::span target(image.bytes.data() + segments[index]->offset, segments[index]->size);
            if ((flags >> index & 1U) != 0) {
                decompress(file.subspan(file_offset, stored), target);
            } else {
                std::memcpy(target.data(), file.data() + file_offset, target.size());
            }
        }
        image.bss_size = read<std::uint32_t>(file, 0x3C);
        for (std::size_t index = 0; index < 20; ++index) {
            image.build_id += std::format("{:02x}", file[0x40 + index]);
        }
        image.name = std::move(name);
        return image;
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(std::format("module {}: {}", name, error.what()));
    }
}

std::unordered_map<std::string_view, std::uint32_t> ProgramImage::exports() const {
    enum Tag : std::uint64_t { Hash = 4, Strings = 5, Symbols = 6 };
    struct Symbol {
        std::uint32_t name;
        std::uint8_t info;
        std::uint8_t other;
        std::uint16_t section;
        std::uint64_t value;
        std::uint64_t size;
    };
    const auto header = read<std::uint32_t>(bytes, 4);
    std::size_t dynamic = header + static_cast<std::size_t>(read<std::int32_t>(bytes, header + 4));
    std::uint64_t hash = 0;
    std::uint64_t strings = 0;
    std::uint64_t symbols = 0;
    for (;; dynamic += 16) {
        const auto tag = read<std::uint64_t>(bytes, dynamic);
        const auto value = read<std::uint64_t>(bytes, dynamic + 8);
        if (tag == 0) {
            break;
        }
        hash = tag == Hash ? value : hash;
        strings = tag == Strings ? value : strings;
        symbols = tag == Symbols ? value : symbols;
    }
    std::unordered_map<std::string_view, std::uint32_t> found;
    const auto count = read<std::uint32_t>(bytes, hash + 4);
    for (std::uint32_t index = 1; index < count; ++index) {
        const auto symbol = read<Symbol>(bytes, symbols + index * sizeof(Symbol));
        if (symbol.section != 0) {
            found.emplace(reinterpret_cast<const char*>(bytes.data() + strings + symbol.name), static_cast<std::uint32_t>(symbol.value));
        }
    }
    return found;
}

ProgramMetadata parse_metadata(std::span<const std::uint8_t> file) {
    if (read<std::uint32_t>(file, 0) != kMetaMagic) {
        throw std::runtime_error("main.npdm is not program metadata");
    }
    ProgramMetadata metadata;
    metadata.main_priority = file[0xE];
    metadata.main_core = file[0xF];
    metadata.system_resource_size = read<std::uint32_t>(file, 0x14);
    metadata.main_stack_size = read<std::uint32_t>(file, 0x1C);
    const auto access_control = read<std::uint32_t>(file, 0x70);
    metadata.program_id = read<std::uint64_t>(file, access_control + 0x10);
    std::size_t entry = access_control + read<std::uint32_t>(file, access_control + 0x28);
    const std::size_t end = std::min<std::size_t>(entry + read<std::uint32_t>(file, access_control + 0x2C), file.size());
    while (entry < end) {
        constexpr std::uint8_t kLengthBits = 7;
        constexpr std::uint8_t kProvidesService = 0x80;
        const std::uint8_t control = file[entry++];
        const std::size_t length = std::min<std::size_t>((control & kLengthBits) + 1U, end - entry);
        if ((control & kProvidesService) == 0) {
            metadata.services.emplace_back(reinterpret_cast<const char*>(file.data() + entry), length);
        }
        entry += length;
    }
    return metadata;
}

} // namespace switchport::loader
