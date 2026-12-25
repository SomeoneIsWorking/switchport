#include "switchport/nvn/command_marks.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <tuple>

namespace switchport::nvn {

namespace {

/// A card that got this far, about a minute into a game, works without its marks from then on: they take time.
constexpr std::uint64_t kLastMarkedBatch = 20'000;
constexpr std::size_t kLongestList = 40;

/// As the graphics card runs them.
auto order(const MarkedCommand &command, std::uint64_t number) {
  return std::tuple(command.batch, !command.early, number);
}

std::string describe_command(const MarkedCommand &command) {
  std::string text = std::format("{} in batch {}", command.kind, command.batch);
  for (const std::uint64_t shader : command.shaders) {
    if (shader != 0) {
      std::format_to(std::back_inserter(text), " {:016x}", shader);
    }
  }
  return text;
}

} // namespace

CommandMarks::CommandMarks(VkQueue queue, bool offered) : queue_(queue), marks_(offered ? kKept : 0) {}

void CommandMarks::mark(VkCommandBuffer commands, const MarkedCommand &command) {
  if (marks_.empty() || command.batch > kLastMarkedBatch) {
    return;
  }
  std::uint64_t number = 0;
  {
    const std::lock_guard lock(mutex_);
    number = ++last_;
    marks_[number % kKept] = {.number = number, .command = command};
  }
  // The driver hands the pointer back and never follows it.
  vkCmdSetCheckpointNV(commands, reinterpret_cast<const void *>(number)); // NOLINT(performance-no-int-to-ptr)
}

const CommandMarks::Mark *CommandMarks::find(const void *marker) const {
  const auto number = reinterpret_cast<std::uint64_t>(marker);
  const Mark &mark = marks_[number % kKept];
  return number != 0 && mark.number == number ? &mark : nullptr;
}

std::vector<std::string> CommandMarks::describe() const {
  if (marks_.empty()) {
    return {"the driver cannot say which command it had reached"};
  }
  std::uint32_t count = 0;
  vkGetQueueCheckpointDataNV(queue_, &count, nullptr);
  std::vector<VkCheckpointDataNV> reached(
      count, {.sType = VK_STRUCTURE_TYPE_CHECKPOINT_DATA_NV, .pNext = nullptr, .stage = {}, .pCheckpointMarker = {}});
  vkGetQueueCheckpointDataNV(queue_, &count, reached.data());
  reached.resize(count);

  std::vector<std::string> lines;
  const Mark *begun = nullptr;
  const Mark *finished = nullptr;
  const std::lock_guard lock(mutex_);
  for (const VkCheckpointDataNV &each : reached) {
    const Mark *mark = find(each.pCheckpointMarker);
    if (each.stage == VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT) {
      begun = mark;
    } else if (each.stage == VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT) {
      finished = mark;
    }
    lines.push_back(std::format("the card's stage {:#x} had reached {}",
                                static_cast<std::uint32_t>(each.stage),
                                mark == nullptr ? "an unknown command" : describe_command(mark->command)));
  }
  if (reached.empty()) {
    lines.emplace_back("the driver names no command it had reached");
  }
  if (begun == nullptr || finished == nullptr) {
    return lines;
  }
  const auto first = order(finished->command, finished->number);
  const auto last = order(begun->command, begun->number);
  std::vector<const Mark *> open;
  for (const Mark &mark : marks_) {
    if (mark.number != 0 && order(mark.command, mark.number) >= first && order(mark.command, mark.number) <= last) {
      open.push_back(&mark);
    }
  }
  std::ranges::sort(open, {}, [](const Mark *mark) {
    return order(mark->command, mark->number);
  });
  lines.push_back(std::format("{} commands may not have been finished", open.size()));
  for (const Mark *mark : open) {
    if (lines.size() > kLongestList) {
      lines.emplace_back("and more");
      break;
    }
    lines.push_back("open: " + describe_command(mark->command));
  }
  return lines;
}

} // namespace switchport::nvn
