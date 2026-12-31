# The graphics card's trial as a library for a phone: the parts of the renderer it needs, nothing of a game.
cmake_minimum_required(VERSION 3.24)
project(switchport_card_trial LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(SWITCHPORT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(SWITCHPORT_LUCENT_DIR "" CACHE PATH "Lucent checkout (needed)")
add_subdirectory("${SWITCHPORT_LUCENT_DIR}" "${CMAKE_BINARY_DIR}/lucent" EXCLUDE_FROM_ALL)

# The NDK's own headers are older than the extensions the renderer asks for.
set(SWITCHPORT_VULKAN_HEADERS "" CACHE PATH "Vulkan-Headers checkout (needed)")

set(NVN "${SWITCHPORT}/src/switchport/nvn")
add_library(cardtrial SHARED
  card_trial.cpp
  "${NVN}/card_report.cpp"
  "${NVN}/command_marks.cpp"
  "${NVN}/descriptor_layout.cpp"
  "${NVN}/descriptor_sets.cpp"
  "${NVN}/device_fault.cpp"
  "${NVN}/draw_state.cpp"
  "${NVN}/formats.cpp"
  "${NVN}/gpu_device.cpp"
  "${NVN}/gpu_stream.cpp"
  "${NVN}/nothing_bound.cpp"
  "${NVN}/pipelines.cpp"
  "${NVN}/plain_card.cpp"
  "${NVN}/plain_trial.cpp"
  "${NVN}/pool_changes.cpp"
  "${NVN}/pool_copy.cpp"
  "${NVN}/pools.cpp"
  "${NVN}/samplers.cpp"
  "${NVN}/trial_bench.cpp"
  "${NVN}/trial_ways.cpp"
  "${NVN}/vulkan_libraries.cpp"
  "${SWITCHPORT}/src/switchport/cpu/system_tick.cpp"
  "${SWITCHPORT}/src/switchport/memory/host_pages_posix.cpp"
  "${SWITCHPORT}/src/switchport/timeline/timeline.cpp")
target_include_directories(cardtrial PRIVATE "${SWITCHPORT}/src")
target_include_directories(cardtrial SYSTEM PRIVATE
  "${SWITCHPORT_VULKAN_HEADERS}/include"
  "${SWITCHPORT}/external/nvn" "${SWITCHPORT}/external/volk" "${SWITCHPORT}/external/vma/include")
target_compile_definitions(cardtrial PRIVATE VK_NO_PROTOTYPES)
target_compile_options(cardtrial PRIVATE -Wall -Wextra -fvisibility=hidden -ffunction-sections -fdata-sections)
target_link_options(cardtrial PRIVATE -Wl,--gc-sections -Wl,--no-undefined)
target_link_libraries(cardtrial PRIVATE lucent::lucent log)
