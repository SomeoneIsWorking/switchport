#pragma once

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>

namespace switchport::nvn {

/// A freshly opened graphics card that shaders are made on.
class TrialCard {
public:
  TrialCard() = default;
  virtual ~TrialCard() = default;
  TrialCard(const TrialCard &) = delete;
  TrialCard &operator=(const TrialCard &) = delete;

  /// Makes the shader and never uses it.
  virtual void make(std::size_t shader) = 0;
  /// Draws and computes with shaders of the trial's own; false when that loses the card.
  virtual bool works() = 0;
};

struct TrialResult {
  bool works_without = false;
  std::size_t made = 0;
  /// The shader after which the card was lost, and whether it does that alone.
  std::optional<std::size_t> harmful;
  bool alone = false;
};

/// Finds the shader whose making loses the card. Windows stops for good after five losses in a minute, so it takes two
/// at most.
[[nodiscard]] TrialResult try_shaders(std::size_t count,
                                      const std::function<std::unique_ptr<TrialCard>()> &open_card,
                                      std::chrono::seconds limit);

/// Tries the shaders in a player's file and writes to the log which one loses the card. Only while nothing else in the
/// program has the graphics card open.
void report_harmful_shader(const std::filesystem::path &shaders);

} // namespace switchport::nvn
