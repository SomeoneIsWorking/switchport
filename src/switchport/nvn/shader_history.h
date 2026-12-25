#pragma once

#include "switchport/history/files.h"
#include "switchport/history/record_file.h"
#include "switchport/nvn/shaders.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace switchport::nvn {

/// What went into one translation.
struct RecordedShader {
  ShaderCode code;
  ShaderState state;
  SlotKinds slots;
};
/// All translations of a player's file, in the order they were made.
[[nodiscard]] std::vector<RecordedShader> read_shaders(const std::filesystem::path &file);

/// Translates the shaders that earlier runs drew with, in the background, and writes down those this run adds.
/// What is kept is what went into a translation, so that a newer translator starts from the same. The records that come
/// with the port have no code: they wait until the program loads theirs.
class ShaderHistory {
public:
  using Variants = std::vector<std::unique_ptr<ShaderVariant>>;
  /// Called on threads of low priority.
  using Translate =
      std::function<std::unique_ptr<ShaderVariant>(const ShaderCode &, const ShaderState &, const BoundSlots &)>;

  ShaderHistory(const history::Files &files, Translate translate);

  /// The program loaded a shader, which stays where it is: prepares it as other players' runs needed it.
  void loaded(const ShaderCode &code);
  /// What is ready by now for the shader with this hash, each once.
  [[nodiscard]] Variants take(std::uint64_t hash);
  void add(const ShaderCode &code, const ShaderVariant &variant, const SlotKinds &slots);
  /// Stops preparing; returns what nobody took.
  [[nodiscard]] Variants end();

private:
  struct Job {
    history::Record record;
    /// Null when the record has the code itself.
    const ShaderCode *code = nullptr;
  };
  void work(const std::stop_token &stop);
  void prepare(const Job &job);
  /// Unless the player's file has it.
  void write(std::uint64_t identity, const history::Record &record);

  history::RecordFile file_;
  Translate translate_;
  std::mutex mutex_;
  std::condition_variable_any more_;
  std::deque<Job> jobs_;
  /// Records that came with the port, by the hash of the shader they wait for.
  std::unordered_map<std::uint64_t, std::vector<history::Record>> shipped_;
  /// Identities in this player's file.
  std::unordered_set<std::uint64_t> written_;
  std::unordered_map<std::uint64_t, Variants> prepared_;
  /// The last member: the threads use the others.
  std::vector<std::jthread> threads_;
};

} // namespace switchport::nvn
