#include "switchport/nvn/pipeline_history.h"

#include "switchport/memory/content_hash.h"

#include <lucent/log.h>

#include <algorithm>
#include <cstring>
#include <format>
#include <span>
#include <string>
#include <utility>

namespace switchport::nvn {

namespace {

/// Changes with the layout of a record.
std::string format_key(std::string_view use) {
  return std::format("pipelines 1 {}", use);
}

} // namespace

PipelineHistory::PipelineHistory(const history::Files &files, std::string_view use, Create create)
    : file_(files.own, format_key(use)), create_(std::move(create)) {
  wait_for_shaders(file_.take_records());
  const std::size_t own = waiting_.size();
  if (auto shipped = history::read_records(files.shipped);
      shipped && shipped->key == history::hash_key(format_key(use))) {
    wait_for_shaders(shipped->records);
  }
  lucent::info("shader", "to prepare: {} pipelines of earlier runs, and {} the port knows", own, waiting_.size() - own);
}

void PipelineHistory::wait_for_shaders(const std::vector<history::Record> &records) {
  for (const history::Record &bytes : records) {
    PipelineRecord record;
    if (bytes.size() != sizeof(record) || !known_.insert(memory::content_hash(bytes.data(), bytes.size())).second) {
      continue;
    }
    std::memcpy(static_cast<void *>(&record), bytes.data(), sizeof(record));
    std::size_t missing = 0;
    for (const std::uint64_t shader : record.shaders) {
      if (shader != 0) {
        by_shader_[shader].push_back(waiting_.size());
        ++missing;
      }
    }
    waiting_.push_back({.record = record, .missing = missing});
  }
}

void PipelineHistory::ready(std::uint64_t identity, VkShaderModule shader) {
  const std::lock_guard lock(mutex_);
  if (identity == 0 || shader == VK_NULL_HANDLE || !shaders_.emplace(identity, shader).second) {
    return;
  }
  const auto found = by_shader_.find(identity);
  if (found == by_shader_.end()) {
    return;
  }
  for (const std::size_t place : found->second) {
    Waiting &waiting = waiting_[place];
    if (--waiting.missing != 0) {
      continue;
    }
    PipelineKey key{.state = waiting.record.state};
    std::ranges::transform(waiting.record.shaders, key.shaders.begin(), [this](std::uint64_t each) {
      return each == 0 ? VK_NULL_HANDLE : shaders_.at(each);
    });
    if (prepared_.try_emplace(key).second) {
      work_.add([this, key] {
        prepare(key);
      });
    }
  }
  by_shader_.erase(found);
}

void PipelineHistory::prepare(const PipelineKey &key) {
  {
    const std::lock_guard lock(mutex_);
    const auto found = prepared_.find(key);
    if (found == prepared_.end()) {
      return;
    }
    found->second.step = Prepared::Step::AtWork;
  }
  VkPipeline pipeline = create_(key);
  {
    const std::lock_guard lock(mutex_);
    prepared_.at(key) = {.step = Prepared::Step::Done, .pipeline = pipeline};
  }
  done_.notify_all();
}

std::optional<VkPipeline> PipelineHistory::take(const PipelineKey &key) {
  std::unique_lock lock(mutex_);
  const auto found = prepared_.find(key);
  if (found == prepared_.end()) {
    return std::nullopt;
  }
  if (found->second.step == Prepared::Step::Queued) {
    prepared_.erase(found);
    return std::nullopt;
  }
  // Other shaders that get ready may move the entries, but not this one's place in memory.
  const Prepared &prepared = found->second;
  done_.wait(lock, [&prepared] {
    return prepared.step == Prepared::Step::Done;
  });
  VkPipeline pipeline = prepared.pipeline;
  prepared_.erase(key);
  ++taken_;
  return pipeline;
}

void PipelineHistory::add(const PipelineRecord &record) {
  std::array<std::uint8_t, sizeof(PipelineRecord)> bytes{};
  std::memcpy(bytes.data(), static_cast<const void *>(&record), sizeof(record));
  {
    const std::lock_guard lock(mutex_);
    if (!known_.insert(memory::content_hash(bytes.data(), bytes.size())).second) {
      return;
    }
  }
  file_.append(bytes);
}

std::vector<VkPipeline> PipelineHistory::end() {
  work_.end();
  std::vector<VkPipeline> left;
  for (const auto &[key, prepared] : prepared_) {
    if (prepared.pipeline != VK_NULL_HANDLE) {
      left.push_back(prepared.pipeline);
    }
  }
  prepared_.clear();
  return left;
}

} // namespace switchport::nvn
