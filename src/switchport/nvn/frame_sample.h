#pragma once

#include "switchport/nvn/descriptor_sets.h"
#include "switchport/nvn/gpu_stream.h"
#include "switchport/nvn/images.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace switchport::nvn {

/// Writes a little of everything the graphics card made for one frame to the log, pass by pass, so that a fault on a
/// player's card can be placed by comparing with the same scene on another card.
class FrameSample {
public:
  FrameSample(GpuStream &stream, const ImageStore &images) : stream_(stream), images_(images) {}

  /// Samples the next whole frame. Any thread may ask.
  void ask() {
    wanted_ = true;
  }
  /// The rest is for the renderer's thread.
  [[nodiscard]] bool on() const {
    return on_;
  }
  /// The work being recorded uses this shader.
  void uses(std::uint64_t shader);
  /// The work being recorded may write this memory.
  void writes(const BufferPlace &place);
  /// Outside rendering: takes a few values of all that was written since the last call.
  void after_work();
  void next_frame();

private:
  void take(Image &image);
  void take(const BufferPlace &place);

  GpuStream &stream_;
  const ImageStore &images_;
  std::atomic<bool> wanted_ = false;
  bool on_ = false;
  std::uint32_t work_ = 0;
  std::uint64_t seen_writes_ = 0;
  std::vector<std::uint64_t> shaders_;
  std::vector<BufferPlace> buffers_;
};

} // namespace switchport::nvn
