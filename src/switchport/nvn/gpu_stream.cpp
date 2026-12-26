#include "switchport/nvn/gpu_stream.h"

#include "switchport/cpu/core.h"

#include <lucent/log.h>

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <stdexcept>
#include <string>

namespace switchport::nvn {

namespace {

/// Batches of about three pictures.
constexpr std::size_t kRecentBatches = 12;
constexpr std::uint64_t kTransientChunk = 16ULL << 20;
constexpr std::uint64_t kDescriptorChunk = 8ULL << 20;
constexpr std::uint64_t kReadbackChunk = 4ULL << 20;
constexpr std::uint64_t kScratchChunk = 16ULL << 20;
constexpr VkBufferUsageFlags kTransientUsage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
                                               VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                               VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
constexpr VkBufferUsageFlags kDescriptorUsage =
    VK_BUFFER_USAGE_RESOURCE_DESCRIPTOR_BUFFER_BIT_EXT | VK_BUFFER_USAGE_SAMPLER_DESCRIPTOR_BUFFER_BIT_EXT;

void begin(VkCommandBuffer commands) {
  const VkCommandBufferBeginInfo info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                      .pNext = nullptr,
                                      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
                                      .pInheritanceInfo = nullptr};
  check(vkBeginCommandBuffer(commands, &info), "begin a command buffer");
}

/// Each shader once.
std::string list(std::vector<std::uint64_t> shaders) {
  std::ranges::sort(shaders);
  const auto repeated = std::ranges::unique(shaders);
  shaders.erase(repeated.begin(), repeated.end());
  std::string text;
  for (const std::uint64_t hash : shaders) {
    std::format_to(std::back_inserter(text), " {:016x}", hash);
  }
  return text;
}

} // namespace

void full_barrier(VkCommandBuffer commands, VkPipelineStageFlags2 readers) {
  const VkMemoryBarrier2 barrier{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                                 .pNext = nullptr,
                                 .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                 .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
                                 .dstStageMask = readers,
                                 .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT};
  const VkDependencyInfo info{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                              .pNext = nullptr,
                              .dependencyFlags = 0,
                              .memoryBarrierCount = 1,
                              .pMemoryBarriers = &barrier,
                              .bufferMemoryBarrierCount = 0,
                              .pBufferMemoryBarriers = nullptr,
                              .imageMemoryBarrierCount = 0,
                              .pImageMemoryBarriers = nullptr};
  vkCmdPipelineBarrier2(commands, &info);
}

Transient TransientArena::take(std::uint64_t size, std::uint64_t alignment) {
  std::uint64_t offset = (used_ + alignment - 1) / alignment * alignment;
  if (current_.empty() || offset + size > current_.back().size()) {
    GpuBuffer chunk;
    {
      const std::lock_guard lock(mutex_);
      const auto fits = std::ranges::find_if(free_, [size](const GpuBuffer &each) {
        return each.size() >= size;
      });
      if (fits != free_.end()) {
        chunk = std::move(*fits);
        free_.erase(fits);
      }
    }
    if (!chunk) {
      chunk = GpuBuffer(device_, std::max(size, chunk_bytes_), usage_, access_);
    }
    current_.push_back(std::move(chunk));
    offset = 0;
  }
  used_ = offset + size;
  const GpuBuffer &chunk = current_.back();
  return {
      .data = chunk.mapped() + offset, .buffer = chunk.handle(), .offset = offset, .address = chunk.address() + offset};
}

std::vector<GpuBuffer> TransientArena::finish() {
  used_ = 0;
  return std::exchange(current_, {});
}

void TransientArena::reuse(std::vector<GpuBuffer> chunks) {
  const std::lock_guard lock(mutex_);
  for (GpuBuffer &chunk : chunks) {
    // A chunk larger than usual was for one upload.
    if (chunk.size() == chunk_bytes_) {
      free_.push_back(std::move(chunk));
    }
  }
}

GpuStream::GpuStream(const GpuDevice &device, Timeline &timeline, FaultNames names)
    : device_(device), names_(std::move(names)), marks_(device.queue(), device.marks_commands()), log_(timeline),
      transient_(device, kTransientUsage, kTransientChunk), descriptors_(device, kDescriptorUsage, kDescriptorChunk),
      readback_(device, VK_BUFFER_USAGE_TRANSFER_DST_BIT, kReadbackChunk, GpuBuffer::Access::Readback),
      scratch_(device,
               VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
               kScratchChunk,
               GpuBuffer::Access::Device) {
  const VkSemaphoreTypeCreateInfo type{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
                                       .pNext = nullptr,
                                       .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
                                       .initialValue = 0};
  const VkSemaphoreCreateInfo info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &type, .flags = 0};
  check(vkCreateSemaphore(device.handle(), &info, nullptr, &timeline_), "create the progress semaphore");
  begin_batch();
  watcher_ = std::thread([this] {
    watch();
  });
}

GpuStream::~GpuStream() {
  {
    const std::lock_guard lock(mutex_);
    stopping_ = true;
  }
  sent_changed_.notify_all();
  watcher_.join();
  device_.wait_idle();
  free_.push_back(std::move(batch_));
  for (const auto &batch : free_) {
    vkDestroyCommandPool(device_.handle(), batch->pool, nullptr);
  }
  vkDestroySemaphore(device_.handle(), timeline_, nullptr);
}

void GpuStream::begin_batch() {
  {
    const std::lock_guard lock(mutex_);
    if (!free_.empty()) {
      batch_ = std::move(free_.back());
      free_.pop_back();
    }
  }
  if (batch_ == nullptr) {
    batch_ = std::make_unique<Batch>();
    const VkCommandPoolCreateInfo pool{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                       .pNext = nullptr,
                                       .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
                                       .queueFamilyIndex = device_.queue_family()};
    check(vkCreateCommandPool(device_.handle(), &pool, nullptr, &batch_->pool), "create a command pool");
    std::array<VkCommandBuffer, 2> buffers{};
    const VkCommandBufferAllocateInfo info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                           .pNext = nullptr,
                                           .commandPool = batch_->pool,
                                           .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                           .commandBufferCount = 2};
    check(vkAllocateCommandBuffers(device_.handle(), &info, buffers.data()), "create command buffers");
    batch_->main = buffers[0];
    batch_->early = buffers[1];
  }
  batch_->ticket = ++ticket_;
  batch_->begun = cpu::system_tick();
  begin(batch_->main);
}

VkCommandBuffer GpuStream::early_commands() {
  if (!batch_->early_begun) {
    begin(batch_->early);
    batch_->early_begun = true;
    batch_->has_work = true;
  }
  return batch_->early;
}

void GpuStream::submit(const PresentSync &present) {
  // Results the program reads itself.
  full_barrier(batch_->main, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_2_HOST_BIT);
  mark(batch_->main, "the end of the batch");
  check(vkEndCommandBuffer(batch_->main), "finish a command buffer");
  std::array<VkCommandBufferSubmitInfo, 2> buffers{};
  std::uint32_t count = 0;
  const auto add = [&](VkCommandBuffer commands) {
    buffers.at(count++) = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                           .pNext = nullptr,
                           .commandBuffer = commands,
                           .deviceMask = 0};
  };
  if (batch_->early_begun) {
    full_barrier(batch_->early);
    check(vkEndCommandBuffer(batch_->early), "finish a command buffer");
    add(batch_->early);
  }
  add(batch_->main);

  const auto semaphore = [](VkSemaphore handle, std::uint64_t value) {
    return VkSemaphoreSubmitInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
                                 .pNext = nullptr,
                                 .semaphore = handle,
                                 .value = value,
                                 .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                 .deviceIndex = 0};
  };
  const VkSemaphoreSubmitInfo wait = semaphore(present.wait, 0);
  const std::array signals = {semaphore(timeline_, batch_->ticket), semaphore(present.signal, 0)};
  const VkSubmitInfo2 info{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                           .pNext = nullptr,
                           .flags = 0,
                           .waitSemaphoreInfoCount = present.wait != VK_NULL_HANDLE ? 1U : 0U,
                           .pWaitSemaphoreInfos = &wait,
                           .commandBufferInfoCount = count,
                           .pCommandBufferInfos = buffers.data(),
                           .signalSemaphoreInfoCount = present.signal != VK_NULL_HANDLE ? 2U : 1U,
                           .pSignalSemaphoreInfos = signals.data()};
  batch_->sent = cpu::system_tick();
  const VkResult result = vkQueueSubmit2(device_.queue(), 1, &info, VK_NULL_HANDLE);
  if (result == VK_ERROR_DEVICE_LOST) {
    lose();
  }
  check(result, "send work to the graphics card");
  lucent::debug("batch",
                "{}{}:{}",
                batch_->ticket,
                present.wait == VK_NULL_HANDLE ? "" : " shown",
                lucent::channel_on("batch") ? list(batch_->shaders) : std::string());
  batch_->transient = transient_.finish();
  batch_->descriptors = descriptors_.finish();
  batch_->readback = readback_.finish();
  batch_->scratch = scratch_.finish();
  {
    const std::lock_guard lock(mutex_);
    sent_.push_back(std::move(batch_));
  }
  sent_changed_.notify_one();
  begin_batch();
}

void GpuStream::finish(Batch &batch) {
  for (const auto &action : batch.actions) {
    action();
  }
  batch.actions.clear();
  batch.shaders.clear();
  transient_.reuse(std::exchange(batch.transient, {}));
  descriptors_.reuse(std::exchange(batch.descriptors, {}));
  readback_.reuse(std::exchange(batch.readback, {}));
  scratch_.reuse(std::exchange(batch.scratch, {}));
  check(vkResetCommandPool(device_.handle(), batch.pool, 0), "reset a command pool");
  batch.early_begun = false;
  batch.has_work = false;
}

void GpuStream::lose() {
  report_loss(batch_.get());
  lost_ = true;
  throw std::runtime_error("the graphics card is lost");
}

void GpuStream::report_loss(const Batch *refused) {
  if (loss_reported_.exchange(true)) {
    return;
  }
  lucent::error("gpu", "the graphics card stopped answering");
  {
    const std::lock_guard lock(mutex_);
    for (const FinishedBatch &batch : recent_) {
      lucent::error("gpu", "batch {} counts as finished, shaders{}", batch.ticket, list(batch.shaders));
    }
    for (const auto &batch : sent_) {
      lucent::error("gpu", "batch {} is not finished, shaders{}", batch->ticket, list(batch->shaders));
    }
  }
  if (refused != nullptr) {
    lucent::error("gpu", "batch {} was refused, shaders{}", refused->ticket, list(refused->shaders));
  }
  for (const std::string &line : marks_.describe()) {
    lucent::error("gpu", "{}", line);
  }
  for (const std::string &line : explain_fault(device_, names_)) {
    lucent::error("gpu", "{}", line);
  }
  lost_ = true;
}

void GpuStream::watch() {
  while (true) {
    std::uint64_t ticket = 0;
    {
      std::unique_lock lock(mutex_);
      sent_changed_.wait(lock, [this] {
        return stopping_ || !sent_.empty();
      });
      if (sent_.empty()) {
        return;
      }
      ticket = sent_.front()->ticket;
    }
    const VkSemaphoreWaitInfo info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
                                   .pNext = nullptr,
                                   .flags = 0,
                                   .semaphoreCount = 1,
                                   .pSemaphores = &timeline_,
                                   .pValues = &ticket};
    const VkResult result = vkWaitSemaphores(device_.handle(), &info, UINT64_MAX);
    if (result != VK_SUCCESS) {
      report_loss(nullptr);
    }
    std::unique_ptr<Batch> batch;
    {
      const std::lock_guard lock(mutex_);
      batch = std::move(sent_.front());
      sent_.pop_front();
      recent_.push_back({.ticket = batch->ticket, .shaders = batch->shaders});
      if (recent_.size() > kRecentBatches) {
        recent_.pop_front();
      }
    }
    log_.add({.ready = batch->begun,
              .begin = batch->sent,
              .end = cpu::system_tick(),
              .id = static_cast<std::uint32_t>(ticket),
              .track = Timeline::GraphicsCard});
    if (result == VK_SUCCESS) {
      finish(*batch);
    }
    {
      const std::lock_guard lock(mutex_);
      finished_.store(ticket, std::memory_order_release);
      free_.push_back(std::move(batch));
    }
    finished_changed_.notify_all();
  }
}

bool GpuStream::wait(std::uint64_t ticket, std::chrono::nanoseconds timeout) const {
  if (finished() >= ticket) {
    return true;
  }
  std::unique_lock lock(mutex_);
  return finished_changed_.wait_for(lock, timeout, [&] {
    return finished() >= ticket || stopping_;
  });
}

} // namespace switchport::nvn
