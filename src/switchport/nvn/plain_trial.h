#pragma once

#include "switchport/nvn/descriptor_sets.h"
#include "switchport/nvn/draw_state.h"
#include "switchport/nvn/pipelines.h"
#include "switchport/nvn/pools.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace switchport::nvn {

/// Tries a way that `is_plain` with the renderer's own parts: memory pools with their copies, pipelines, descriptor
/// sets and drawing state. Unlike `TrialBench`, it looks at what the card made.
class PlainTrial {
public:
  enum class Work : std::uint8_t {
    /// Many batches one after another, with changes by the program and by a shader in the same memory.
    ShareMemory,
    DrawVertices,
    /// State that is in the pipeline, changed between draws.
    Blend,
    MaskChannels,
  };
  static constexpr std::array kWorks{Work::ShareMemory, Work::DrawVertices, Work::Blend, Work::MaskChannels};
  [[nodiscard]] static std::string_view name_of(Work work);

  /// The device must be open for a way that `is_plain`.
  PlainTrial(const GpuDevice &device, const DescriptorLayout &layout);
  ~PlainTrial();
  PlainTrial(const PlainTrial &) = delete;
  PlainTrial &operator=(const PlainTrial &) = delete;

  /// What went wrong; empty when all is right.
  [[nodiscard]] std::string wrong_with(Work work);
  [[nodiscard]] std::size_t pipelines() const {
    return pipelines_.count();
  }

private:
  using Color = std::array<std::uint8_t, 4>;
  struct Corner {
    std::array<float, 2> place;
    std::array<float, 4> shade;
  };

  /// Memory as the program gets it.
  class ProgramPages {
  public:
    ProgramPages();
    ~ProgramPages();
    ProgramPages(const ProgramPages &) = delete;
    ProgramPages &operator=(const ProgramPages &) = delete;
    [[nodiscard]] std::uint8_t *data() const;

  private:
    std::uint64_t base_;
  };

  [[nodiscard]] ShaderVariant make_shader(std::span<const std::uint32_t> words) const;
  void make_picture();
  template <typename Command> void set(const Command &command);
  /// Writes as the program does, and flushes.
  void write(std::uint64_t offset, std::span<const std::uint8_t> bytes);
  void write_words(std::uint64_t offset, const std::array<std::uint32_t, 4> &words);
  /// The left half of the picture in one colour.
  void write_corners(const std::array<float, 4> &shade);
  [[nodiscard]] BufferPlace place(std::uint64_t offset, std::uint64_t size);
  void bind_set(VkPipelineBindPoint point, std::uint32_t number, bool writes);
  void begin_picture(bool clears);
  void draw();
  void end_picture();
  /// Sends the batch and waits for it.
  [[nodiscard]] bool finish();
  void send();
  [[nodiscard]] std::string share_memory();
  /// Compares a point in the drawn half and one outside.
  [[nodiscard]] std::string compare(const Color &wanted) const;

  const GpuDevice &device_;
  const DescriptorLayout &layout_;
  ProgramPages pages_;
  Timeline timeline_;
  PoolStore pools_;
  Pool *pool_;
  /// Before the parts that end with its last batch.
  GpuStream stream_;
  NothingBound nothing_;
  std::unique_ptr<DescriptorSets> sets_;
  Pipelines pipelines_;
  DrawState state_{device_.shader_use()};
  TargetShape target_{};
  ShaderVariant add_;
  ShaderVariant vertices_;
  ShaderVariant shade_;
  VkImage picture_ = VK_NULL_HANDLE;
  VmaAllocation picture_memory_ = VK_NULL_HANDLE;
  VkImageView view_ = VK_NULL_HANDLE;
};

} // namespace switchport::nvn
