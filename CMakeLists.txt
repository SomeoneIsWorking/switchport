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
      GIT_TAG 5981606a632a8fc4baea89eb0b600986e07dbca3)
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

# Only the headers: the driver is loaded while the program runs.
find_package(VulkanHeaders CONFIG QUIET)
if(NOT TARGET Vulkan::Headers)
  find_package(Vulkan REQUIRED)
endif()
find_package(SDL3 REQUIRED CONFIG)
find_package(Threads REQUIRED)

if(WIN32)
  set(SWITCHPORT_MANAGED_RUNTIME win-x64)
  set(SWITCHPORT_MANAGED_SUFFIX dll)
else()
  set(SWITCHPORT_MANAGED_RUNTIME lib)
  set(SWITCHPORT_MANAGED_SUFFIX so)
endif()
set(SWITCHPORT_MANAGED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build/managed/${SWITCHPORT_MANAGED_RUNTIME}" CACHE PATH
    "Folder of the native libraries tools/build_managed.py publishes")

foreach(library packages shaders)
  add_library(switchport_${library} SHARED IMPORTED GLOBAL)
  set(switchport_library "${SWITCHPORT_MANAGED_DIR}/switchport_${library}.${SWITCHPORT_MANAGED_SUFFIX}")
  # The MinGW linker takes a DLL as its own import library.
  set_target_properties(switchport_${library} PROPERTIES
    IMPORTED_LOCATION "${switchport_library}" IMPORTED_IMPLIB "${switchport_library}")
endforeach()

file(GLOB_RECURSE SWITCHPORT_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/switchport/*.cpp")
if(WIN32)
  list(FILTER SWITCHPORT_SOURCES EXCLUDE REGEX "_posix\\.cpp$")
else()
  list(FILTER SWITCHPORT_SOURCES EXCLUDE REGEX "_windows\\.cpp$")
endif()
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
if(WIN32)
  # Translating code asks for millions of small pieces of memory, which the heap of Windows is slow at.
  set(MI_BUILD_SHARED OFF CACHE BOOL "" FORCE)
  set(MI_BUILD_OBJECT OFF CACHE BOOL "" FORCE)
  set(MI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(MI_OVERRIDE OFF CACHE BOOL "" FORCE)
  add_subdirectory(external/mimalloc EXCLUDE_FROM_ALL)
  target_link_libraries(switchport PRIVATE mimalloc-static)
endif()

# Maintainer tools, built only when named.
enable_testing()
add_executable(switchport_tests EXCLUDE_FROM_ALL tests/shader_sections_test.cpp)
target_compile_options(switchport_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_include_directories(switchport_tests SYSTEM PRIVATE external/nvn)
target_link_libraries(switchport_tests PRIVATE switchport)
add_test(NAME switchport_tests COMMAND switchport_tests)
add_executable(switchport_program_test EXCLUDE_FROM_ALL tests/program_test.cpp)
target_compile_options(switchport_program_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_link_libraries(switchport_program_test PRIVATE switchport)
add_test(NAME switchport_program_test COMMAND switchport_program_test)
add_executable(switchport_sound_test EXCLUDE_FROM_ALL tests/sound_output_test.cpp)
target_compile_options(switchport_sound_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
target_link_libraries(switchport_sound_test PRIVATE switchport SDL3::SDL3)
add_test(NAME switchport_sound_test COMMAND switchport_sound_test ${CMAKE_CURRENT_BINARY_DIR})

foreach(tool replay_translation merge_history)
  add_executable(switchport_${tool} EXCLUDE_FROM_ALL tools/${tool}.cpp)
  target_compile_options(switchport_${tool} PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_link_libraries(switchport_${tool} PRIVATE switchport)
endforeach()
