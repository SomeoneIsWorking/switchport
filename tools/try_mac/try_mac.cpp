// Tells what a Mac lets a console's ARM64 code do when it runs as it is: free addresses, x18, code made while running,
// and Apple's hypervisor. Needs no game. `docs/try-mac.md` has the answers so far.

#include "shared_space.h"
#include "virtual_core.h"
#include "vulkan_layer.h"

#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <string>

namespace try_mac {

namespace {

constexpr std::uint64_t kSpaceEnd = 0x8000000000;

std::string read_name(const char *key) {
  std::array<char, 128> text{};
  std::size_t size = text.size() - 1;
  return sysctlbyname(key, text.data(), &size, nullptr, 0) == 0 ? text.data() : "unknown";
}

void show_machine() {
  std::printf("%s, macOS %s, pages of %d bytes\n",
              read_name("machdep.cpu.brand_string").c_str(),
              read_name("kern.osproductversion").c_str(),
              getpagesize());
}

/// What already lies in the 39 bits of addresses a console's program has.
void show_taken() {
  mach_vm_address_t address = 0;
  std::printf("taken below %#llx:\n", static_cast<unsigned long long>(kSpaceEnd));
  while (address < kSpaceEnd) {
    mach_vm_size_t size = 0;
    vm_region_submap_info_64 info{};
    mach_msg_type_number_t count = VM_REGION_SUBMAP_INFO_COUNT_64;
    natural_t depth = 0;
    if (mach_vm_region_recurse(
            mach_task_self(), &address, &size, &depth, reinterpret_cast<vm_region_recurse_info_t>(&info), &count) !=
            KERN_SUCCESS ||
        address >= kSpaceEnd) {
      break;
    }
    std::printf("  %#13llx + %#llx, protection %d, tag %u\n", address, size, info.protection, info.user_tag);
    address += size;
  }
}

/// Whether the places the port gives a program can be had; nothing that is there is replaced.
void try_places() {
  struct Place {
    const char *name;
    std::uint64_t base, size;
  };
  for (const Place &place : {Place{"code", 0x80000000, 0x20000000},
                             Place{"code above 4 GB", 0x200000000, 0x20000000},
                             Place{"alias", 0x1000000000, 0x1000000000},
                             Place{"heap", 0x2000000000, 0x180000000},
                             Place{"stacks", 0x3000000000, 0x80000000},
                             Place{"thread-local", 0x3100000000, 0x1000000}}) {
    void *const got = mmap(
        reinterpret_cast<void *>(place.base), place.size, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    if (got == MAP_FAILED) {
      std::printf(
          "%s at %#llx: refused, %s\n", place.name, static_cast<unsigned long long>(place.base), std::strerror(errno));
      continue;
    }
    std::printf("%s at %#llx: %s\n",
                place.name,
                static_cast<unsigned long long>(place.base),
                reinterpret_cast<std::uint64_t>(got) == place.base ? "free" : "taken");
    munmap(got, place.size);
  }
}

/// Code written while running, first as a translator writes it, then as a loaded program is.
void try_written_code() {
  constexpr std::array<std::uint32_t, 2> kCode{0xD2800540U, 0xD65F03C0U}; // mov x0, #42; ret
  const std::size_t size = static_cast<std::size_t>(getpagesize());
  const auto runs = [&](void *code) {
    sys_icache_invalidate(code, kCode.size() * 4);
    return reinterpret_cast<int (*)()>(code)() == 42;
  };
  void *const jit = mmap(nullptr, size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANON | MAP_JIT, -1, 0);
  if (jit == MAP_FAILED) {
    std::printf("MAP_JIT: refused, %s\n", std::strerror(errno));
  } else {
    pthread_jit_write_protect_np(0);
    std::memcpy(jit, kCode.data(), kCode.size() * 4);
    pthread_jit_write_protect_np(1);
    std::printf("MAP_JIT: %s\n", runs(jit) ? "runs" : "wrong result");
    munmap(jit, size);
  }
  void *const plain = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  std::memcpy(plain, kCode.data(), kCode.size() * 4);
  if (mprotect(plain, size, PROT_READ | PROT_EXEC) != 0) {
    std::printf("written, then made executable: refused, %s\n", std::strerror(errno));
  } else {
    std::printf("written, then made executable: %s\n", runs(plain) ? "runs" : "wrong result");
  }
  munmap(plain, size);
}

struct Kept {
  std::uint64_t lost = 0;
  std::uint64_t last = 0;
};

/// Keeps a value in x18 for `ticks` of the system counter and counts how often it was gone. Calls nothing.
Kept hold_x18(std::uint64_t ticks) {
  Kept kept;
  asm volatile("mrs x9, cntvct_el0\n"
               "add x9, x9, %[ticks]\n"
               "mov x10, #0x1818\n"
               "mov x18, x10\n"
               "1: cmp x18, x10\n"
               "b.eq 2f\n"
               "add %[lost], %[lost], #1\n"
               "mov %[last], x18\n"
               "mov x18, x10\n"
               "2: mrs x11, cntvct_el0\n"
               "cmp x11, x9\n"
               "b.lo 1b\n"
               : [lost] "+r"(kept.lost), [last] "+r"(kept.last)
               : [ticks] "r"(ticks)
               : "x9", "x10", "x11", "cc");
  return kept;
}

std::uint64_t five_seconds() {
  std::uint64_t frequency = 0;
  asm volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
  return frequency * 5;
}

void show_kept(const Kept &kept) {
  std::printf("  lost %llu times in 5 s, last to %#llx\n",
              static_cast<unsigned long long>(kept.lost),
              static_cast<unsigned long long>(kept.last));
}

using SetOwnX18 = void (*)(bool);

SetOwnX18 find_set_own_x18() {
  return reinterpret_cast<SetOwnX18>(dlsym(RTLD_DEFAULT, "os_set_custom_x18_abi_enabled"));
}

void hold_borrowed_x18() {
  show_kept(hold_x18(five_seconds()));
}

void switch_x18() {
  const SetOwnX18 set_own = find_set_own_x18();
  set_own(true);
  set_own(false);
}

void hold_own_x18() {
  const SetOwnX18 set_own = find_set_own_x18();
  const std::uint64_t ticks = five_seconds();
  set_own(true);
  const Kept kept = hold_x18(ticks);
  set_own(false);
  show_kept(kept);
}

/// Runs a trial in a process of its own, so that one macOS ends does not end the others.
void try_apart(const char *name, void (*trial)()) {
  std::printf("%s:\n", name);
  std::fflush(stdout);
  const pid_t child = fork();
  if (child == 0) {
    trial();
    std::fflush(stdout);
    _exit(0);
  }
  int status = 0;
  waitpid(child, &status, 0);
  if (WIFSIGNALED(status)) {
    std::printf("  ended by signal %d, %s\n", WTERMSIG(status), strsignal(WTERMSIG(status)));
  } else {
    std::printf("  done\n");
  }
}

} // namespace

} // namespace try_mac

int main(int count, char **) {
  if (count > 1) {
    std::puts("try_mac: prints what this Mac lets a console's ARM64 code do; takes no arguments");
    return 0;
  }
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  try_mac::show_machine();
  try_mac::show_taken();
  try_mac::try_places();
  try_mac::try_written_code();
  try_mac::try_apart("x18 as every program has it", try_mac::hold_borrowed_x18);
  if (try_mac::find_set_own_x18() == nullptr) {
    std::puts("x18 for the thread itself: this macOS has no such call");
  } else {
    try_mac::try_apart("x18 for the thread itself, switched on and off", try_mac::switch_x18);
    try_mac::try_apart("x18 for the thread itself, held", try_mac::hold_own_x18);
  }
  try_mac::try_apart("Apple's hypervisor", try_mac::try_virtual_core);
  try_mac::try_apart("The same memory inside and outside of it", try_mac::try_shared_space);
  try_mac::try_apart("Vulkan on Metal", try_mac::show_vulkan_layer);
  return 0;
}
