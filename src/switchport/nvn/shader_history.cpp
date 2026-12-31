#include "switchport/nvn/shader_history.h"

#include "switchport/memory/content_hash.h"
#include "switchport/nvn/shader_record.h"

#include <lucent/log.h>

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
struct RecordHeader {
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
static_assert(std::is_trivially_copyable_v<RecordHeader>);

std::optional<RecordHeader> read_header(std::span<const std::uint8_t> record) {
  RecordHeader header;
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

history::Record write_header(const RecordHeader &header) {
  history::Record record(sizeof(header));
  std::memcpy(record.data(), &header, sizeof(header));
  return record;
}

history::Record with_code(RecordHeader header, const ShaderCode &code) {
  header.code_bytes = static_cast<std::uint32_t>(code.code.size());
  header.constant_bytes = static_cast<std::uint32_t>(code.constants.size());
  history::Record record = write_header(header);
  record.insert(record.end(), code.code.begin(), code.code.end());
  record.insert(record.end(), code.constants.begin(), code.constants.end());
  return record;
}

ShaderState state_of(const RecordHeader &header) {
  return {.attributes = header.attributes,
          .outputs = header.outputs,
          .flags = header.flags,
          .topology = static_cast<std::uint8_t>(header.topology),
          .point_size = header.point_size,
          .unwritten = header.unwritten};
}

RecordedShader read_shader(const RecordHeader &header, std::span<const std::uint8_t> record) {
  const auto code = record.subspan(sizeof(header), header.code_bytes);
  const auto constants = record.subspan(sizeof(header) + header.code_bytes, header.constant_bytes);
  RecordedShader shader;
  shader.code.stage = static_cast<NVNshaderStage>(header.stage);
  shader.code.hash = header.hash;
  shader.code.code.assign(code.begin(), code.end());
  shader.code.constants.assign(constants.begin(), constants.end());
  shader.code.workgroup = header.workgroup;
  shader.code.shared_memory = header.shared_memory;
  shader.state = state_of(header);
  shader.slots.textures = header.textures;
  shader.slots.images = header.images;
  shader.slots.image_formats = header.image_formats;
  return shader;
}

RecordHeader header_of(const ShaderCode &code, const ShaderVariant &variant, const SlotKinds &slots) {
  return {.hash = code.hash,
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
}

/// The same for translations that `ShaderStore::find` takes for one another.
std::uint64_t identity_of(RecordHeader header, const ShaderVariant &variant) {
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

std::optional<history::Record> without_code(const history::Record &record) {
  auto header = read_header(record);
  if (!header) {
    return std::nullopt;
  }
  header->code_bytes = 0;
  header->constant_bytes = 0;
  return write_header(*header);
}

std::optional<std::uint64_t> identity_of(const history::Record &record) {
  const auto header = read_header(record);
  return header ? std::optional(header->identity) : std::nullopt;
}

std::vector<RecordedShader> read_shaders(const std::filesystem::path &file) {
  std::vector<RecordedShader> shaders;
  const auto records = history::read_records(file);
  if (!records || records->key != history::hash_key(kFormat)) {
    return shaders;
  }
  for (const history::Record &record : records->records) {
    if (const auto header = read_header(record); header && header->code_bytes != 0) {
      shaders.push_back(read_shader(*header, record));
    }
  }
  return shaders;
}

ShaderHistory::ShaderHistory(const history::Files &files, Calls calls)
    : file_(files.own, kFormat), calls_(std::move(calls)) {
  std::vector<history::Record> jobs;
  for (history::Record &record : file_.take_records()) {
    if (const auto header = read_header(record)) {
      written_.insert(header->identity);
      known_[header->hash].push_back({.identity = header->identity, .state = state_of(*header)});
      jobs.push_back(std::move(record));
    }
  }
  std::size_t shipped_shaders = 0;
  if (auto shipped = history::read_records(files.shipped); shipped && shipped->key == history::hash_key(kFormat)) {
    for (history::Record &record : shipped->records) {
      if (const auto header = read_header(record); header && !written_.contains(header->identity)) {
        known_[header->hash].push_back({.identity = header->identity, .state = state_of(*header)});
        shipped_[header->hash].push_back(std::move(record));
        ++shipped_shaders;
      }
    }
  }
  lucent::info("shader",
               "to prepare: {} shaders of earlier runs, and {} the port knows when the game loads them",
               jobs.size(),
               shipped_shaders);
  for (history::Record &record : jobs) {
    work_.add([this, record = std::move(record)] {
      prepare(record, nullptr);
    });
  }
}

void ShaderHistory::loaded(const ShaderCode &code) {
  std::vector<history::Record> records;
  {
    const std::lock_guard lock(mutex_);
    if (const auto known = known_.find(code.hash); known != known_.end()) {
      foresight_.learn(code, known->second.front().state);
    }
    const auto found = shipped_.find(code.hash);
    if (found == shipped_.end()) {
      return;
    }
    records = std::move(found->second);
    shipped_.erase(found);
  }
  for (history::Record &record : records) {
    work_.add([this, &code, record = std::move(record)] {
      prepare(record, &code);
    });
  }
}

void ShaderHistory::prepare(const history::Record &record, const ShaderCode *loaded) {
  const auto header = read_header(record);
  if (!header) {
    return;
  }
  const RecordedShader shader = read_shader(*header, record);
  const ShaderCode &code = loaded == nullptr ? shader.code : *loaded;
  // Before the driver sees it, so that a shader that loses the graphics card is in the player's file.
  if (loaded != nullptr) {
    write(header->identity, with_code(*header, code));
  }
  auto variant = calls_.translate(code, shader.state, shader.slots);
  variant->identity = header->identity;
  if (calls_.ready) {
    calls_.ready(*variant);
  }
  const std::lock_guard lock(mutex_);
  prepared_[header->hash].push_back(std::move(variant));
}

void ShaderHistory::joined(const ProgramInfo &program) {
  if (calls_.foresee) {
    work_.add_later([this, program] {
      foresee(program);
    });
  }
}

void ShaderHistory::foresee(const ProgramInfo &program) {
  std::array<std::uint64_t, kStages> identities{};
  for (std::size_t stage = 0; stage < kStages; ++stage) {
    if (const ShaderCode *code = program.stages.at(stage); code != nullptr) {
      identities.at(stage) = foresee(*code, stage_after(program.stages, code->stage));
      if (identities.at(stage) == 0) {
        return;
      }
    }
  }
  if (calls_.together) {
    calls_.together(identities);
  }
}

std::uint64_t ShaderHistory::foresee(const ShaderCode &code, const ShaderCode *next) {
  const ShaderState state = foresight_.state(code, next);
  std::promise<std::uint64_t> made;
  std::shared_future<std::uint64_t> other;
  {
    const std::lock_guard lock(mutex_);
    if (const auto known = known_.find(code.hash); known != known_.end()) {
      const auto same = std::ranges::find_if(known->second, [&](const Known &each) {
        return code.stage == NVN_SHADER_STAGE_FRAGMENT || code.stage == NVN_SHADER_STAGE_COMPUTE ||
               each.state.unwritten == state.unwritten;
      });
      if (same != known->second.end()) {
        return same->identity;
      }
    }
    const auto [at, is_new] = foreseen_.try_emplace({code.hash, state.unwritten});
    if (is_new) {
      at->second = made.get_future().share();
    } else {
      other = at->second;
    }
  }
  if (other.valid()) {
    // Another thread is at it, so this ends.
    return other.get();
  }
  SlotKinds slots;
  auto variant = calls_.foresee(code, state, slots);
  if (variant == nullptr || !variant->usable()) {
    made.set_value(0);
    return 0;
  }
  const std::uint64_t identity = identity_of(header_of(code, *variant, slots), *variant);
  variant->identity = identity;
  variant->foreseen = true;
  if (calls_.ready) {
    calls_.ready(*variant);
  }
  {
    const std::lock_guard lock(mutex_);
    prepared_[code.hash].push_back(std::move(variant));
  }
  made.set_value(identity);
  return identity;
}

ShaderHistory::Variants ShaderHistory::take(std::uint64_t hash) {
  const std::lock_guard lock(mutex_);
  const auto found = prepared_.find(hash);
  return found == prepared_.end() ? Variants{} : std::exchange(found->second, {});
}

void ShaderHistory::add(const ShaderCode &code, ShaderVariant &variant, const SlotKinds &slots) {
  RecordHeader header = header_of(code, variant, slots);
  header.identity = identity_of(header, variant);
  variant.identity = header.identity;
  variant.foreseen = false;
  if (calls_.ready) {
    calls_.ready(variant);
  }
  {
    const std::lock_guard lock(mutex_);
    known_[code.hash].push_back({.identity = header.identity, .state = variant.state});
    foresight_.learn(code, variant.state);
  }
  write(header.identity, with_code(header, code));
}

void ShaderHistory::write(std::uint64_t identity, const history::Record &record) {
  {
    const std::lock_guard lock(mutex_);
    if (!written_.insert(identity).second) {
      return;
    }
  }
  file_.append(record);
}

void ShaderHistory::stop() {
  work_.end();
}

ShaderHistory::Variants ShaderHistory::end() {
  stop();
  Variants left;
  for (auto &[hash, variants] : prepared_) {
    std::ranges::move(variants, std::back_inserter(left));
  }
  prepared_.clear();
  return left;
}

} // namespace switchport::nvn
