// What goes between the program's memory and the graphics card's copy of it, with a card that is only a vector.

#include "switchport/memory/host_pages.h"
#include "switchport/nvn/pool_changes.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <vector>

namespace switchport::nvn {

namespace {

constexpr std::uint64_t kSize = 0x100000;

class Checks {
public:
  void equal(const char *what, std::uint64_t is, std::uint64_t wanted) {
    if (is != wanted) {
      std::printf("%s: %#llx, not %#llx\n",
                  what,
                  static_cast<unsigned long long>(is),
                  static_cast<unsigned long long>(wanted));
      failed_ = true;
    }
  }
  [[nodiscard]] bool failed() const {
    return failed_;
  }

private:
  bool failed_ = false;
};

/// A program's pool and a card that runs batches later than they are sent.
class Bench {
public:
  explicit Bench(bool told)
      : memory_(reinterpret_cast<std::uint8_t *>(memory::host::allocate(kSize))), // NOLINT(performance-no-int-to-ptr)
        card_(kSize, 0xEE), changes_(memory_, kSize, told) {}
  ~Bench() {
    memory::host::unreserve(reinterpret_cast<std::uint64_t>(memory_), kSize);
  }
  Bench(const Bench &) = delete;
  Bench &operator=(const Bench &) = delete;

  void program_writes(std::uint64_t at, std::uint32_t value, bool flushes = true) {
    std::memcpy(memory_ + at, &value, sizeof(value));
    if (flushes) {
      changes_.program_wrote(at, sizeof(value));
    }
  }
  [[nodiscard]] std::uint32_t program_sees(std::uint64_t at) const {
    return word(memory_ + at);
  }
  [[nodiscard]] std::uint32_t card_sees(std::uint64_t at) const {
    return word(card_.data() + at);
  }
  [[nodiscard]] PoolChanges &changes() {
    return changes_;
  }

  /// Sends a batch in which the card writes one value, at a place `will_write` was told of.
  std::uint64_t send(std::uint64_t at = kSize, std::uint32_t value = 0) {
    std::uint64_t bytes = 0;
    for (const PoolChanges::Range &each : changes_.take_changes()) {
      std::memcpy(card_.data() + each.begin, changes_.card_bytes() + each.begin, each.end - each.begin);
      bytes += each.end - each.begin;
    }
    if (at < kSize) {
      std::memcpy(card_.data() + at, &value, sizeof(value));
    }
    std::vector<std::vector<std::uint8_t>> &results = sent_.emplace_back();
    for (const PoolChanges::Written &each : changes_.take_writes()) {
      results.emplace_back(card_.data() + each.range.begin, card_.data() + each.range.end);
    }
    return bytes;
  }
  /// The oldest batch is done.
  void finish() {
    for (const std::vector<std::uint8_t> &each : sent_.front()) {
      changes_.bring_back(each);
    }
    sent_.pop_front();
  }

private:
  [[nodiscard]] static std::uint32_t word(const std::uint8_t *at) {
    std::uint32_t value = 0;
    std::memcpy(&value, at, sizeof(value));
    return value;
  }

  std::uint8_t *memory_;
  std::vector<std::uint8_t> card_;
  PoolChanges changes_;
  std::deque<std::vector<std::vector<std::uint8_t>>> sent_;
};

void only_changes_go_out(Checks &checks) {
  Bench bench(true);
  bench.program_writes(0x5000, 1);
  bench.changes().will_read(0x4000, 0x3000);
  checks.equal("a first use sends whole blocks", bench.send(), 0x3000);
  checks.equal("the card has the first value", bench.card_sees(0x5000), 1);
  bench.changes().will_read(0x4000, 0x3000);
  checks.equal("nothing changed", bench.send(), 0);
  bench.program_writes(0x5000, 2);
  bench.program_writes(0x9000, 3);
  bench.changes().will_read(0x4000, 0x3000);
  checks.equal("one word changed", bench.send(), 4);
  checks.equal("the card has the second value", bench.card_sees(0x5000), 2);
  checks.equal("what no batch used stays", bench.card_sees(0x9000), 0xEEEEEEEE);
  bench.changes().will_read(0x9000, 4);
  bench.send();
  checks.equal("a write is not forgotten until it is used", bench.card_sees(0x9000), 3);
  bench.program_writes(kSize - 4, 4);
  bench.changes().will_read(kSize - 4, 0x10000);
  bench.send();
  checks.equal("a range past the end", bench.card_sees(kSize - 4), 4);
}

void forgotten_flushes_wait_for_a_picture(Checks &checks) {
  Bench bench(true);
  bench.changes().will_read(0, 0x1000);
  bench.send();
  bench.program_writes(0x10, 5, false);
  bench.changes().will_read(0, 0x1000);
  checks.equal("a write without a flush, in the same picture", bench.send(), 0);
  bench.changes().next_picture();
  bench.changes().will_read(0, 0x1000);
  bench.send();
  checks.equal("a write without a flush, in the next picture", bench.card_sees(0x10), 5);
}

void unannounced_writes_are_found(Checks &checks) {
  Bench bench(false);
  bench.changes().will_read(0, 0x2000);
  bench.send();
  bench.program_writes(0x1ffc, 5, false);
  bench.changes().will_read(0, 0x2000);
  checks.equal("a write in uncached memory", bench.send(), 4);
  checks.equal("the card has it", bench.card_sees(0x1ffc), 5);
}

void results_come_back(Checks &checks) {
  using Writes = PoolChanges::Writes;
  Bench bench(true);
  bench.program_writes(0x100, 1);
  bench.program_writes(0x200, 1);
  bench.changes().will_write(0x100, 0x200, Writes::Somewhere);
  bench.send(0x104, 7);
  bench.program_writes(0x200, 2);
  checks.equal("not before the batch is done", bench.program_sees(0x104), 0);
  bench.finish();
  checks.equal("the card's result", bench.program_sees(0x104), 7);
  checks.equal("the program's own newer word stays", bench.program_sees(0x200), 2);
  bench.changes().will_read(0x100, 0x200);
  bench.send();
  bench.finish();
  checks.equal("the newer word goes out", bench.card_sees(0x200), 2);
  checks.equal("the result stays on the card", bench.card_sees(0x104), 7);
}

void results_on_their_way_are_kept(Checks &checks) {
  using Writes = PoolChanges::Writes;
  Bench bench(true);
  bench.changes().will_write(0x100, 0x100, Writes::Somewhere);
  bench.send(0x110, 7);
  // Next to the result, and flushed with it, before the program has it.
  bench.program_writes(0x10c, 3);
  bench.program_writes(0x114, 3);
  bench.changes().will_write(0x100, 0x100, Writes::Somewhere);
  bench.send(0x120, 8);
  checks.equal("the first result is not overwritten", bench.card_sees(0x110), 7);
  checks.equal("its neighbour went out", bench.card_sees(0x114), 3);
  bench.finish();
  checks.equal("the first result", bench.program_sees(0x110), 7);
  // The program takes the result and clears it while the second batch, which left it alone, still runs.
  bench.program_writes(0x110, 0);
  bench.finish();
  checks.equal("the second batch does not bring the first result again", bench.program_sees(0x110), 0);
  checks.equal("the second result", bench.program_sees(0x120), 8);
  checks.equal("the program's words", bench.program_sees(0x10c), 3);
}

void whole_writes_always_come_back(Checks &checks) {
  using Writes = PoolChanges::Writes;
  Bench bench(true);
  bench.changes().will_write(0x40, 4, Writes::Whole);
  bench.send(0x40, 1);
  bench.finish();
  bench.program_writes(0x40, 0, false);
  bench.changes().will_write(0x40, 4, Writes::Whole);
  bench.send(0x40, 1);
  bench.finish();
  checks.equal("the same value again, after a reset that was not flushed", bench.program_sees(0x40), 1);
}

} // namespace

} // namespace switchport::nvn

int main() {
  using namespace switchport::nvn;
  Checks checks;
  only_changes_go_out(checks);
  forgotten_flushes_wait_for_a_picture(checks);
  unannounced_writes_are_found(checks);
  results_come_back(checks);
  results_on_their_way_are_kept(checks);
  whole_writes_always_come_back(checks);
  return checks.failed() ? 1 : 0;
}
