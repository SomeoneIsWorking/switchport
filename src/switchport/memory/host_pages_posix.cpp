#include "switchport/memory/host_pages.h"

#include <cerrno>
#include <format>
#include <system_error>

#include <sys/mman.h>

namespace switchport::memory::host {

namespace {

void *pointer(std::uint64_t address) {
  return reinterpret_cast<void *>(address); // NOLINT(performance-no-int-to-ptr): guest addresses are host addresses
}

void check(bool ok, const char *action, std::uint64_t base, std::uint64_t size) {
  if (!ok) {
    throw std::system_error(errno, std::generic_category(), std::format("{} {:#x}+{:#x}", action, base, size));
  }
}

void map_empty(std::uint64_t base, std::uint64_t size, int placement) {
  void *mapped = mmap(pointer(base), size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | placement, -1, 0);
  check(mapped == pointer(base), "reserve", base, size);
}

} // namespace

std::vector<Reservation> reserve(std::uint64_t base, std::uint64_t size) {
  map_empty(base, size, MAP_FIXED_NOREPLACE);
  return {{.base = base, .size = size}};
}

void commit(std::uint64_t base, std::uint64_t size) {
  check(mprotect(pointer(base), size, PROT_READ | PROT_WRITE) == 0, "commit", base, size);
}

void decommit(std::uint64_t base, std::uint64_t size) {
  map_empty(base, size, MAP_FIXED);
}

void protect(std::uint64_t base, std::uint64_t size, bool read, bool write) {
  const auto flags = static_cast<int>((read ? unsigned{PROT_READ} : 0U) | (write ? unsigned{PROT_WRITE} : 0U));
  check(mprotect(pointer(base), size, flags) == 0, "protect", base, size);
}

void move(std::uint64_t destination, std::uint64_t source, std::uint64_t size) {
  void *moved = mremap(pointer(source), size, size, MREMAP_MAYMOVE | MREMAP_FIXED, pointer(destination));
  check(moved == pointer(destination), "move", source, size);
  map_empty(source, size, MAP_FIXED);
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
