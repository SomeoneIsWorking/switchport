#include "switchport/nvn/shader_trial.h"

#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/gpu_device.h"
#include "switchport/nvn/shader_history.h"
#include "switchport/nvn/shaders.h"
#include "switchport/nvn/trial_bench.h"

#include <lucent/log.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <exception>
#include <format>
#include <iterator>
#include <span>
#include <stdexcept>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

namespace switchport::nvn {

namespace {

constexpr std::chrono::seconds kLongestTrial{90};
constexpr std::array<const char *, 1> kInstanceExtensions = {VK_KHR_SURFACE_EXTENSION_NAME};
constexpr std::size_t kMakers = 4;

/// The card as the renderer opens it, with small work of each kind.
class OpenedCard final : public TrialCard {
public:
  explicit OpenedCard(std::span<const RecordedShader> shaders) : shaders_(shaders) {
    if (device_.shader_use() != ShaderUse::Objects) {
      throw std::runtime_error("its driver has no shader objects");
    }
    bench_ = std::make_unique<TrialBench>(device_, layout_);
  }
  ~OpenedCard() override {
    device_.wait_idle();
    for (const auto &variant : made_) {
      store_.destroy(*variant);
    }
  }
  OpenedCard(const OpenedCard &) = delete;
  OpenedCard &operator=(const OpenedCard &) = delete;

  void make(std::size_t shader) override {
    const RecordedShader &from = shaders_[shader];
    made_.push_back(store_.translate(from.code, from.state, from.slots));
  }

  std::optional<TrialWork> lost_with() override {
    return bench_->lost_with();
  }

  std::optional<TrialWork> lost_while_making(std::size_t count) override {
    std::atomic<std::size_t> next = 0;
    std::atomic<std::size_t> making = kMakers;
    std::array<std::vector<std::unique_ptr<ShaderVariant>>, kMakers> made;
    std::optional<TrialWork> lost;
    {
      std::vector<std::jthread> makers;
      makers.reserve(kMakers);
      for (auto &mine : made) {
        makers.emplace_back([&](const std::stop_token &stop) {
          for (std::size_t shader = next++; shader < count && !stop.stop_requested(); shader = next++) {
            const RecordedShader &from = shaders_[shader];
            mine.push_back(store_.translate(from.code, from.state, from.slots));
          }
          --making;
        });
      }
      while (!lost && making != 0) {
        lost = lost_with();
      }
      for (std::jthread &maker : makers) {
        maker.request_stop();
      }
    }
    for (auto &each : made) {
      std::ranges::move(each, std::back_inserter(made_));
    }
    return lost ? lost : lost_with();
  }

private:
  std::span<const RecordedShader> shaders_;
  GpuDevice device_{kInstanceExtensions, ShaderUse::Objects};
  DescriptorLayout layout_{device_};
  ShaderStore store_{device_, layout_};
  std::vector<std::unique_ptr<ShaderVariant>> made_;
  std::unique_ptr<TrialBench> bench_;
};

} // namespace

TrialResult try_shaders(std::size_t count,
                        const std::function<std::unique_ptr<TrialCard>()> &open_card,
                        std::chrono::seconds limit) {
  TrialResult result;
  const auto end = std::chrono::steady_clock::now() + limit;
  {
    const std::unique_ptr<TrialCard> card = open_card();
    result.lost_without = card->lost_with();
    while (!result.lost_without && !result.harmful && result.made < count && std::chrono::steady_clock::now() < end) {
      const std::size_t shader = result.made++;
      card->make(shader);
      if (card->lost_with()) {
        result.harmful = shader;
      }
    }
  }
  if (result.harmful) {
    const std::unique_ptr<TrialCard> card = open_card();
    card->make(*result.harmful);
    result.alone = card->lost_with().has_value();
  } else if (!result.lost_without && result.made == count) {
    result.lost_while_making = open_card()->lost_while_making(count);
  }
  return result;
}

std::string find_cause_of_loss(const std::filesystem::path &shaders) {
  const std::vector<RecordedShader> recorded = read_shaders(shaders);
  lucent::info(
      "trial", "looking for what loses the graphics card with shader objects, {} shaders to try", recorded.size());
  try {
    const TrialResult result = try_shaders(
        recorded.size(),
        [&recorded] {
          return std::make_unique<OpenedCard>(recorded);
        },
        kLongestTrial);
    if (result.lost_without) {
      return std::format("{} loses the card without any of the game's shaders", name_of(*result.lost_without));
    }
    if (result.harmful) {
      const ShaderCode &code = recorded.at(*result.harmful).code;
      return std::format("shader {:016x} loses the card by being there ({}; stage {}, {} bytes, number {} of {})",
                         code.hash,
                         result.alone ? "also alone" : "not alone",
                         static_cast<int>(code.stage),
                         code.code.size(),
                         result.made,
                         recorded.size());
    }
    if (result.lost_while_making) {
      return std::format("{} loses the card while shaders are made", name_of(*result.lost_while_making));
    }
    return std::format("none of {} shaders loses the card, {} tried", recorded.size(), result.made);
  } catch (const std::exception &error) {
    return std::format("the card cannot be tried: {}", error.what());
  }
}

} // namespace switchport::nvn
