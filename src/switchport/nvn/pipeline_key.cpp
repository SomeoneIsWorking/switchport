#include "switchport/nvn/pipeline_key.h"

#include "switchport/memory/content_hash.h"

#include <cstring>

namespace switchport::nvn {

bool PipelineState::operator==(const PipelineState &other) const {
  return std::memcmp(this, &other, sizeof(*this)) == 0;
}

bool PipelineKey::operator==(const PipelineKey &other) const {
  return shaders == other.shaders && state == other.state;
}

std::size_t PipelineKeyHash::operator()(const PipelineKey &key) const {
  const std::uint64_t hash = memory::content_hash(static_cast<const void *>(key.shaders.data()), sizeof(key.shaders));
  return memory::content_hash(static_cast<const void *>(&key.state), sizeof(key.state), hash);
}

} // namespace switchport::nvn
