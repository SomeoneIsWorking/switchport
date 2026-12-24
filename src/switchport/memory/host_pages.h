#pragma once

#include <cstdint>
#include <vector>

namespace switchport::memory::host {

struct Reservation {
  std::uint64_t base = 0;
  std::uint64_t size = 0;
};

/// Reserves this address space, in ascending pieces around what the host system has there already.
std::vector<Reservation> reserve(std::uint64_t base, std::uint64_t size);
void commit(std::uint64_t base, std::uint64_t size);
void decommit(std::uint64_t base, std::uint64_t size);
/// Guest code is only ever read by the host, so execute permission maps to read.
void protect(std::uint64_t base, std::uint64_t size, bool read, bool write);
/// The destination gets the content, readable and writable; the source is reserved again.
void move(std::uint64_t destination, std::uint64_t source, std::uint64_t size);
/// Readable and writable memory anywhere, zeroed; give it back with `unreserve`.
std::uint64_t allocate(std::uint64_t size);
/// A whole reservation or allocation.
void unreserve(std::uint64_t base, std::uint64_t size);

} // namespace switchport::memory::host
