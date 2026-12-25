#include "switchport/nvn/image_addresses.h"

#include <format>
#include <utility>

namespace switchport::nvn {

namespace {

constexpr std::size_t kFreedKept = 256;
constexpr std::size_t kWrittenShown = 32;
constexpr std::uint64_t kPage = 0x1000;
constexpr std::uint64_t kLower = 0xFFFF'FFFF;

} // namespace

void ImageAddresses::add(VkImage image, VmaAllocation allocation, bool is_storage, VkExtent3D extent) {
  VmaAllocationInfo info{};
  vmaGetAllocationInfo(device_.allocator(), allocation, &info);
  const Place place{
      .address = find_address(allocation), .bytes = info.size, .extent = extent, .is_storage = is_storage};
  const std::lock_guard lock(mutex_);
  places_[image] = place;
}

void ImageAddresses::remove(VkImage image) {
  const std::lock_guard lock(mutex_);
  const auto found = places_.find(image);
  if (found == places_.end()) {
    return;
  }
  Place place = found->second;
  places_.erase(found);
  place.is_freed = true;
  freed_.push_front(place);
  if (freed_.size() > kFreedKept) {
    freed_.pop_back();
  }
}

VkDeviceAddress ImageAddresses::find_address(VmaAllocation allocation) const {
  VmaAllocationInfo2 info{};
  vmaGetAllocationInfo2(device_.allocator(), allocation, &info);
  // Memory made for one image takes no buffer.
  if (info.dedicatedMemory != VK_FALSE) {
    return 0;
  }
  // Vulkan tells the address of buffers only, so one is put in the image's place for a moment.
  const VkBufferCreateInfo buffer_info{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                                       .pNext = nullptr,
                                       .flags = 0,
                                       .size = 16,
                                       .usage = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                                       .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                                       .queueFamilyIndexCount = 0,
                                       .pQueueFamilyIndices = nullptr};
  VkBuffer buffer = VK_NULL_HANDLE;
  if (vkCreateBuffer(device_.handle(), &buffer_info, nullptr, &buffer) != VK_SUCCESS) {
    return 0;
  }
  VkMemoryRequirements needs;
  vkGetBufferMemoryRequirements(device_.handle(), buffer, &needs);
  VkDeviceAddress address = 0;
  const VmaAllocationInfo &memory = info.allocationInfo;
  if ((needs.memoryTypeBits >> memory.memoryType & 1U) != 0 && memory.offset % needs.alignment == 0 &&
      needs.size <= memory.size &&
      vkBindBufferMemory(device_.handle(), buffer, memory.deviceMemory, memory.offset) == VK_SUCCESS) {
    const VkBufferDeviceAddressInfo question{
        .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .pNext = nullptr, .buffer = buffer};
    address = vkGetBufferDeviceAddress(device_.handle(), &question);
  }
  vkDestroyBuffer(device_.handle(), buffer, nullptr);
  return address;
}

std::string ImageAddresses::describe(const Place &place) {
  const std::string where =
      place.address == 0 ? std::string("at an unknown address") : std::format("at {:#x}", place.address);
  return std::format("{}{} of {}x{}x{}, {:#x} bytes {}",
                     place.is_freed ? "a freed " : "an ",
                     place.is_storage ? "image shaders write" : "image",
                     place.extent.width,
                     place.extent.height,
                     place.extent.depth,
                     place.bytes,
                     where);
}

std::optional<std::string> ImageAddresses::name(VkDeviceAddress address) const {
  const std::lock_guard lock(mutex_);
  std::optional<std::string> cut;
  const auto look = [&](const Place &place) -> std::optional<std::string> {
    if (place.address == 0) {
      return std::nullopt;
    }
    // Drivers name the page.
    const VkDeviceAddress first = place.address / kPage * kPage;
    const std::uint64_t bytes = place.address + place.bytes - first;
    if (address >= first && address - first < bytes) {
      return "in " + describe(place);
    }
    if (!cut && address <= kLower && ((address - first) & kLower) < bytes) {
      cut = "in no image, but in the lower 32 bits of " + describe(place);
    }
    return std::nullopt;
  };
  for (const auto &[image, place] : places_) {
    if (auto found = look(place)) {
      return found;
    }
  }
  for (const Place &place : freed_) {
    if (auto found = look(place)) {
      return found;
    }
  }
  return cut;
}

std::vector<std::string> ImageAddresses::describe_written() const {
  const std::lock_guard lock(mutex_);
  std::vector<std::string> lines;
  for (const auto &[image, place] : places_) {
    if (place.is_storage && lines.size() < kWrittenShown) {
      lines.push_back(describe(place));
    }
  }
  return lines;
}

} // namespace switchport::nvn
