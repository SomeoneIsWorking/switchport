#pragma once

#include "switchport/nvn/frame.h"
#include "switchport/nvn/gpu_stream.h"
#include "switchport/nvn/images.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>

namespace switchport::nvn {

/// Copies one texture for a maintainer, at a chosen place in a frame.
class TextureProbe {
public:
  TextureProbe(GpuStream &stream, const ImageStore &images) : stream_(stream), images_(images) {}

  /// Waits for the texels; nothing when the place in the frame or the texture does not come in time.
  [[nodiscard]] std::optional<RawPicture> take(const TextureRequest &request, std::chrono::milliseconds timeout);

  /// On the renderer's thread: whether a copy is wanted before a draw with this shader, 0 being the end of the frame.
  [[nodiscard]] bool wanted_before(std::uint64_t shader);
  /// On the renderer's thread, outside rendering: copies what was asked for.
  void record();

private:
  GpuStream &stream_;
  const ImageStore &images_;
  std::atomic<bool> waiting_ = false;
  std::mutex mutex_;
  std::condition_variable finished_;
  std::optional<TextureRequest> request_;
  std::optional<RawPicture> texels_;
};

} // namespace switchport::nvn
