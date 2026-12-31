#include "switchport/memory/host_pages.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <format>
#include <system_error>

#include <sys/mman.h>

namespace switchport::memory::host {

namespace {

/// macOS holds 0x1000000000 to 0x7000000000 for itself and puts its libraries below; the rest of the console's 39 bits
/// is free. The first gigabyte stays out, as a virtual machine has 64 GB for this and for pages of the port.
constexpr std::uint64_t kFreeBase = 0x7040000000;
/// A page of an Apple processor, four of the console's.
constexpr std::uint64_t kHostPage = 0x4000;
/// So that giving back memory that was never used does not take much of it first.
constexpr std::uint64_t kReleasedAtOnce = 0x1000000;

void *pointer(std::uint64_t address) {
  return reinterpret_cast<void *>(address); // NOLINT(performance-no-int-to-ptr): guest addresses are host addresses
}

void check(bool ok, const char *action, std::uint64_t base, std::uint64_t size) {
  if (!ok) {
    throw std::system_error(errno, std::generic_category(), std::format("{} {:#x}+{:#x}", action, base, size));
  }
}

constexpr std::uint64_t round_down(std::uint64_t address) {
  return address / kHostPage * kHostPage;
}

constexpr std::uint64_t round_up(std::uint64_t address) {
  return round_down(address + kHostPage - 1);
}

} // namespace

std::vector<Reservation> reserve(std::uint64_t base, std::uint64_t size) {
  const std::uint64_t first = base > kFreeBase ? base : kFreeBase;
  const std::uint64_t left = base + size - first;
  // Without MAP_FIXED nothing that is there is replaced.
  void *mapped = mmap(pointer(first), left, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  check(mapped != MAP_FAILED, "reserve", first, left);
  if (mapped != pointer(first)) {
    munmap(mapped, left);
    errno = EADDRNOTAVAIL;
    check(false, "reserve", first, left);
  }
  return {{.base = first, .size = left}};
}

void commit(std::uint64_t base, std::uint64_t size) {
  const std::uint64_t first = round_down(base);
  const std::uint64_t whole = round_up(base + size) - first;
  check(mprotect(pointer(first), whole, PROT_READ | PROT_WRITE) == 0, "commit", first, whole);
}

void decommit(std::uint64_t base, std::uint64_t size) {
  const std::uint64_t end = base + size;
  const std::uint64_t first = round_up(base);
  const std::uint64_t last = round_down(end);
  if (first >= last) {
    std::memset(pointer(base), 0, size);
    return;
  }
  // The console's pages beside them keep the host pages at both ends.
  std::memset(pointer(base), 0, first - base);
  std::memset(pointer(last), 0, end - last);
  // The virtual machine shares the mapping, so it stays and only its pages go: they come back as zeros or as they are.
  for (std::uint64_t part = first; part < last; part += kReleasedAtOnce) {
    const std::uint64_t bytes = std::min(kReleasedAtOnce, last - part);
    std::memset(pointer(part), 0, bytes);
    check(madvise(pointer(part), bytes, MADV_FREE) == 0, "release", part, bytes);
  }
  check(mprotect(pointer(first), last - first, PROT_NONE) == 0, "decommit", first, last - first);
}

// A host page holds four of the console's, which may differ, so the port itself reaches all of them.
void protect(std::uint64_t /*base*/, std::uint64_t /*size*/, bool /*read*/, bool /*write*/) {}

void move(std::uint64_t destination, std::uint64_t source, std::uint64_t size) {
  commit(destination, size);
  std::memcpy(pointer(destination), pointer(source), size);
  decommit(source, size);
}

std::uint64_t allocate(std::uint64_t size) {
  void *mapped = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  check(mapped != MAP_FAILED, "allocate", 0, size);
  return reinterpret_cast<std::uint64_t>(mapped);
}

void unreserve(std::uint64_t base, std::uint64_t size) {
  munmap(pointer(base), size);
}

} // namespace switchport::memory::host
