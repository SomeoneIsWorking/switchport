#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace switchport::nvn {

/// What the trial has the card do, each by itself.
enum class TrialWork : std::uint8_t {
  WriteBuffer,
  WriteImage,
  Draw,
  /// A shader with more memory of its own than fits in registers.
  Spill,
  /// The same as `WriteBuffer` in memory the program and the card share.
  WriteShared,
};

/// A freshly opened graphics card that shaders are made on.
class TrialCard {
public:
  TrialCard() = default;
  virtual ~TrialCard() = default;
  TrialCard(const TrialCard &) = delete;
  TrialCard &operator=(const TrialCard &) = delete;

  /// Makes the shader and never uses it.
  virtual void make(std::size_t shader) = 0;
  /// Works with shaders of the trial's own; the kind of work that loses the card, or nothing.
  virtual std::optional<TrialWork> lost_with() = 0;
  /// The same while the first `count` shaders are made on other threads.
  virtual std::optional<TrialWork> lost_while_making(std::size_t count) = 0;
};

struct TrialResult {
  /// The work that loses the card without any of the shaders.
  std::optional<TrialWork> lost_without;
  std::size_t made = 0;
  /// The shader after which the card was lost, and whether it does that alone.
  std::optional<std::size_t> harmful;
  bool alone = false;
  /// The work that loses the card while all shaders are made, when none does it by being there.
  std::optional<TrialWork> lost_while_making;
};

/// Finds the shader whose making loses the card. Windows stops for good after five losses in a minute, so it takes two
/// at most.
[[nodiscard]] TrialResult try_shaders(std::size_t count,
                                      const std::function<std::unique_ptr<TrialCard>()> &open_card,
                                      std::chrono::seconds limit);

/// Tries the shaders in a player's file and returns, for the log and the player, what loses the card. Only while
/// nothing else in the program has the graphics card open.
[[nodiscard]] std::string find_cause_of_loss(const std::filesystem::path &shaders);

} // namespace switchport::nvn
