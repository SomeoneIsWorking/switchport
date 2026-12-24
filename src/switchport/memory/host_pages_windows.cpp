#include "switchport/memory/host_pages.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <system_error>

#include <windows.h>

namespace switchport::memory::host {

namespace {

/// Reservations start at multiples of this.
inline constexpr std::uint64_t kGranularity = 0x10000;

void *pointer(std::uint64_t address) {
  return reinterpret_cast<void *>(address); // NOLINT(performance-no-int-to-ptr): guest addresses are host addresses
}

void check(bool ok, const char *action, std::uint64_t base, std::uint64_t size) {
  if (!ok) {
    throw std::system_error(
        static_cast<int>(GetLastError()), std::system_category(), std::format("{} {:#x}+{:#x}", action, base, size));
  }
}

DWORD protection(bool read, bool write) {
  if (write) {
    return PAGE_READWRITE;
  }
  return read ? PAGE_READONLY : PAGE_NOACCESS;
}

} // namespace

std::vector<Reservation> reserve(std::uint64_t base, std::uint64_t size) {
  std::vector<Reservation> pieces;
  const std::uint64_t end = base + size;
  for (std::uint64_t cursor = base; cursor < end;) {
    MEMORY_BASIC_INFORMATION found{};
    check(VirtualQuery(pointer(cursor), &found, sizeof(found)) != 0, "look at", cursor, end - cursor);
    const std::uint64_t next = std::min(end, reinterpret_cast<std::uint64_t>(found.BaseAddress) + found.RegionSize);
    const std::uint64_t first = (cursor + kGranularity - 1) / kGranularity * kGranularity;
    // Another thread may take a piece first; then it is theirs.
    if (found.State == MEM_FREE && first < next &&
        VirtualAlloc(pointer(first), next - first, MEM_RESERVE, PAGE_NOACCESS) != nullptr) {
      pieces.push_back({.base = first, .size = next - first});
    }
    cursor = next;
  }
  return pieces;
}

void commit(std::uint64_t base, std::uint64_t size) {
  check(VirtualAlloc(pointer(base), size, MEM_COMMIT, PAGE_READWRITE) != nullptr, "commit", base, size);
}

void decommit(std::uint64_t base, std::uint64_t size) {
  check(VirtualFree(pointer(base), size, MEM_DECOMMIT) != 0, "decommit", base, size);
}

void protect(std::uint64_t base, std::uint64_t size, bool read, bool write) {
  DWORD before = 0;
  check(VirtualProtect(pointer(base), size, protection(read, write), &before) != 0, "protect", base, size);
}

/// Windows cannot give private pages another address, so the content moves.
void move(std::uint64_t destination, std::uint64_t source, std::uint64_t size) {
  commit(destination, size);
  std::memcpy(pointer(destination), pointer(source), size);
  decommit(source, size);
}

std::uint64_t allocate(std::uint64_t size) {
  void *memory = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  check(memory != nullptr, "allocate", 0, size);
  return reinterpret_cast<std::uint64_t>(memory);
}

void unreserve(std::uint64_t base, std::uint64_t /*size*/) {
  VirtualFree(pointer(base), 0, MEM_RELEASE);
}

} // namespace switchport::memory::host
