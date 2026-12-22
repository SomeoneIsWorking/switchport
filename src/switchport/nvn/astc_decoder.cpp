#include "switchport/nvn/astc_decoder.h"

#include <astcenc.h>
#include <lucent/log.h>

#include <algorithm>
#include <stdexcept>

namespace switchport::nvn {

namespace {

constexpr unsigned kMostWorkers = 6;
/// Waking the workers costs more than they save below this.
constexpr std::uint64_t kSmallPicture = std::uint64_t{128} * 128;

bool is_srgb(const FormatInfo &format) {
  // Vulkan lists every block size as UNORM, then SRGB.
  return (format.vulkan - VK_FORMAT_ASTC_4x4_UNORM_BLOCK) % 2 == 1;
}

} // namespace

void AstcDecoder::FreeContext::operator()(astcenc_context *context) const {
  astcenc_context_free(context);
}

AstcDecoder::AstcDecoder() {
  const unsigned count = std::clamp(std::thread::hardware_concurrency() / 2, 1U, kMostWorkers);
  for (unsigned worker = 1; worker <= count; ++worker) {
    workers_.emplace_back([this, worker](const std::stop_token &stop) {
      work(stop, worker);
    });
  }
}

AstcDecoder::~AstcDecoder() {
  workers_.clear();
}

bool AstcDecoder::is_astc(const FormatInfo &format) {
  return format.vulkan >= VK_FORMAT_ASTC_4x4_UNORM_BLOCK && format.vulkan <= VK_FORMAT_ASTC_12x12_SRGB_BLOCK;
}

astcenc_context &AstcDecoder::context_for(const FormatInfo &format) {
  auto &context = contexts_[{format.block_width, format.block_height, is_srgb(format)}];
  if (context == nullptr) {
    astcenc_config config{};
    astcenc_context *made = nullptr;
    astcenc_error error = astcenc_config_init(is_srgb(format) ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR,
                                              format.block_width,
                                              format.block_height,
                                              1,
                                              ASTCENC_PRE_FASTEST,
                                              ASTCENC_FLG_DECOMPRESS_ONLY | ASTCENC_FLG_USE_DECODE_UNORM8,
                                              &config);
    if (error == ASTCENC_SUCCESS) {
      error = astcenc_context_alloc(&config, static_cast<unsigned>(workers_.size()) + 1, &made, nullptr);
    }
    if (error != ASTCENC_SUCCESS) {
      throw std::runtime_error(std::string("cannot decode ASTC textures: ") + astcenc_get_error_string(error));
    }
    context.reset(made);
  }
  return *context;
}

void AstcDecoder::take_part(const Job &job, unsigned worker) {
  constexpr astcenc_swizzle kPlain{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A};
  const astcenc_error error = astcenc_decompress_image(job.context, job.blocks, job.size, job.image, &kPlain, worker);
  if (error != ASTCENC_SUCCESS) {
    lucent::error("gpu", "an ASTC texture cannot be decoded: {}", astcenc_get_error_string(error));
  }
}

void AstcDecoder::work(const std::stop_token &stop, unsigned worker) {
  std::uint64_t seen = 0;
  std::unique_lock lock(mutex_);
  while (started_.wait(lock, stop, [&] {
    return round_ != seen;
  })) {
    seen = round_;
    const Job job = job_;
    lock.unlock();
    take_part(job, worker);
    lock.lock();
    if (--busy_ == 0) {
      finished_.notify_one();
    }
  }
}

void AstcDecoder::decode(const FormatInfo &format,
                         const std::uint8_t *blocks,
                         std::uint32_t width,
                         std::uint32_t height,
                         std::uint8_t *texels) {
  void *slice = texels;
  astcenc_image image{.dim_x = width, .dim_y = height, .dim_z = 1, .data_type = ASTCENC_TYPE_U8, .data = &slice};
  const std::size_t across = (width + format.block_width - 1U) / format.block_width;
  const std::size_t down = (height + format.block_height - 1U) / format.block_height;
  const Job job{
      .context = &context_for(format), .blocks = blocks, .size = across * down * format.block_bytes, .image = &image};
  if (std::uint64_t{width} * height <= kSmallPicture) {
    take_part(job, 0);
  } else {
    {
      const std::lock_guard lock(mutex_);
      job_ = job;
      busy_ = static_cast<unsigned>(workers_.size());
      ++round_;
    }
    started_.notify_all();
    take_part(job, 0);
    std::unique_lock lock(mutex_);
    finished_.wait(lock, [this] {
      return busy_ == 0;
    });
  }
  astcenc_decompress_reset(job.context);
}

} // namespace switchport::nvn
