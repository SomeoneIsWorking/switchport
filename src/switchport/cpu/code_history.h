#pragma once

#include "switchport/history/files.h"
#include "switchport/history/record_file.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <stop_token>
#include <string_view>
#include <thread>
#include <vector>

namespace switchport::cpu {

/// Translates the blocks that earlier runs reached, in the background, and writes down those this run adds.
class CodeHistory {
public:
  /// Called on threads of low priority.
  using Translate = std::function<void(std::uint64_t location)>;

  CodeHistory(const history::Files &files, std::string_view key, Translate translate);
  ~CodeHistory() = default;
  CodeHistory(const CodeHistory &) = delete;
  CodeHistory &operator=(const CodeHistory &) = delete;

  /// A core reached a block that was not translated yet. Callable from any thread.
  void reached(std::uint64_t location);

private:
  void prepare(const std::stop_token &stop);
  void write_down(const std::stop_token &stop);

  history::RecordFile file_;
  Translate translate_;
  std::vector<std::uint64_t> known_;
  std::atomic<std::size_t> next_ = 0;
  std::atomic<std::size_t> preparing_ = 0;
  std::chrono::steady_clock::time_point begin_ = std::chrono::steady_clock::now();
  std::mutex mutex_;
  std::condition_variable_any many_new_;
  std::vector<std::uint64_t> new_;
  /// The last member: the threads use the others.
  std::vector<std::jthread> threads_;
};

} // namespace switchport::cpu
