#pragma once

#include "switchport/history/background_work.h"
#include "switchport/history/files.h"
#include "switchport/history/record_file.h"
#include "switchport/nvn/pipeline_key.h"

#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace switchport::nvn {

/// Makes the pipelines that earlier runs drew with in the background, each once all its shaders are there, and writes
/// down those this run adds.
class PipelineHistory {
public:
  /// Called on threads of low priority.
  using Create = std::function<VkPipeline(const PipelineKey &)>;

  /// Another `use` starts the player's file over: the state in a pipeline differs.
  PipelineHistory(const history::Files &files, std::string_view use, Create create);

  /// The first translation with this identity counts; `outputs` are `ShaderVariant::output_map` of a fragment shader.
  /// Callable from any thread.
  void ready(std::uint64_t identity, VkShaderModule shader, std::uint32_t outputs);
  /// Shaders that will be drawn with together, by stage: once they are there, they are prepared for what others of
  /// their kind were drawn into, after everything that runs drew with. Callable from any thread.
  void together(const std::array<std::uint64_t, kStages> &shaders);
  /// The pipeline when it was prepared, after waiting for one at work. Nothing when the caller has to make it.
  [[nodiscard]] std::optional<VkPipeline> take(const PipelineKey &key);
  /// One that is drawn with. A shader without an identity cannot be found again.
  void add(const PipelineRecord &record);
  /// Stops preparing; returns what nobody took.
  [[nodiscard]] std::vector<VkPipeline> end();
  /// Those taken by now.
  [[nodiscard]] std::size_t taken() const {
    return taken_;
  }

private:
  struct Waiting {
    PipelineRecord record;
    std::size_t missing = 0;
    /// Nobody drew with it, so its state is open.
    bool foreseen = false;
  };
  struct Shader {
    VkShaderModule module = VK_NULL_HANDLE;
    std::uint32_t outputs = 0;
  };
  /// What decides where shaders are drawn into: the stages, and the outputs of the fragment shader.
  using Kind = std::pair<std::uint32_t, std::uint32_t>;
  struct Prepared {
    enum class Step : std::uint8_t { Queued, AtWork, Done };
    Step step = Step::Queued;
    VkPipeline pipeline = VK_NULL_HANDLE;
  };
  void wait_for_shaders(const std::vector<history::Record> &records);
  void prepare(const PipelineKey &key);
  /// These run with the lock.
  void complete(const Waiting &waiting);
  [[nodiscard]] Kind kind_of(const std::array<std::uint64_t, kStages> &shaders) const;
  void learn(const PipelineRecord &record);
  [[nodiscard]] std::vector<PipelineState> usual(const std::array<std::uint64_t, kStages> &shaders) const;

  history::RecordFile file_;
  Create create_;
  std::size_t taken_ = 0;
  std::mutex mutex_;
  std::condition_variable done_;
  std::vector<Waiting> waiting_;
  /// Places in `waiting_` by the shader that is missing.
  std::unordered_map<std::uint64_t, std::vector<std::size_t>> by_shader_;
  std::unordered_map<std::uint64_t, Shader> shaders_;
  /// Shaders by stage that are drawn with together in a record.
  std::set<std::array<std::uint64_t, kStages>> drawn_;
  /// How often shaders of a kind are drawn with a state. A list, because there are few.
  std::map<Kind, std::vector<std::pair<PipelineState, std::uint32_t>>> states_;
  std::unordered_map<PipelineKey, Prepared, PipelineKeyHash> prepared_;
  /// Hashes of the records that are known.
  std::unordered_set<std::uint64_t> known_;
  /// The last member: its threads use the others.
  history::BackgroundWork work_;
};

} // namespace switchport::nvn
