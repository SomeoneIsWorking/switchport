#include "switchport/nvn/shader_history.h"

#include "switchport/memory/content_hash.h"

#include <lucent/log.h>

#include <SDL3/SDL_thread.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

namespace switchport::nvn {

namespace {

/// Changes with the layout of a record.
inline constexpr std::string_view kFormat = "shaders 1";

/// In front of the code and the constants. Written as it is, so it has no gaps.
struct RecordedShader {
  std::uint64_t identity = 0;
  std::uint64_t hash = 0;
  std::uint32_t stage = 0;
  std::uint32_t code_bytes = 0;
  std::uint32_t constant_bytes = 0;
  std::int32_t shared_memory = 0;
  std::array<std::int32_t, 3> workgroup{};
  std::uint32_t flags = 0;
  VaryingMask unwritten{};
  std::array<std::uint8_t, kVertexAttributes> attributes{};
  std::array<std::uint8_t, kColorTargets> outputs{};
  std::uint32_t topology = 0;
  float point_size = 1;
  std::array<std::uint16_t, kTextureSlots> textures{};
  std::array<std::uint16_t, kImageSlots> images{};
  std::array<std::uint8_t, kImageSlots> image_formats{};
};
static_assert(std::is_trivially_copyable_v<RecordedShader>);

struct Shader {
  ShaderCode code;
  ShaderState state;
  SlotKinds slots;
};

std::optional<RecordedShader> read_header(std::span<const std::uint8_t> record) {
  RecordedShader header;
  if (record.size() < sizeof(header)) {
    return std::nullopt;
  }
  std::memcpy(&header, record.data(), sizeof(header));
  if (record.size() != sizeof(header) + header.code_bytes + std::size_t{header.constant_bytes} ||
      header.stage >= kStages) {
    return std::nullopt;
  }
  return header;
}

Shader read_shader(const RecordedShader &header, std::span<const std::uint8_t> record) {
  const auto code = record.subspan(sizeof(header), header.code_bytes);
  const auto constants = record.subspan(sizeof(header) + header.code_bytes, header.constant_bytes);
  Shader shader;
  shader.code.stage = static_cast<NVNshaderStage>(header.stage);
  shader.code.hash = header.hash;
  shader.code.code.assign(code.begin(), code.end());
  shader.code.constants.assign(constants.begin(), constants.end());
  shader.code.workgroup = header.workgroup;
  shader.code.shared_memory = header.shared_memory;
  shader.state.attributes = header.attributes;
  shader.state.outputs = header.outputs;
  shader.state.flags = header.flags;
  shader.state.topology = static_cast<std::uint8_t>(header.topology);
  shader.state.point_size = header.point_size;
  shader.state.unwritten = header.unwritten;
  shader.slots.textures = header.textures;
  shader.slots.images = header.images;
  shader.slots.image_formats = header.image_formats;
  return shader;
}

/// The same for translations that `ShaderStore::find` takes for one another.
std::uint64_t identity_of(RecordedShader header, const ShaderVariant &variant) {
  header.identity = 0;
  header.textures = {};
  header.images = {};
  header.image_formats = {};
  std::uint64_t identity = memory::content_hash(&header, sizeof(header));
  for (const ShaderResource &resource : variant.resources) {
    if (resource.bound_slot) {
      const std::array<std::uint32_t, 4> bound{
          static_cast<std::uint32_t>(resource.kind), *resource.bound_slot, resource.bound_kind, resource.bound_format};
      identity = memory::content_hash(bound.data(), sizeof(bound), identity);
    }
  }
  return identity;
}

} // namespace

ShaderHistory::ShaderHistory(const std::filesystem::path &file, Translate translate)
    : file_(file, kFormat), translate_(std::move(translate)), records_(file_.take_records()) {
  for (const history::Record &record : records_) {
    if (const auto header = read_header(record)) {
      written_.insert(header->identity);
    }
  }
  lucent::info("shader", "{} shaders from earlier runs to prepare", records_.size());
  // The first pictures need them within seconds, and most of the time is the graphics driver's.
  const std::size_t threads = std::clamp<std::size_t>(std::thread::hardware_concurrency() / 4, 1, 4);
  for (std::size_t i = 0; i < std::min(threads, records_.size()); ++i) {
    threads_.emplace_back([this](const std::stop_token &stop) {
      prepare(stop);
    });
  }
}

void ShaderHistory::prepare(const std::stop_token &stop) {
  SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
  while (!stop.stop_requested()) {
    const std::size_t next = next_.fetch_add(1);
    if (next >= records_.size()) {
      return;
    }
    const history::Record &record = records_[next];
    const auto header = read_header(record);
    if (!header) {
      continue;
    }
    const Shader shader = read_shader(*header, record);
    auto variant = translate_(shader.code, shader.state, shader.slots);
    const std::lock_guard lock(mutex_);
    prepared_[header->hash].push_back(std::move(variant));
  }
}

ShaderHistory::Variants ShaderHistory::take(std::uint64_t hash) {
  const std::lock_guard lock(mutex_);
  const auto found = prepared_.find(hash);
  return found == prepared_.end() ? Variants{} : std::exchange(found->second, {});
}

void ShaderHistory::add(const ShaderCode &code, const ShaderVariant &variant, const SlotKinds &slots) {
  RecordedShader header{.hash = code.hash,
                        .stage = static_cast<std::uint32_t>(code.stage),
                        .code_bytes = static_cast<std::uint32_t>(code.code.size()),
                        .constant_bytes = static_cast<std::uint32_t>(code.constants.size()),
                        .shared_memory = code.shared_memory,
                        .workgroup = code.workgroup,
                        .flags = variant.state.flags,
                        .unwritten = variant.state.unwritten,
                        .attributes = variant.state.attributes,
                        .outputs = variant.state.outputs,
                        .topology = variant.state.topology,
                        .point_size = variant.state.point_size,
                        .textures = slots.textures,
                        .images = slots.images,
                        .image_formats = slots.image_formats};
  header.identity = identity_of(header, variant);
  if (!written_.insert(header.identity).second) {
    return;
  }
  history::Record record(sizeof(header));
  std::memcpy(record.data(), &header, sizeof(header));
  record.insert(record.end(), code.code.begin(), code.code.end());
  record.insert(record.end(), code.constants.begin(), code.constants.end());
  file_.append(record);
}

ShaderHistory::Variants ShaderHistory::end() {
  threads_.clear();
  Variants left;
  for (auto &[hash, variants] : prepared_) {
    std::ranges::move(variants, std::back_inserter(left));
  }
  prepared_.clear();
  return left;
}

} // namespace switchport::nvn
