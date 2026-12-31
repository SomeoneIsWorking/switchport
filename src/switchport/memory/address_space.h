#pragma once

#include "switchport/memory/host_pages.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <vector>

namespace switchport::memory {

inline constexpr std::uint64_t kPageSize = 0x1000;

enum class Kind : std::uint8_t {
  Free = 0x00,
  CodeStatic = 0x03,
  CodeMutable = 0x04,
  Heap = 0x05,
  Shared = 0x06,
  Stack = 0x0B,
  ThreadLocal = 0x0C,
  TransferIsolated = 0x0D,
  Transfer = 0x0E,
  Inaccessible = 0x10,
};

enum Permission : std::uint8_t { kNone = 0, kRead = 1, kWrite = 2, kExecute = 4 };

inline constexpr std::uint32_t kAttributeLocked = 1;
inline constexpr std::uint32_t kAttributeDeviceShared = 4;
inline constexpr std::uint32_t kAttributeUncached = 8;

struct Range {
  std::uint64_t base = 0;
  std::uint64_t size = 0;

  [[nodiscard]] std::uint64_t end() const {
    return base + size;
  }
  [[nodiscard]] bool contains(std::uint64_t address, std::uint64_t length) const {
    return address >= base && length <= size && address - base <= size - length;
  }
};

struct Block {
  std::uint64_t base = 0;
  std::uint64_t size = 0;
  Kind kind = Kind::Free;
  std::uint32_t permission = kNone;
  std::uint32_t attribute = 0;
};

/// The guest's 39-bit address space, placed at the same addresses in this process: a guest pointer
/// is a host pointer.
class AddressSpace {
public:
  AddressSpace();
  ~AddressSpace();
  AddressSpace(const AddressSpace &) = delete;
  AddressSpace &operator=(const AddressSpace &) = delete;

  /// Everything a guest may map; it picks addresses for shared memory anywhere in here.
  [[nodiscard]] const Range &whole() const {
    return whole_;
  }
  /// The parts of it this process holds.
  [[nodiscard]] const std::vector<host::Reservation> &reserved() const {
    return reserved_;
  }
  [[nodiscard]] const Range &code() const {
    return code_;
  }
  [[nodiscard]] const Range &alias() const {
    return alias_;
  }
  [[nodiscard]] const Range &heap() const {
    return heap_;
  }
  [[nodiscard]] const Range &stack() const {
    return stack_;
  }
  [[nodiscard]] const Range &thread_local_storage() const {
    return thread_local_;
  }

  /// Backs pages with zeroed memory. Pages already backed keep their content.
  void commit(std::uint64_t base, std::uint64_t size, Kind kind, std::uint32_t permission);
  /// Gives the pages back and forgets their content.
  void release(std::uint64_t base, std::uint64_t size);
  void protect(std::uint64_t base, std::uint64_t size, std::uint32_t permission);
  void set_kind(std::uint64_t base, std::uint64_t size, Kind kind, std::uint32_t permission);
  void set_attribute(std::uint64_t base, std::uint64_t size, std::uint32_t mask, std::uint32_t value);
  /// Moves pages to a new address; the old one becomes inaccessible until they move back.
  void move(std::uint64_t destination, std::uint64_t source, std::uint64_t size, Kind kind);
  void move_back(std::uint64_t destination, std::uint64_t source, std::uint64_t size);

  [[nodiscard]] Block query(std::uint64_t address) const;
  [[nodiscard]] bool is_free(std::uint64_t base, std::uint64_t size) const;
  [[nodiscard]] std::uint64_t committed_bytes() const;
  /// Reads memory without faulting; false when any of it is not mapped.
  [[nodiscard]] bool try_read(std::uint64_t address, void *destination, std::size_t size) const;

private:
  struct State {
    Kind kind = Kind::Free;
    std::uint32_t permission = kNone;
    std::uint32_t attribute = 0;
    bool operator==(const State &) const = default;
    /// Counts toward the program's use of memory; pages that moved away count where they went.
    [[nodiscard]] bool committed() const {
      return kind != Kind::Free && kind != Kind::Inaccessible && (attribute & kAttributeLocked) == 0;
    }
  };

  /// Room for one of the console's regions: at `wanted`, or later where the host system left enough.
  [[nodiscard]] Range room(Range wanted) const;
  void split(std::uint64_t address);
  void merge(std::uint64_t base, std::uint64_t end);
  template <typename Change> void change(std::uint64_t base, std::uint64_t size, Change &&apply);

  mutable std::mutex mutex_;
  std::map<std::uint64_t, State> blocks_;
  std::uint64_t committed_ = 0;
  std::vector<host::Reservation> reserved_;
  Range whole_;
  Range code_;
  Range alias_;
  Range heap_;
  Range stack_;
  Range thread_local_;
};

} // namespace switchport::memory
