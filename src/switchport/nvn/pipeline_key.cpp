#include "switchport/nvn/pipeline_key.h"

#include "switchport/memory/content_hash.h"

#include <cstring>
#include <functional>

namespace switchport::nvn {

bool PipelineKey::operator==(const PipelineKey &other) const {
  return shaders == other.shaders && vertices == other.vertices &&
         std::memcmp(&state, &other.state, sizeof(state)) == 0;
}

std::size_t PipelineKeyHash::operator()(const PipelineKey &key) const {
  const std::uint64_t hash = memory::content_hash(static_cast<const void *>(key.shaders.data()), sizeof(key.shaders));
  return memory::content_hash(static_cast<const void *>(&key.state), sizeof(key.state), hash) ^
         std::hash<const VertexLayout *>{}(key.vertices);
}

} // namespace switchport::nvn
