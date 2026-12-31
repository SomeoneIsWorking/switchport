#include "switchport/nvn/card_report.h"

#include "switchport/nvn/descriptor_layout.h"
#include "switchport/nvn/gpu_device.h"
#include "switchport/nvn/plain_trial.h"
#include "switchport/nvn/trial_bench.h"

#include <algorithm>
#include <exception>
#include <format>
#include <string>

namespace switchport::nvn {

namespace {

using Line = std::function<void(std::string_view)>;

std::string_view title_of(ShaderUse way) {
  switch (way) {
  case ShaderUse::Objects:
    return "Shader objects and descriptor buffers";
  case ShaderUse::ObjectsAndSets:
    return "Shader objects and descriptor sets";
  case ShaderUse::Pipelines:
    return "Pipelines and descriptor sets";
  case ShaderUse::Plain:
    return "The plain way";
  default:
    return "The narrow way";
  }
}

void describe(const GpuDevice &device, const Line &line) {
  VkPhysicalDeviceDriverProperties driver{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES,
                                          .pNext = nullptr,
                                          .driverID = VK_DRIVER_ID_MAX_ENUM,
                                          .driverName = {},
                                          .driverInfo = {},
                                          .conformanceVersion = {}};
  VkPhysicalDeviceProperties2 card{};
  card.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
  card.pNext = &driver;
  vkGetPhysicalDeviceProperties2(device.physical(), &card);
  std::string info(static_cast<const char *>(driver.driverInfo));
  std::ranges::replace(info, '\n', ' ');
  const std::uint32_t version = card.properties.apiVersion;
  line(std::format("Card: {}", static_cast<const char *>(card.properties.deviceName)));
  line(std::format("Driver: {} {}, number {:#x}",
                   static_cast<const char *>(driver.driverName),
                   info,
                   card.properties.driverVersion));
  line(std::format(
      "Vulkan: {}.{}.{}", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version), VK_API_VERSION_PATCH(version)));
  std::string_view use;
  for (const DriverExtension &extension : device.extensions()) {
    if (extension.use != use) {
      use = extension.use;
      line(std::format("Extensions, {}:", use));
    }
    line(std::format("  {} {}", extension.present ? "present" : "MISSING", extension.name));
  }
}

bool has(const GpuDevice &device, std::string_view name) {
  return std::ranges::any_of(device.extensions(), [name](const DriverExtension &extension) {
    return extension.present && extension.name == name;
  });
}

void try_way(const GpuDevice &device, const Line &line) {
  line(std::format("{}:", title_of(device.shader_use())));
  const DescriptorLayout layout(device);
  TrialBench bench(device, layout);
  for (const TrialWork work : kTrialWorks) {
    if (!bench.can(work)) {
      line(std::format("  not tried: {}, the driver cannot share the program's memory", name_of(work)));
      continue;
    }
    line(std::format("  trying {}", name_of(work)));
    if (!bench.survives(work)) {
      line(std::format("RESULT {}: FAIL, {} loses the card", title_of(device.shader_use()), name_of(work)));
      return;
    }
    line("  pass");
  }
  line(std::format("RESULT {}: pass", title_of(device.shader_use())));
}

/// The renderer's own parts at work, with results that are looked at.
void try_plain(ShaderUse way, const Line &line) {
  const GpuDevice device({}, way, DriverNeeds::Renderer);
  if (device.shader_use() != way) {
    line(std::format("RESULT {}: not possible, the driver lacks what it needs", title_of(way)));
    return;
  }
  line(std::format("{}:", title_of(way)));
  const DescriptorLayout layout(device);
  PlainTrial trial(device, layout);
  for (const PlainTrial::Work work : PlainTrial::kWorks) {
    line(std::format("  trying {}", PlainTrial::name_of(work)));
    if (const std::string wrong = trial.wrong_with(work); !wrong.empty()) {
      line(std::format("RESULT {}: FAIL, {}: {}", title_of(way), PlainTrial::name_of(work), wrong));
      return;
    }
    line("  pass");
  }
  line(std::format("RESULT {}: pass, {} pipelines", title_of(way), trial.pipelines()));
}

/// Another way's failure must not keep this one from being tried.
void guarded(ShaderUse way, const Line &line, const std::function<void()> &trial) {
  try {
    trial();
  } catch (const std::exception &error) {
    line(std::format("RESULT {}: FAIL, {}", title_of(way), error.what()));
  }
}

} // namespace

void report_card(const Line &line) {
  bool objects = false;
  bool descriptor_buffers = false;
  guarded(ShaderUse::Pipelines, line, [&] {
    const GpuDevice device({}, ShaderUse::Pipelines, DriverNeeds::Trial);
    describe(device, line);
    objects = has(device, VK_EXT_SHADER_OBJECT_EXTENSION_NAME);
    descriptor_buffers = has(device, VK_EXT_DESCRIPTOR_BUFFER_EXTENSION_NAME);
    try_way(device, line);
  });
  for (const ShaderUse way : {ShaderUse::ObjectsAndSets, ShaderUse::Objects}) {
    if (!objects || (uses_descriptor_buffers(way) && !descriptor_buffers)) {
      line(std::format("RESULT {}: not possible, the driver lacks them", title_of(way)));
      continue;
    }
    guarded(way, line, [&] {
      const GpuDevice device({}, way, DriverNeeds::Trial);
      if (device.shader_use() != way) {
        line(std::format("RESULT {}: not possible, the driver has them switched off", title_of(way)));
        return;
      }
      try_way(device, line);
    });
  }
  for (const ShaderUse way : {ShaderUse::Plain, ShaderUse::Narrow}) {
    guarded(way, line, [&] {
      try_plain(way, line);
    });
  }
  line("End of the trial");
}

} // namespace switchport::nvn
