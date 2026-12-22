#pragma once

#include <cstdint>

namespace switchport::memory::host {

/// Reserves address space at exactly this address; throws when something else is there.
void reserve(std::uint64_t base, std::uint64_t size);
void commit(std::uint64_t base, std::uint64_t size);
void decommit(std::uint64_t base, std::uint64_t size);
/// Guest code is only ever read by the host, so execute permission maps to read.
void protect(std::uint64_t base, std::uint64_t size, bool read, bool write);
void move(std::uint64_t destination, std::uint64_t source, std::uint64_t size);
/// Readable and writable memory anywhere, zeroed; give it back with `unreserve`.
std::uint64_t allocate(std::uint64_t size);
void unreserve(std::uint64_t base, std::uint64_t size);

} // namespace switchport::memory::host
