#include "switchport/cpu/code_history.h"

#include "switchport/cpu/block_list.h"

#include <lucent/log.h>

#include <SDL3/SDL_thread.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <utility>

namespace switchport::cpu {

namespace {

inline constexpr std::size_t kBatch = 4096;
inline constexpr std::chrono::seconds kLongestUnwritten{5};

/// The game's own threads and the graphics driver's keep the other half.
std::size_t preparing_threads() {
  return std::clamp<std::size_t>(std::thread::hardware_concurrency() / 2, 1, 6);
}

} // namespace

CodeHistory::CodeHistory(const history::Files &files, std::string_view key, Translate translate)
    : file_(files.own, std::string(kBlockFormat).append(key)), translate_(std::move(translate)) {
  if (const auto shipped = history::read_records(files.shipped);
      shipped && shipped->key == history::hash_key(std::string(kBlockFormat).append(key))) {
    for (const history::Record &record : shipped->records) {
      unpack_blocks(record, known_);
    }
  }
  const std::size_t shipped_blocks = known_.size();
  for (const history::Record &record : file_.take_records()) {
    unpack_blocks(record, known_);
  }
  lucent::info("cpu",
               "to translate in advance: {} blocks of code the port knows and {} of earlier runs",
               shipped_blocks,
               known_.size() - shipped_blocks);
  if (!known_.empty()) {
    preparing_ = preparing_threads();
    for (std::size_t i = 0; i < preparing_threads(); ++i) {
      threads_.emplace_back([this](const std::stop_token &stop) {
        prepare(stop);
      });
    }
  }
  threads_.emplace_back([this](const std::stop_token &stop) {
    write_down(stop);
  });
}

void CodeHistory::reached(std::uint64_t location) {
  bool enough = false;
  {
    const std::lock_guard lock(mutex_);
    new_.push_back(location);
    enough = new_.size() == kBatch;
  }
  if (enough) {
    many_new_.notify_one();
  }
}

void CodeHistory::prepare(const std::stop_token &stop) {
  SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
  while (!stop.stop_requested()) {
    const std::size_t next = next_.fetch_add(1);
    if (next >= known_.size()) {
      break;
    }
    translate_(known_[next]);
  }
  if (preparing_.fetch_sub(1) == 1 && !stop.stop_requested()) {
    const auto spent = std::chrono::steady_clock::now() - begin_;
    lucent::info(
        "cpu", "translated them in {} ms", std::chrono::duration_cast<std::chrono::milliseconds>(spent).count());
  }
}

void CodeHistory::write_down(const std::stop_token &stop) {
  SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
  std::vector<std::uint64_t> sorted = known_;
  std::ranges::sort(sorted);
  std::vector<std::uint64_t> batch;
  while (!stop.stop_requested()) {
    batch.clear();
    {
      std::unique_lock lock(mutex_);
      many_new_.wait_for(lock, stop, kLongestUnwritten, [this] {
        return new_.size() >= kBatch;
      });
      batch.swap(new_);
    }
    // A core can be faster than the threads that prepare.
    std::erase_if(batch, [&](std::uint64_t location) {
      return std::ranges::binary_search(sorted, location);
    });
    if (!batch.empty()) {
      file_.append(pack_blocks(std::move(batch)));
    }
  }
}

} // namespace switchport::cpu
