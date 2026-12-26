#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <span>
#include <vector>

namespace switchport::nvn {

/// Keeps a memory pool of the program's and the graphics card's own copy of it alike, where they cannot share memory.
/// Knows what the card has, so that only what the program changed goes there and only what the card changed comes back.
/// Any thread may note the program's writes and take results back; the rest belongs to the renderer's thread.
class PoolChanges {
public:
  /// What the card does to a range.
  enum class Writes : std::uint8_t {
    /// All of its bytes.
    Whole,
    /// A shader may write any of them.
    Somewhere,
  };
  struct Range {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    bool operator==(const Range &) const = default;
  };
  struct Written {
    Range range;
    Writes writes = Writes::Whole;
  };

  /// With `told`, the program says what it wrote before the card uses it, and that is looked at in each batch. What it
  /// forgets to say reaches the card later on the console, once the cache lets go of it; here with the next picture.
  /// Otherwise everything a batch uses is looked at.
  PoolChanges(std::uint8_t *memory, std::uint64_t size, bool told);
  ~PoolChanges();
  PoolChanges(const PoolChanges &) = delete;
  PoolChanges &operator=(const PoolChanges &) = delete;

  void program_wrote(std::uint64_t offset, std::uint64_t size);

  /// The batch being recorded uses the range.
  void will_read(std::uint64_t offset, std::uint64_t size);
  void will_write(std::uint64_t offset, std::uint64_t size, Writes writes);

  /// Everything used from now on is looked at once more, told of or not.
  void next_picture();
  /// Bytes looked at so far.
  [[nodiscard]] std::uint64_t compared() const {
    return compared_;
  }

  /// What the card has to get before the batch runs, in ascending order; the bytes are in `card_bytes`.
  [[nodiscard]] std::vector<Range> take_changes();
  /// What the batch writes. The results are owed from now on, one `bring_back` for each in this order.
  [[nodiscard]] std::vector<Written> take_writes();
  /// The card's bytes as they were after the batch, for the oldest range that is owed.
  void bring_back(std::span<const std::uint8_t> result);

  /// The pool as the card has it, but for writes that did not come back yet.
  [[nodiscard]] const std::uint8_t *card_bytes() const {
    return known_;
  }

private:
  static constexpr std::uint64_t kBlock = 0x1000;
  static constexpr std::uint64_t kWord = 4;

  struct Owed {
    Written written;
    /// For writes somewhere: what words held before the batch that the program changed after it, by offset.
    std::map<std::uint64_t, std::uint32_t> before;
  };

  [[nodiscard]] Range clip(std::uint64_t offset, std::uint64_t size) const;
  void use(const Range &range);
  [[nodiscard]] std::uint64_t block_size(std::uint64_t begin) const {
    return std::min(kBlock, size_ - begin);
  }
  [[nodiscard]] static std::uint32_t word_at(const std::uint8_t *place);
  void compare_block(std::uint64_t begin, std::vector<Range> &changes);
  /// The program changed a word that batches on their way may have written.
  void keep_for_owed(std::uint64_t at);
  [[nodiscard]] bool is_owed(const Range &range) const;
  /// The card wrote these bytes: the program gets them, and they are no change of the program's.
  void take_over(std::uint64_t offset, std::span<const std::uint8_t> bytes);

  std::uint8_t *memory_;
  std::uint64_t size_;
  bool told_;
  std::uint8_t *known_;
  /// A bit for each block.
  std::vector<std::atomic<std::uint64_t>> wrote_;
  std::vector<std::uint64_t> used_;
  std::vector<std::uint64_t> sent_;
  std::vector<std::uint64_t> looked_at_;
  std::uint64_t compared_ = 0;
  /// The words of `used_` that are not all zero lie in here.
  std::uint64_t first_used_;
  std::uint64_t last_used_ = 0;
  std::vector<Written> writes_;
  /// Guards `known_` and `owed_`.
  std::mutex mutex_;
  std::deque<Owed> owed_;
};

} // namespace switchport::nvn
