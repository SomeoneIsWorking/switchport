#pragma once

#include "switchport/nvn/formats.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <tuple>
#include <vector>

struct astcenc_context;
struct astcenc_image;

namespace switchport::nvn {

/// Unpacks ASTC blocks to 8-bit RGBA for graphics cards that cannot read them, on several threads.
class AstcDecoder {
public:
  AstcDecoder();
  ~AstcDecoder();
  AstcDecoder(const AstcDecoder &) = delete;
  AstcDecoder &operator=(const AstcDecoder &) = delete;

  [[nodiscard]] static bool is_astc(const FormatInfo &format);
  /// `blocks` are the rows of blocks of one picture, one after another; `texels` gets `width * height * 4` bytes.
  void decode(const FormatInfo &format,
              const std::uint8_t *blocks,
              std::uint32_t width,
              std::uint32_t height,
              std::uint8_t *texels);

private:
  struct FreeContext {
    void operator()(astcenc_context *context) const;
  };
  struct Job {
    astcenc_context *context = nullptr;
    const std::uint8_t *blocks = nullptr;
    std::size_t size = 0;
    astcenc_image *image = nullptr;
  };

  astcenc_context &context_for(const FormatInfo &format);
  static void take_part(const Job &job, unsigned worker);
  void work(const std::stop_token &stop, unsigned worker);

  std::map<std::tuple<unsigned, unsigned, bool>, std::unique_ptr<astcenc_context, FreeContext>> contexts_;
  std::mutex mutex_;
  std::condition_variable_any started_;
  std::condition_variable finished_;
  Job job_;
  std::uint64_t round_ = 0;
  unsigned busy_ = 0;
  std::vector<std::jthread> workers_;
};

} // namespace switchport::nvn
