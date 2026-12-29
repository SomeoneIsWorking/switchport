#include "switchport/nvn/swapchain.h"

#include <lucent/log.h>

#include <algorithm>
#include <array>
#include <stdexcept>

namespace switchport::nvn {

namespace {

constexpr VkImageSubresourceRange kWholePicture{
    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .baseMipLevel = 0, .levelCount = 1, .baseArrayLayer = 0, .layerCount = 1};
/// A picture this little narrower than the window is shown as it is: widening it would only blur it.
constexpr double kUnscaledPixels = 4;
constexpr VkImageSubresourceLayers kFirstLevel{
    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1};

bool is_srgb(VkFormat format) {
  return format == VK_FORMAT_R8G8B8A8_SRGB || format == VK_FORMAT_B8G8R8A8_SRGB ||
         format == VK_FORMAT_A8B8G8R8_SRGB_PACK32;
}

VkSemaphore create_semaphore(const GpuDevice &device) {
  const VkSemaphoreCreateInfo info{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = nullptr, .flags = 0};
  VkSemaphore semaphore = VK_NULL_HANDLE;
  check(vkCreateSemaphore(device.handle(), &info, nullptr, &semaphore), "create a semaphore");
  return semaphore;
}

struct Transition {
  VkImageLayout from;
  VkImageLayout to;
  VkAccessFlags2 written;
  VkAccessFlags2 wanted;
};

void change_layout(VkCommandBuffer commands, VkImage image, const Transition &transition) {
  const VkImageMemoryBarrier2 barrier{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                      .pNext = nullptr,
                                      .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                      .srcAccessMask = transition.written,
                                      .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                                      .dstAccessMask = transition.wanted,
                                      .oldLayout = transition.from,
                                      .newLayout = transition.to,
                                      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                      .image = image,
                                      .subresourceRange = kWholePicture};
  const VkDependencyInfo dependency{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                                    .pNext = nullptr,
                                    .dependencyFlags = 0,
                                    .memoryBarrierCount = 0,
                                    .pMemoryBarriers = nullptr,
                                    .bufferMemoryBarrierCount = 0,
                                    .pBufferMemoryBarriers = nullptr,
                                    .imageMemoryBarrierCount = 1,
                                    .pImageMemoryBarriers = &barrier};
  vkCmdPipelineBarrier2(commands, &dependency);
}

} // namespace

Swapchain::Swapchain(const GpuDevice &device, const host::PictureSurface &surface)
    : device_(device), window_(surface), surface_(surface.create(device.instance())) {
  VkBool32 supported = VK_FALSE;
  check(vkGetPhysicalDeviceSurfaceSupportKHR(device.physical(), device.queue_family(), surface_, &supported),
        "ask about the window");
  if (supported == VK_FALSE) {
    throw std::runtime_error("the graphics card cannot draw into the window");
  }
}

Swapchain::~Swapchain() {
  destroy();
  vkDestroySurfaceKHR(device_.instance(), surface_, nullptr);
}

void Swapchain::destroy() {
  if (swapchain_ == VK_NULL_HANDLE) {
    return;
  }
  device_.wait_idle();
  for (const Target &target : targets_) {
    vkDestroySemaphore(device_.handle(), target.drawn, nullptr);
  }
  for (VkSemaphore semaphore : acquired_) {
    vkDestroySemaphore(device_.handle(), semaphore, nullptr);
  }
  targets_.clear();
  acquired_.clear();
  vkDestroySwapchainKHR(device_.handle(), swapchain_, nullptr);
  swapchain_ = VK_NULL_HANDLE;
}

VkSurfaceFormatKHR Swapchain::choose_format(bool is_srgb) const {
  std::uint32_t count = 0;
  check(vkGetPhysicalDeviceSurfaceFormatsKHR(device_.physical(), surface_, &count, nullptr), "list window formats");
  std::vector<VkSurfaceFormatKHR> formats(count);
  check(vkGetPhysicalDeviceSurfaceFormatsKHR(device_.physical(), surface_, &count, formats.data()),
        "list window formats");
  // Of the picture's own kind, so its bytes reach the display as the program wrote them.
  const std::array wanted = is_srgb ? std::array{VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB}
                                    : std::array{VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM};
  for (const VkSurfaceFormatKHR &format : formats) {
    if (format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
        std::ranges::find(wanted, format.format) != wanted.end()) {
      return format;
    }
  }
  throw std::runtime_error("the window takes no 8-bit colours");
}

VkPresentModeKHR Swapchain::choose_mode() const {
  if (window_.follows_display()) {
    return VK_PRESENT_MODE_FIFO_KHR;
  }
  std::uint32_t count = 0;
  check(vkGetPhysicalDeviceSurfacePresentModesKHR(device_.physical(), surface_, &count, nullptr), "list present modes");
  std::vector<VkPresentModeKHR> modes(count);
  check(vkGetPhysicalDeviceSurfacePresentModesKHR(device_.physical(), surface_, &count, modes.data()),
        "list present modes");
  for (const VkPresentModeKHR mode : {VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR}) {
    if (std::ranges::find(modes, mode) != modes.end()) {
      return mode;
    }
  }
  return VK_PRESENT_MODE_FIFO_KHR;
}

void Swapchain::create(host::PictureSurface::Size size, bool is_srgb) {
  destroy();
  VkSurfaceCapabilitiesKHR limits;
  check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device_.physical(), surface_, &limits), "ask about the window");
  VkExtent2D extent = limits.currentExtent;
  if (extent.width == UINT32_MAX) {
    extent = {.width = std::clamp(size.width, limits.minImageExtent.width, limits.maxImageExtent.width),
              .height = std::clamp(size.height, limits.minImageExtent.height, limits.maxImageExtent.height)};
  }
  if (extent.width == 0 || extent.height == 0) {
    return;
  }
  const VkSurfaceFormatKHR format = choose_format(is_srgb);
  const std::uint32_t most = limits.maxImageCount == 0 ? UINT32_MAX : limits.maxImageCount;
  const VkSwapchainCreateInfoKHR info{
      .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
      .pNext = nullptr,
      .flags = 0,
      .surface = surface_,
      .minImageCount = std::min(limits.minImageCount + 1, most),
      .imageFormat = format.format,
      .imageColorSpace = format.colorSpace,
      .imageExtent = extent,
      .imageArrayLayers = 1,
      .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
      .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
      .queueFamilyIndexCount = 0,
      .pQueueFamilyIndices = nullptr,
      .preTransform = limits.currentTransform,
      .compositeAlpha = (limits.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) != 0
                            ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                            : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
      .presentMode = choose_mode(),
      .clipped = VK_TRUE,
      .oldSwapchain = VK_NULL_HANDLE,
  };
  check(vkCreateSwapchainKHR(device_.handle(), &info, nullptr, &swapchain_), "create the window's pictures");
  std::uint32_t count = 0;
  check(vkGetSwapchainImagesKHR(device_.handle(), swapchain_, &count, nullptr), "list the window's pictures");
  std::vector<VkImage> images(count);
  check(vkGetSwapchainImagesKHR(device_.handle(), swapchain_, &count, images.data()), "list the window's pictures");
  for (VkImage image : images) {
    targets_.push_back({.image = image, .drawn = create_semaphore(device_)});
  }
  for (std::uint32_t i = 0; i <= count; ++i) {
    acquired_.push_back(create_semaphore(device_));
  }
  next_acquired_ = 0;
  size_ = {.width = extent.width, .height = extent.height};
  is_srgb_ = is_srgb;
  outdated_ = false;
  lucent::info("window", "{}x{}, {} pictures", extent.width, extent.height, count);
}

bool Swapchain::prepare(bool is_srgb) {
  const host::PictureSurface::Size size = window_.size();
  if (size.width == 0 || size.height == 0) {
    return false;
  }
  if (outdated_ || size.width != size_.width || size.height != size_.height || is_srgb != is_srgb_) {
    create(size, is_srgb);
  }
  return swapchain_ != VK_NULL_HANDLE;
}

std::optional<PresentSync> Swapchain::draw(VkCommandBuffer commands, const Image &picture, bool upper_left) {
  if (!prepare(is_srgb(picture.format))) {
    return std::nullopt;
  }
  VkSemaphore acquired = acquired_.at(next_acquired_);
  const VkResult result =
      vkAcquireNextImageKHR(device_.handle(), swapchain_, UINT64_MAX, acquired, VK_NULL_HANDLE, &current_);
  if (result == VK_ERROR_OUT_OF_DATE_KHR) {
    outdated_ = true;
    return std::nullopt;
  }
  check(result, "take a picture of the window");
  next_acquired_ = (next_acquired_ + 1) % acquired_.size();
  copy(commands, picture, upper_left);
  return PresentSync{.wait = acquired, .signal = targets_.at(current_).drawn};
}

void Swapchain::copy(VkCommandBuffer commands, const Image &picture, bool upper_left) const {
  VkImage target = targets_.at(current_).image;
  change_layout(commands,
                target,
                {.from = VK_IMAGE_LAYOUT_UNDEFINED,
                 .to = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 .written = VK_ACCESS_2_NONE,
                 .wanted = VK_ACCESS_2_TRANSFER_WRITE_BIT});
  double scale = std::min(static_cast<double>(size_.width) / picture.extent.width,
                          static_cast<double>(size_.height) / picture.extent.height);
  if (scale > 1 && picture.extent.width * (scale - 1) <= kUnscaledPixels) {
    scale = 1;
  }
  const auto width = std::min(static_cast<std::uint32_t>(picture.extent.width * scale + 0.5), size_.width);
  const auto height = std::min(static_cast<std::uint32_t>(picture.extent.height * scale + 0.5), size_.height);
  if (width != size_.width || height != size_.height) {
    const VkClearColorValue black{.float32 = {0, 0, 0, 1}};
    vkCmdClearColorImage(commands, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &kWholePicture);
    change_layout(commands,
                  target,
                  {.from = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   .to = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   .written = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                   .wanted = VK_ACCESS_2_TRANSFER_WRITE_BIT});
  }
  const auto left = static_cast<std::int32_t>((size_.width - width) / 2);
  const auto top = static_cast<std::int32_t>((size_.height - height) / 2);
  const auto right = left + static_cast<std::int32_t>(width);
  const auto bottom = top + static_cast<std::int32_t>(height);
  const VkImageBlit region{.srcSubresource = kFirstLevel,
                           .srcOffsets = {{.x = 0, .y = 0, .z = 0},
                                          {.x = static_cast<std::int32_t>(picture.extent.width),
                                           .y = static_cast<std::int32_t>(picture.extent.height),
                                           .z = 1}},
                           .dstSubresource = kFirstLevel,
                           .dstOffsets = {{.x = left, .y = upper_left ? top : bottom, .z = 0},
                                          {.x = right, .y = upper_left ? bottom : top, .z = 1}}};
  vkCmdBlitImage(commands,
                 picture.handle,
                 VK_IMAGE_LAYOUT_GENERAL,
                 target,
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 1,
                 &region,
                 VK_FILTER_LINEAR);
  change_layout(commands,
                target,
                {.from = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 .to = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                 .written = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 .wanted = VK_ACCESS_2_NONE});
}

void Swapchain::present() {
  const VkPresentInfoKHR info{.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                              .pNext = nullptr,
                              .waitSemaphoreCount = 1,
                              .pWaitSemaphores = &targets_.at(current_).drawn,
                              .swapchainCount = 1,
                              .pSwapchains = &swapchain_,
                              .pImageIndices = &current_,
                              .pResults = nullptr};
  const VkResult result = vkQueuePresentKHR(device_.queue(), &info);
  if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
    outdated_ = true;
    return;
  }
  check(result, "show a picture");
}

} // namespace switchport::nvn
