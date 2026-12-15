# Builds and tests the portable part of the plugin (no Windows header) with
# any C++17 compiler, outside Flutter. Used by the cpp-portable CI job:
#
#   cmake -S windows/test/portable -B build/portable -G Ninja
#   cmake --build build/portable
#   ctest --test-dir build/portable --output-on-failure
cmake_minimum_required(VERSION 3.16)
project(openvpn_flutter_windows_portable LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(PLUGIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(PACKAGE_DIR "${PLUGIN_DIR}/..")

# Same GoogleTest archive and hash as windows/CMakeLists.txt.
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/releases/download/v1.17.0/googletest-1.17.0.tar.gz
  URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_executable(portable_tests
  "${PLUGIN_DIR}/interactive_service_protocol.cpp"
  "${PLUGIN_DIR}/interactive_service_protocol.h"
  "${PLUGIN_DIR}/launch_mode.h"
  "${PLUGIN_DIR}/management_client.cpp"
  "${PLUGIN_DIR}/management_client.h"
  "${PLUGIN_DIR}/management_password_file.cpp"
  "${PLUGIN_DIR}/management_password_file.h"
  "${PLUGIN_DIR}/management_protocol.cpp"
  "${PLUGIN_DIR}/management_protocol.h"
  "${PLUGIN_DIR}/management_state.cpp"
  "${PLUGIN_DIR}/management_state.h"
  "${PLUGIN_DIR}/private_files.cpp"
  "${PLUGIN_DIR}/private_files.h"
  "${PLUGIN_DIR}/tcp_socket.cpp"
  "${PLUGIN_DIR}/tcp_socket.h"
  "${PLUGIN_DIR}/vpn_session.cpp"
  "${PLUGIN_DIR}/vpn_session.h"
  "${PLUGIN_DIR}/test/fake_management_server.h"
  "${PLUGIN_DIR}/test/interactive_service_protocol_test.cpp"
  "${PLUGIN_DIR}/test/json_value.h"
  "${PLUGIN_DIR}/test/launch_mode_test.cpp"
  "${PLUGIN_DIR}/test/management_client_test.cpp"
  "${PLUGIN_DIR}/test/management_protocol_test.cpp"
  "${PLUGIN_DIR}/test/management_state_test.cpp"
  "${PLUGIN_DIR}/test/vpn_session_test.cpp"
)
target_include_directories(portable_tests PRIVATE "${PLUGIN_DIR}"
  "${PLUGIN_DIR}/test")
target_compile_definitions(portable_tests PRIVATE
  CONTRACT_CASES_PATH="${PACKAGE_DIR}/test/fixtures/contract_cases.json")
target_compile_options(portable_tests PRIVATE
  -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror)
find_package(Threads REQUIRED)
target_link_libraries(portable_tests PRIVATE gtest_main Threads::Threads)

enable_testing()
include(GoogleTest)
gtest_discover_tests(portable_tests)
