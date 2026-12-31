cmake_minimum_required(VERSION 3.25)
project(try_mac LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Vulkan REQUIRED)
add_executable(try_mac try_mac.cpp virtual_core.cpp virtual_machine.cpp shared_space.cpp vulkan_layer.cpp)
target_compile_options(try_mac PRIVATE -Wall -Wextra -Wpedantic -Werror -gline-tables-only)
target_link_libraries(try_mac PRIVATE "-framework Hypervisor" Vulkan::Vulkan)
add_custom_command(
  TARGET try_mac POST_BUILD
  COMMAND codesign --force --sign - --entitlements "${CMAKE_CURRENT_SOURCE_DIR}/../../src/switchport/cpu/hypervisor.entitlements" $<TARGET_FILE:try_mac>
  VERBATIM)
