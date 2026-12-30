#pragma once

#include "switchport/history/background_work.h"
#include "switchport/history/files.h"
#include "switchport/history/record_file.h"
#include "switchport/nvn/pipeline_key.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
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

  /// The first translation with this identity counts. Callable from any thread.
  void ready(std::uint64_t identity, VkShaderModule shader);
  /// The pipeline when it was prepared, after waiting for one at work. Nothing when the caller has to make it.
  [[nodiscard]] std::optional<VkPipeline> take(const PipelineKey &key);
  /// One that the caller made. A shader without an identity cannot be found again.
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
  };
  struct Prepared {
    enum class Step : std::uint8_t { Queued, AtWork, Done };
    Step step = Step::Queued;
    VkPipeline pipeline = VK_NULL_HANDLE;
  };
  void wait_for_shaders(const std::vector<history::Record> &records);
  void prepare(const PipelineKey &key);

  history::RecordFile file_;
  Create create_;
  std::size_t taken_ = 0;
  std::mutex mutex_;
  std::condition_variable done_;
  std::vector<Waiting> waiting_;
  /// Places in `waiting_` by the shader that is missing.
  std::unordered_map<std::uint64_t, std::vector<std::size_t>> by_shader_;
  std::unordered_map<std::uint64_t, VkShaderModule> shaders_;
  std::unordered_map<PipelineKey, Prepared, PipelineKeyHash> prepared_;
  /// Hashes of the records that are known.
  std::unordered_set<std::uint64_t> known_;
  /// The last member: its threads use the others.
  history::BackgroundWork work_;
};

} // namespace switchport::nvn
