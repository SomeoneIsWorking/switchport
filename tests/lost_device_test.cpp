// Loses the graphics card as a driver reports it: when work is sent, also with earlier work unfinished whose wait then
// succeeds, and while work sent before is waited for. The stream has to say so once, stay usable for those who wait and
// end without the card.

#include "switchport/nvn/gpu_stream.h"

#include <lucent/log.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace switchport::nvn {

namespace {

constexpr std::chrono::seconds kLongEnough{5};

std::atomic<bool> wait_ends = false;

VKAPI_ATTR VkResult VKAPI_CALL refuse_work(VkQueue /*queue*/,
                                           std::uint32_t /*count*/,
                                           const VkSubmitInfo2 * /*work*/,
                                           VkFence /*fence*/) {
  return VK_ERROR_DEVICE_LOST;
}

VKAPI_ATTR VkResult VKAPI_CALL refuse_wait(VkDevice /*device*/,
                                           const VkSemaphoreWaitInfo * /*what*/,
                                           std::uint64_t /*timeout*/) {
  return VK_ERROR_DEVICE_LOST;
}

/// Vulkan lets a wait succeed after a loss.
VKAPI_ATTR VkResult VKAPI_CALL wait_late(VkDevice /*device*/,
                                         const VkSemaphoreWaitInfo * /*what*/,
                                         std::uint64_t /*timeout*/) {
  wait_ends.wait(false);
  return VK_SUCCESS;
}

FaultNames name_nothing() {
  return {.address =
              [](VkDeviceAddress) {
                return std::string("in no memory pool");
              },
          .written =
              [] {
                return std::vector<std::string>{};
              }};
}

bool holds(bool result, const char *what) {
  std::printf("%s: %s\n", result ? "holds" : "FAILS", what);
  return result;
}

/// What `file` says, which is gone after that.
std::string take_log(const std::string &file) {
  lucent::set_log_outputs({});
  std::ifstream stream(file);
  std::string log{std::istreambuf_iterator<char>(stream), {}};
  stream.close();
  std::filesystem::remove(file);
  return log;
}

bool lost_when_sending(const GpuDevice &device, const std::string &log_file) {
  lucent::set_log_outputs({.file = log_file});
  Timeline timeline;
  GpuStream stream(device, timeline, name_nothing());
  stream.note_shader(0xCCCC);
  stream.submit();
  const bool answered = stream.wait(1, kLongEnough) && !stream.lost();
  stream.note_shader(0x1234);
  const auto real = std::exchange(vkQueueSubmit2, &refuse_work);
  bool ended = false;
  try {
    stream.submit();
  } catch (const std::runtime_error &) {
    ended = true;
  }
  vkQueueSubmit2 = real;
  const bool named =
      take_log(log_file).find("batch 1 counts as finished, shaders 000000000000cccc") != std::string::npos;
  return holds(answered && ended && stream.lost() && named,
               "a loss while sending work ends the renderer, is known and names the work before it");
}

bool lost_with_work_unfinished(const GpuDevice &device, const std::string &log_file) {
  lucent::set_log_outputs({.file = log_file});
  const auto real_wait = std::exchange(vkWaitSemaphores, &wait_late);
  const auto real_submit = vkQueueSubmit2;
  {
    Timeline timeline;
    GpuStream stream(device, timeline, name_nothing());
    stream.note_shader(0xAAAA);
    stream.submit();
    stream.note_shader(0xBBBB);
    vkQueueSubmit2 = &refuse_work;
    try {
      stream.submit();
    } catch (const std::runtime_error &) {
      std::printf("the second batch is refused\n");
    }
    vkQueueSubmit2 = real_submit;
    device.wait_idle();
    wait_ends = true;
    wait_ends.notify_all();
  }
  vkWaitSemaphores = real_wait;
  const std::string log = take_log(log_file);
  const auto says = [&log](const char *words) {
    return log.find(words) != std::string::npos;
  };
  return holds(says("batch 1 is not finished") && says("aaaa") && says("batch 2 was refused") && says("bbbb") &&
                   says("driver"),
               "a loss with work unfinished is in the log with that work");
}

bool lost_while_waiting(const GpuDevice &device) {
  const auto real = std::exchange(vkWaitSemaphores, &refuse_wait);
  bool known = false;
  {
    Timeline timeline;
    GpuStream stream(device, timeline, name_nothing());
    stream.submit();
    stream.submit();
    known = stream.wait(2, kLongEnough) && stream.lost();
  }
  vkWaitSemaphores = real;
  return holds(known, "a loss while waiting is known and keeps nobody waiting");
}

} // namespace

} // namespace switchport::nvn

int main(int /*count*/, char **arguments) {
  constexpr std::array kExtensions = {VK_KHR_SURFACE_EXTENSION_NAME};
  try {
    const switchport::nvn::GpuDevice device(kExtensions);
    const std::string log_file = std::string(arguments[0]) + ".log";
    const bool sending = switchport::nvn::lost_when_sending(device, log_file);
    const bool unfinished = switchport::nvn::lost_with_work_unfinished(device, log_file);
    const bool waiting = switchport::nvn::lost_while_waiting(device);
    return sending && unfinished && waiting ? 0 : 1;
  } catch (const std::exception &error) {
    std::printf("no graphics card to test with: %s\n", error.what());
    return 1;
  }
}
