# Runs only the bundled runtime's CMake part (../../cmake/openvpn_runtime.cmake)
# outside Flutter, so that CI can try its inputs and refusals quickly:
#
#   cmake -S windows/test/bundled_runtime -B <dir>
#     -DFLUTTER_TARGET_PLATFORM=windows-<x64|arm64>
#     [-DOPENVPN_FLUTTER_WINDOWS_RUNTIME_MSI=<msi> |
#      -DOPENVPN_FLUTTER_WINDOWS_RUNTIME_DIR=<folder>]
#
# Configuring succeeds only when the files pass every check; it prints them.
cmake_minimum_required(VERSION 3.14)
project(openvpn_flutter_windows_bundled_runtime_check NONE)

include("${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/openvpn_runtime.cmake")
openvpn_flutter_windows_bundled_runtime(files)
foreach(file IN LISTS files)
  message(STATUS "bundled: ${file}")
endforeach()
