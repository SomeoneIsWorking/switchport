// Finds the shader that loses a graphics card, on cards that are lost by rules known here. With a player's file of
// shaders as argument it tries those on the real card and prints what goes to a player's log.

#include "switchport/nvn/shader_trial.h"

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace switchport::nvn {

namespace {

constexpr std::size_t kShaders = 40;
constexpr std::chrono::seconds kLongEnough{60};

using Shaders = std::set<std::size_t>;
/// Whether a card with these shaders still works.
using Rule = std::function<bool(const Shaders &)>;

struct Counts {
  int losses = 0;
  int made_at_once = 0;
  bool lost_at_once = false;
};

class RuledCard final : public TrialCard {
public:
  RuledCard(Rule rule, Counts &counts) : rule_(std::move(rule)), counts_(counts) {}
  void make(std::size_t shader) override {
    made_.insert(shader);
  }
  std::optional<TrialWork> lost_with() override {
    if (rule_(made_)) {
      return std::nullopt;
    }
    ++counts_.losses;
    return TrialWork::Draw;
  }
  std::optional<TrialWork> lost_while_making(std::size_t count) override {
    ++counts_.made_at_once;
    return count == kShaders && counts_.lost_at_once ? std::optional(TrialWork::WriteImage) : std::nullopt;
  }

private:
  Rule rule_;
  Counts &counts_;
  Shaders made_;
};

bool holds(bool result, const char *what) {
  std::printf("%s: %s\n", result ? "holds" : "FAILS", what);
  return result;
}

TrialResult try_on(const Rule &rule, Counts &counts, std::chrono::seconds limit = kLongEnough) {
  return try_shaders(
      kShaders,
      [&] {
        return std::make_unique<RuledCard>(rule, counts);
      },
      limit);
}

bool run_all() {
  Counts counts;
  const TrialResult one = try_on(
      [](const Shaders &made) {
        return !made.contains(17);
      },
      counts);
  bool all = holds(!one.lost_without && one.harmful == 17 && one.alone && counts.losses == 2, "one shader is found");
  counts = {};
  const TrialResult pair = try_on(
      [](const Shaders &made) {
        return !(made.contains(3) && made.contains(20));
      },
      counts);
  all = holds(pair.harmful == 20 && !pair.alone && counts.losses == 1, "a shader that needs another is found") && all;
  counts = {};
  const TrialResult none = try_on(
      [](const Shaders &) {
        return true;
      },
      counts);
  all = holds(!none.lost_without && !none.harmful && none.made == kShaders && !none.lost_while_making &&
                  counts.made_at_once == 1,
              "harmless shaders are all tried") &&
        all;
  counts = {.lost_at_once = true};
  const TrialResult making = try_on(
      [](const Shaders &) {
        return true;
      },
      counts);
  all = holds(!making.harmful && making.lost_while_making == TrialWork::WriteImage,
              "a loss while shaders are made is found") &&
        all;
  const TrialResult broken = try_on(
      [](const Shaders &) {
        return false;
      },
      counts);
  all = holds(broken.lost_without && broken.made == 0, "a card that is lost without shaders is told apart") && all;
  const TrialResult late = try_on(
      [](const Shaders &) {
        return true;
      },
      counts,
      std::chrono::seconds(0));
  return holds(!late.harmful && late.made == 0, "the trial ends in time") && all;
}

} // namespace

} // namespace switchport::nvn

int main(int count, char **arguments) {
  if (count > 1) {
    std::printf("%s\n", switchport::nvn::find_cause_of_loss(arguments[1]).c_str());
    return 0;
  }
  return switchport::nvn::run_all() ? 0 : 1;
}
