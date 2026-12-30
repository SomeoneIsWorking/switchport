#pragma once

#include "switchport/history/background_work.h"
#include "switchport/history/files.h"
#include "switchport/history/record_file.h"
#include "switchport/nvn/shaders.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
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

  /// Called for every translation once it has its identity, on any thread.
  using Ready = std::function<void(const ShaderVariant &)>;

  /// `ready` may be empty.
  ShaderHistory(const history::Files &files, Translate translate, Ready ready);

  /// The program loaded a shader, which stays where it is: prepares it as other players' runs needed it.
  void loaded(const ShaderCode &code);
  /// What is ready by now for the shader with this hash, each once.
  [[nodiscard]] Variants take(std::uint64_t hash);
  /// Gives the translation its identity.
  void add(const ShaderCode &code, ShaderVariant &variant, const SlotKinds &slots);
  /// Waits for what is prepared right now and prepares no more.
  void stop();
  /// Stops as well; returns what nobody took.
  [[nodiscard]] Variants end();

private:
  /// `code` is null when the record has it itself.
  void prepare(const history::Record &record, const ShaderCode *code);
  /// Unless the player's file has it.
  void write(std::uint64_t identity, const history::Record &record);

  history::RecordFile file_;
  Translate translate_;
  Ready ready_;
  std::mutex mutex_;
  /// Records that came with the port, by the hash of the shader they wait for.
  std::unordered_map<std::uint64_t, std::vector<history::Record>> shipped_;
  /// Identities in this player's file.
  std::unordered_set<std::uint64_t> written_;
  std::unordered_map<std::uint64_t, Variants> prepared_;
  /// The last member: its threads use the others.
  history::BackgroundWork work_;
};

} // namespace switchport::nvn
