#pragma once

#include <volk.h>

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace switchport::nvn {

/// A command that has the graphics card work.
struct MarkedCommand {
  std::uint64_t batch = 0;
  /// It runs before the rest of its batch.
  bool early = false;
  /// Text that lasts as long as the program.
  std::string_view kind;
  /// Hashes, 0 for none.
  std::array<std::uint64_t, 2> shaders{};
};

/// Marks each command where the driver can say which it had reached when the card was lost
/// (VK_NV_device_diagnostic_checkpoints). Elsewhere it does nothing.
class CommandMarks {
public:
  CommandMarks(VkQueue queue, bool offered);

  /// Goes in front of the command.
  void mark(VkCommandBuffer commands, const MarkedCommand &command);
  /// After a loss: which commands the card had begun and finished, and those in between, a line each.
  [[nodiscard]] std::vector<std::string> describe() const;

private:
  static constexpr std::size_t kKept = 1U << 16;
  struct Mark {
    std::uint64_t number = 0;
    MarkedCommand command;
  };
  /// Null when it is not known any more.
  [[nodiscard]] const Mark *find(const void *marker) const;

  VkQueue queue_;
  mutable std::mutex mutex_;
  std::uint64_t last_ = 0;
  /// A mark's place is its number modulo the size.
  std::vector<Mark> marks_;
};

} // namespace switchport::nvn
