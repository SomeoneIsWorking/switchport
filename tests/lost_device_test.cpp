// Loses the graphics card in two ways, as a driver reports it: when work is sent, and while work sent before is waited
// for. The stream has to say so once, stay usable for those who wait and end without the card.

#include "switchport/nvn/gpu_stream.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace switchport::nvn {

namespace {

constexpr std::chrono::seconds kLongEnough{5};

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

std::string name_nothing(VkDeviceAddress /*address*/) {
  return "in no memory pool";
}

bool holds(bool result, const char *what) {
  std::printf("%s: %s\n", result ? "holds" : "FAILS", what);
  return result;
}

bool lost_when_sending(const GpuDevice &device) {
  Timeline timeline;
  GpuStream stream(device, timeline, name_nothing);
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
  return holds(answered && ended && stream.lost(), "a loss while sending work ends the renderer and is known");
}

bool lost_while_waiting(const GpuDevice &device) {
  const auto real = std::exchange(vkWaitSemaphores, &refuse_wait);
  bool known = false;
  {
    Timeline timeline;
    GpuStream stream(device, timeline, name_nothing);
    stream.submit();
    stream.submit();
    known = stream.wait(2, kLongEnough) && stream.lost();
  }
  vkWaitSemaphores = real;
  return holds(known, "a loss while waiting is known and keeps nobody waiting");
}

} // namespace

} // namespace switchport::nvn

int main() {
  constexpr std::array kExtensions = {VK_KHR_SURFACE_EXTENSION_NAME};
  try {
    const switchport::nvn::GpuDevice device(kExtensions);
    const bool sending = switchport::nvn::lost_when_sending(device);
    const bool waiting = switchport::nvn::lost_while_waiting(device);
    return sending && waiting ? 0 : 1;
  } catch (const std::exception &error) {
    std::printf("no graphics card to test with: %s\n", error.what());
    return 1;
  }
}
