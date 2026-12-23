cmake_minimum_required(VERSION 3.24)
project(switchport LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT TARGET lucent::lucent)
  set(SWITCHPORT_LUCENT_DIR "" CACHE PATH "Lucent checkout; empty fetches the pinned revision")
  if(SWITCHPORT_LUCENT_DIR)
    add_subdirectory("${SWITCHPORT_LUCENT_DIR}" "${CMAKE_BINARY_DIR}/lucent" EXCLUDE_FROM_ALL)
  else()
    include(FetchContent)
    FetchContent_Declare(lucent
      GIT_REPOSITORY https://github.com/SomeoneIsWorking/lucent.git
      GIT_TAG fb9066ce3d151653c7a25379f2f4ae5ba1eff403)
    FetchContent_MakeAvailable(lucent)
  endif()
endif()

# dynarmic looks for Boost's headers through CMake's own module.
set(CMAKE_POLICY_DEFAULT_CMP0167 OLD)
set(Boost_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/boost" CACHE PATH "" FORCE)
set(DYNARMIC_FRONTENDS "A64" CACHE STRING "" FORCE)
set(DYNARMIC_TESTS OFF CACHE BOOL "" FORCE)
set(DYNARMIC_USE_BUNDLED_EXTERNALS ON CACHE BOOL "" FORCE)
set(DYNARMIC_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
add_subdirectory(external/dynarmic EXCLUDE_FROM_ALL)

set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
add_subdirectory(external/opus EXCLUDE_FROM_ALL)

set(ASTCENC_CLI OFF CACHE BOOL "" FORCE)
set(ASTCENC_DECOMPRESSOR ON CACHE BOOL "" FORCE)
set(ASTCENC_WERROR OFF CACHE BOOL "" FORCE)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64|ARM64")
  set(SWITCHPORT_ASTC_CODE neon)
  set(ASTCENC_ISA_NEON ON CACHE BOOL "" FORCE)
else()
  set(SWITCHPORT_ASTC_CODE sse4.1)
  set(ASTCENC_ISA_SSE41 ON CACHE BOOL "" FORCE)
endif()
add_subdirectory(external/astc-encoder EXCLUDE_FROM_ALL)

find_package(Vulkan REQUIRED)
find_package(SDL3 REQUIRED CONFIG)
find_package(Threads REQUIRED)

set(SWITCHPORT_MANAGED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build/managed/lib" CACHE PATH
    "Folder of the native libraries tools/build_managed.py publishes")

foreach(library packages shaders)
  add_library(switchport_${library} SHARED IMPORTED GLOBAL)
  set_target_properties(switchport_${library} PROPERTIES
    IMPORTED_LOCATION "${SWITCHPORT_MANAGED_DIR}/switchport_${library}.so")
endforeach()

file(GLOB_RECURSE SWITCHPORT_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/switchport/*.cpp")
add_library(switchport STATIC ${SWITCHPORT_SOURCES})
add_library(switchport::switchport ALIAS switchport)
target_include_directories(switchport PUBLIC src PRIVATE external/dynarmic/src external/nvn external/volk)
target_include_directories(switchport SYSTEM PRIVATE external/vma/include)
target_compile_definitions(switchport PRIVATE VK_NO_PROTOTYPES)
target_compile_options(switchport PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_link_libraries(switchport
  PUBLIC lucent::lucent Vulkan::Headers
  PRIVATE dynarmic opus astcdec-${SWITCHPORT_ASTC_CODE}-static SDL3::SDL3 Threads::Threads ${CMAKE_DL_LIBS}
          switchport_packages switchport_shaders)
