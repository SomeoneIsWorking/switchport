#pragma once

#include "switchport/history/background_work.h"
#include "switchport/history/files.h"
#include "switchport/history/record_file.h"
#include "switchport/nvn/shader_foresight.h"
#include "switchport/nvn/shaders.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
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
/// with the port have no code: they wait until the program loads theirs. What no run drew with yet is prepared after
/// that, for what `ShaderForesight` expects, as soon as the program puts it together.
class ShaderHistory {
public:
  using Variants = std::vector<std::unique_ptr<ShaderVariant>>;
  /// Called on threads of low priority.
  using Translate =
      std::function<std::unique_ptr<ShaderVariant>(const ShaderCode &, const ShaderState &, const BoundSlots &)>;

  /// Translates for what `ShaderForesight` expects; null when that cannot be told.
  using Foresee = std::function<std::unique_ptr<ShaderVariant>(const ShaderCode &, const ShaderState &, SlotKinds &)>;

  /// Called for every translation once it has its identity, on any thread.
  using Ready = std::function<void(const ShaderVariant &)>;

  /// The identities of shaders that will be drawn with together, by stage, 0 for one that is not used.
  using Together = std::function<void(const std::array<std::uint64_t, kStages> &)>;

  struct Calls {
    Translate translate;
    /// Empty to prepare only what runs drew with.
    Foresee foresee;
    /// These may be empty.
    Ready ready;
    Together together;
  };

  ShaderHistory(const history::Files &files, Calls calls);

  /// The program loaded a shader, which stays where it is: prepares it as other players' runs needed it.
  void loaded(const ShaderCode &code);
  /// The program put shaders together, all loaded before.
  void joined(const ProgramInfo &program);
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
  void foresee(const ProgramInfo &program);
  /// Of a translation with these outputs left out, prepared now if there is none; 0 when it cannot be.
  [[nodiscard]] std::uint64_t foresee(const ShaderCode &code, const ShaderCode *next);

  struct Known {
    std::uint64_t identity = 0;
    ShaderState state;
  };

  history::RecordFile file_;
  Calls calls_;
  ShaderForesight foresight_;
  std::mutex mutex_;
  /// All that runs drew with, this one included, by the hash of the shader.
  std::unordered_map<std::uint64_t, std::vector<Known>> known_;
  /// Identities of what was foreseen or is being, by the hash and the outputs left out.
  std::map<std::pair<std::uint64_t, VaryingMask>, std::shared_future<std::uint64_t>> foreseen_;
  /// Records that came with the port, by the hash of the shader they wait for.
  std::unordered_map<std::uint64_t, std::vector<history::Record>> shipped_;
  /// Identities in this player's file.
  std::unordered_set<std::uint64_t> written_;
  std::unordered_map<std::uint64_t, Variants> prepared_;
  /// The last member: its threads use the others.
  history::BackgroundWork work_;
};

} // namespace switchport::nvn
