#include "switchport/ipc/service.h"

namespace switchport::ipc {

namespace {

std::span<std::uint8_t> choose(const std::vector<std::span<std::uint8_t>> &mapped,
                               const std::vector<std::span<std::uint8_t>> &copied,
                               std::size_t index) {
  if (index < mapped.size() && !mapped[index].empty()) {
    return mapped[index];
  }
  if (index < copied.size()) {
    return copied[index];
  }
  return {};
}

} // namespace

std::span<std::uint8_t> Request::input(std::size_t index) const {
  return choose(sends, pointers, index);
}

std::span<std::uint8_t> Request::output(std::size_t index) const {
  return choose(receives, receive_pointers, index);
}

void Request::copy_handle(std::shared_ptr<kernel::Object> object) {
  reply_copies.push_back(process.add_handle(std::move(object)));
}

const Service::Command *Service::find(std::uint32_t id) const {
  const auto found = commands_.find(id);
  return found == commands_.end() ? nullptr : &found->second;
}

void Service::on(std::uint32_t id, std::string_view name, Handler handler) {
  commands_[id] = {name, std::move(handler)};
}

void Service::accept(std::uint32_t id, std::string_view name) {
  on(id, name, [](Request &) {
    return kSuccess;
  });
}

} // namespace switchport::ipc
