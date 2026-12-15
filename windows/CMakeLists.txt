# The Flutter tooling requires that developers have a version of Visual Studio
# installed that includes CMake 3.14 or later. You should not increase this
# version, as doing so will cause the plugin to fail to compile for some
# customers of the plugin.
cmake_minimum_required(VERSION 3.14)

# Project-level configuration.
set(PROJECT_NAME "openvpn_flutter_windows")
project(${PROJECT_NAME} LANGUAGES CXX)

# Explicitly opt in to modern CMake behaviors to avoid warnings with recent
# versions of CMake.
cmake_policy(VERSION 3.14...3.25)

# This value is used when generating builds using this plugin, so it must
# not be changed
set(PLUGIN_NAME "openvpn_flutter_windows_plugin")

# Any new source files that you add to the plugin should be added here.
list(APPEND PLUGIN_SOURCES
  "direct_launcher.cpp"
  "direct_launcher.h"
  "interactive_service.cpp"
  "interactive_service.h"
  "interactive_service_protocol.cpp"
  "interactive_service_protocol.h"
  "launch_mode.h"
  "management_client.cpp"
  "management_client.h"
  "management_password_file.cpp"
  "management_password_file.h"
  "management_protocol.cpp"
  "management_protocol.h"
  "management_state.cpp"
  "management_state.h"
  "openvpn_flutter_windows_plugin.cpp"
  "openvpn_flutter_windows_plugin.h"
  "openvpn_installation.cpp"
  "openvpn_installation.h"
  "platform_dispatcher.cpp"
  "platform_dispatcher.h"
  "private_files.cpp"
  "private_files.h"
  "service_launcher.cpp"
  "service_launcher.h"
  "tcp_socket.cpp"
  "tcp_socket.h"
  "vpn_session.cpp"
  "vpn_session.h"
)

# Win32 libraries beyond the MSVC defaults (advapi32 for the registry and the
# service manager is one of them): version.lib reads openvpn.exe's version,
# ws2_32.lib is Winsock for the management interface. shell32 and ole32 find
# %LOCALAPPDATA% (SHGetKnownFolderPath, CoTaskMemFree); they are MSVC
# defaults too, listed to be explicit.
set(PLUGIN_SYSTEM_LIBRARIES version ws2_32 shell32 ole32)

# Define the plugin library target. Its name must not be changed (see comment
# on PLUGIN_NAME above).
add_library(${PLUGIN_NAME} SHARED
  "include/openvpn_flutter_windows/openvpn_flutter_windows_plugin_c_api.h"
  "openvpn_flutter_windows_plugin_c_api.cpp"
  ${PLUGIN_SOURCES}
)

# Apply a standard set of build settings that are configured in the
# application-level CMakeLists.txt. This can be removed for plugins that want
# full control over build settings.
apply_standard_settings(${PLUGIN_NAME})

# Symbols are hidden by default to reduce the chance of accidental conflicts
# between plugins. This should not be removed; any symbols that should be
# exported should be explicitly exported with the FLUTTER_PLUGIN_EXPORT macro.
set_target_properties(${PLUGIN_NAME} PROPERTIES
  CXX_VISIBILITY_PRESET hidden)
target_compile_definitions(${PLUGIN_NAME} PRIVATE FLUTTER_PLUGIN_IMPL)

# Source include directories and library dependencies. Add any plugin-specific
# dependencies here.
target_include_directories(${PLUGIN_NAME} INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(${PLUGIN_NAME} PRIVATE flutter flutter_wrapper_plugin
  ${PLUGIN_SYSTEM_LIBRARIES})

# List of absolute paths to libraries that should be bundled with the plugin.
# By default empty: the package uses the system's official OpenVPN
# installation and ships no binary. An app may opt in to bundling the
# official OpenVPN runtime of its target architecture (cmake/
# openvpn_runtime.cmake, README "Bundled runtime (opt-in)"): set
# OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME to ON in its windows/CMakeLists.txt,
# before including flutter/generated_plugins.cmake, or in the environment.
if(NOT DEFINED OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME AND
   DEFINED ENV{OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME})
  set(OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME
    "$ENV{OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME}")
endif()
option(OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME
  "Bundle the official OpenVPN runtime (openvpn.exe and its DLLs)" OFF)
set(OPENVPN_FLUTTER_WINDOWS_RUNTIME_FILES "")
if(OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME)
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/openvpn_runtime.cmake")
  openvpn_flutter_windows_bundled_runtime(OPENVPN_FLUTTER_WINDOWS_RUNTIME_FILES)
  # The plugin then looks for openvpn.exe next to its own DLL.
  target_compile_definitions(${PLUGIN_NAME} PRIVATE
    OPENVPN_FLUTTER_WINDOWS_BUNDLED_RUNTIME=1)
endif()
set(openvpn_flutter_windows_bundled_libraries
  "${OPENVPN_FLUTTER_WINDOWS_RUNTIME_FILES}"
  PARENT_SCOPE
)

# === Tests ===
# These unit tests can be run from a terminal after building the example, or
# from Visual Studio after opening the generated solution file.

# Only enable test builds when building the example (which sets this variable)
# so that plugin clients aren't building the tests.
if (${include_${PROJECT_NAME}_tests})
set(TEST_RUNNER "${PROJECT_NAME}_test")
enable_testing()

# Add the Google Test dependency.
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/releases/download/v1.17.0/googletest-1.17.0.tar.gz
  URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
)
# Prevent overriding the parent project's compiler/linker settings
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
# Disable install commands for gtest so it doesn't end up in the bundle.
set(INSTALL_GTEST OFF CACHE BOOL "Disable installation of googletest" FORCE)
FetchContent_MakeAvailable(googletest)

# The plugin's C API is not very useful for unit testing, so build the sources
# directly into the test binary rather than using the DLL.
add_executable(${TEST_RUNNER}
  test/direct_launcher_test.cpp
  test/interactive_service_protocol_test.cpp
  test/fake_management_server.h
  test/interactive_service_test.cpp
  test/json_value.h
  test/launch_mode_test.cpp
  test/management_client_test.cpp
  test/management_protocol_test.cpp
  test/management_state_test.cpp
  test/openvpn_flutter_windows_plugin_test.cpp
  test/plugin_connect_test.cpp
  test/vpn_session_test.cpp
  ${PLUGIN_SOURCES}
)
apply_standard_settings(${TEST_RUNNER})
target_include_directories(${TEST_RUNNER} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
# The reference cases shared with the Dart tests (see CONTRACT.md).
target_compile_definitions(${TEST_RUNNER} PRIVATE
  CONTRACT_CASES_PATH="${CMAKE_CURRENT_SOURCE_DIR}/../test/fixtures/contract_cases.json")
if(OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME)
  target_compile_definitions(${TEST_RUNNER} PRIVATE
    OPENVPN_FLUTTER_WINDOWS_BUNDLED_RUNTIME=1)
endif()
target_link_libraries(${TEST_RUNNER} PRIVATE flutter_wrapper_plugin
  ${PLUGIN_SYSTEM_LIBRARIES})
target_link_libraries(${TEST_RUNNER} PRIVATE gtest_main gmock)
# flutter_wrapper_plugin has link dependencies on the Flutter DLL.
add_custom_command(TARGET ${TEST_RUNNER} POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
  "${FLUTTER_LIBRARY}" $<TARGET_FILE_DIR:${TEST_RUNNER}>
)

# Enable automatic test discovery.
include(GoogleTest)
gtest_discover_tests(${TEST_RUNNER})
endif()
