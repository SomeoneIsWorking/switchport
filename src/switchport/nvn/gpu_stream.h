#pragma once

#include "switchport/nvn/command_marks.h"
#include "switchport/nvn/device_fault.h"
#include "switchport/nvn/gpu_device.h"
#include "switchport/timeline/timeline.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

namespace switchport::nvn {

/// Memory the GPU reads once, for as long as the batch it was taken in runs.
struct Transient {
  std::uint8_t *data = nullptr;
  VkBuffer buffer = VK_NULL_HANDLE;
  std::uint64_t offset = 0;
  VkDeviceAddress address = 0;
};

/// Hands out short-lived memory from large buffers that are used again once the GPU is done with them.
class TransientArena {
public:
  TransientArena(const GpuDevice &device,
                 VkBufferUsageFlags usage,
                 std::uint64_t chunk_bytes,
                 GpuBuffer::Access access = GpuBuffer::Access::Upload)
      : device_(device), usage_(usage), chunk_bytes_(chunk_bytes), access_(access) {}

  [[nodiscard]] Transient take(std::uint64_t size, std::uint64_t alignment);
  /// The buffers used since the last call; give them back with `reuse`.
  [[nodiscard]] std::vector<GpuBuffer> finish();
  void reuse(std::vector<GpuBuffer> chunks);

private:
  const GpuDevice &device_;
  VkBufferUsageFlags usage_;
  std::uint64_t chunk_bytes_;
  GpuBuffer::Access access_;
  std::uint64_t used_ = 0;
  std::vector<GpuBuffer> current_;
  std::mutex mutex_;
  std::vector<GpuBuffer> free_;
};

struct PresentSync {
  VkSemaphore wait = VK_NULL_HANDLE;
  VkSemaphore signal = VK_NULL_HANDLE;
};

/// The work for the GPU being recorded and that already sent, in batches numbered by tickets. All of it is used by
/// one thread except the questions about finished tickets.
class GpuStream {
public:
  GpuStream(const GpuDevice &device, Timeline &timeline, FaultNames names);
  ~GpuStream();
  GpuStream(const GpuStream &) = delete;
  GpuStream &operator=(const GpuStream &) = delete;

  /// Commands in order.
  [[nodiscard]] VkCommandBuffer commands() const {
    return batch_->main;
  }
  /// Commands that run before everything else in this batch, for data the batch has not touched yet.
  [[nodiscard]] VkCommandBuffer early_commands();
  [[nodiscard]] TransientArena &transient() {
    return transient_;
  }
  [[nodiscard]] TransientArena &descriptors() {
    return descriptors_;
  }
  [[nodiscard]] TransientArena &readback() {
    return readback_;
  }
  /// Only for the graphics card, between two copies.
  [[nodiscard]] TransientArena &scratch() {
    return scratch_;
  }

  /// The ticket of the batch being recorded.
  [[nodiscard]] std::uint64_t ticket() const {
    return ticket_;
  }
  /// Runs once the GPU finished this batch, before anyone sees its ticket as finished.
  void on_finished(std::function<void()> action) {
    batch_->actions.push_back(std::move(action));
  }
  [[nodiscard]] bool has_work() const {
    return batch_->has_work;
  }
  void note_work() {
    batch_->has_work = true;
  }
  /// The batch uses this shader; its number goes into the report when the graphics card is lost in it.
  void note_shader(std::uint64_t hash) {
    batch_->shaders.push_back(hash);
  }
  /// Goes in front of each command that has the card work, for the report of a loss.
  void mark(VkCommandBuffer commands, std::string_view kind, std::array<std::uint64_t, 2> shaders = {}) {
    marks_.mark(commands, {.batch = ticket_, .early = commands == batch_->early, .kind = kind, .shaders = shaders});
  }
  /// The graphics card was lost and nothing is drawn any more.
  [[nodiscard]] bool lost() const {
    return lost_;
  }
  /// Goes on as when the driver reports the loss, for a maintainer to see what the port makes of it.
  [[noreturn]] void lose();

  /// Sends the batch and starts the next.
  void submit(const PresentSync &present = {});

  [[nodiscard]] std::uint64_t finished() const {
    return finished_.load(std::memory_order_acquire);
  }
  /// False when the time ran out first. Any thread may wait, also for a ticket not sent yet.
  bool wait(std::uint64_t ticket, std::chrono::nanoseconds timeout) const;

private:
  struct Batch {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer main = VK_NULL_HANDLE;
    VkCommandBuffer early = VK_NULL_HANDLE;
    bool early_begun = false;
    bool has_work = false;
    std::uint64_t ticket = 0;
    std::uint64_t begun = 0;
    std::uint64_t sent = 0;
    std::vector<std::function<void()>> actions;
    std::vector<std::uint64_t> shaders;
    std::vector<GpuBuffer> transient;
    std::vector<GpuBuffer> descriptors;
    std::vector<GpuBuffer> readback;
    std::vector<GpuBuffer> scratch;
  };

  struct FinishedBatch {
    std::uint64_t ticket = 0;
    std::vector<std::uint64_t> shaders;
  };

  void begin_batch();
  void watch();
  void finish(Batch &batch);
  /// Logs every unfinished batch and the driver's account, once. `refused` is one that could not be sent, or null.
  void report_loss(const Batch *refused);

  const GpuDevice &device_;
  FaultNames names_;
  CommandMarks marks_;
  Timeline &log_;
  TransientArena transient_;
  TransientArena descriptors_;
  TransientArena readback_;
  TransientArena scratch_;
  VkSemaphore timeline_ = VK_NULL_HANDLE;
  std::unique_ptr<Batch> batch_;
  std::uint64_t ticket_ = 0;

  std::atomic<bool> lost_ = false;
  std::atomic<bool> loss_reported_ = false;
  std::atomic<std::uint64_t> finished_{0};
  mutable std::mutex mutex_;
  mutable std::condition_variable finished_changed_;
  std::condition_variable sent_changed_;
  std::deque<std::unique_ptr<Batch>> sent_;
  /// The last ones, oldest first: a driver may call a batch finished that lost the card.
  std::deque<FinishedBatch> recent_;
  std::vector<std::unique_ptr<Batch>> free_;
  bool stopping_ = false;
  std::thread watcher_;
};

/// Everything written before is visible to everything after.
/// `readers` are the stages after it; the program itself is one of its own.
void full_barrier(VkCommandBuffer commands, VkPipelineStageFlags2 readers = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);

} // namespace switchport::nvn
