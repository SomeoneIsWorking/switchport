#pragma once

#include "switchport/history/record_file.h"
#include "switchport/nvn/shaders.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace switchport::nvn {

/// Translates the shaders that earlier runs drew with, in the background, and writes down those this run adds.
/// What is kept is what went into a translation, so that a newer translator starts from the same.
class ShaderHistory {
public:
  using Variants = std::vector<std::unique_ptr<ShaderVariant>>;
  /// Called on threads of low priority.
  using Translate =
      std::function<std::unique_ptr<ShaderVariant>(const ShaderCode &, const ShaderState &, const BoundSlots &)>;

  ShaderHistory(const std::filesystem::path &file, Translate translate);

  /// What is ready by now for the shader with this hash, each once.
  [[nodiscard]] Variants take(std::uint64_t hash);
  void add(const ShaderCode &code, const ShaderVariant &variant, const SlotKinds &slots);
  /// Stops preparing; returns what nobody took.
  [[nodiscard]] Variants end();

private:
  void prepare(const std::stop_token &stop);

  history::RecordFile file_;
  Translate translate_;
  std::vector<history::Record> records_;
  std::unordered_set<std::uint64_t> written_;
  std::atomic<std::size_t> next_ = 0;
  std::mutex mutex_;
  std::unordered_map<std::uint64_t, Variants> prepared_;
  /// The last member: the threads use the others.
  std::vector<std::jthread> threads_;
};

} // namespace switchport::nvn
