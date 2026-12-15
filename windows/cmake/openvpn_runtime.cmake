# Opt-in bundled runtime: OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME=ON makes the
# build bundle the official OpenVPN runtime (openvpn.exe and the DLLs it
# loads) of the target architecture only, next to the app's executable. Off
# by default: the package then ships no binary and uses the system's OpenVPN.
#
# Everything happens when CMake configures the app, never when the app runs:
#   1. the official MSI of OpenVPN ${OPENVPN_FLUTTER_WINDOWS_RUNTIME_VERSION}
#      is downloaded from swupdate.openvpn.org and checked against the
#      SHA-256 pinned below (or taken from OPENVPN_FLUTTER_WINDOWS_RUNTIME_MSI,
#      same check);
#   2. it is unpacked by an administrative install (`msiexec /a`), which
#      installs nothing on the build machine;
#   3. the files (and the MSI) must carry a valid Authenticode signature by
#      "OpenVPN Inc.", the PE machine of the target and openvpn.exe's version.
# OPENVPN_FLUTTER_WINDOWS_RUNTIME_DIR replaces steps 1 and 2 with a folder
# that already holds the files (offline builds); step 3 still applies.
#
# Each setting is a CMake variable the app sets in its windows/CMakeLists.txt
# before `include(flutter/generated_plugins.cmake)`, or an environment
# variable of the same name.
#
# The bundled openvpn.exe does not replace the OpenVPN installation: the
# Interactive Service and the drivers (ovpn-dco, TAP) come from the official
# installer. See README.md, "Bundled runtime (opt-in)".

set(OPENVPN_FLUTTER_WINDOWS_RUNTIME_VERSION "2.7.8")
set(_ofw_runtime_release "I002")
set(_ofw_runtime_url_base "https://swupdate.openvpn.org/community/releases")
# SHA-256 of OpenVPN-2.7.8-I002-<amd64|arm64>.msi, as published on
# 2026-10-22, the same pins as tool/Install-OpenVpn.ps1 (the .asc files
# verify with OpenVPN's release key F554A3687412CFFEBDEFE0A312F5F7B42F2B01E7,
# signing subkey 33DA8C9EAE0EAE8C73172C10822F6DF096D04874).
set(_ofw_runtime_sha256_x64
  "33104dd02c48cba172612882b1af6276422b1b4340d4c9c84dd2afb4b356fe9f")
set(_ofw_runtime_sha256_arm64
  "abbbc6337d5770639154c9baa8673640a005a0ec829856c2565fd5d84481f12f")

set(_ofw_runtime_script "${CMAKE_CURRENT_LIST_DIR}/openvpn_runtime.ps1")

# A setting from a CMake variable, else from the environment.
function(_ofw_runtime_setting name out_var)
  if(DEFINED ${name})
    set(${out_var} "${${name}}" PARENT_SCOPE)
  elseif(DEFINED ENV{${name}})
    set(${out_var} "$ENV{${name}}" PARENT_SCOPE)
  else()
    set(${out_var} "" PARENT_SCOPE)
  endif()
endfunction()

# x64 or arm64: the architecture Flutter builds for.
function(_ofw_runtime_arch out_var)
  if(FLUTTER_TARGET_PLATFORM STREQUAL "windows-arm64")
    set(arch "arm64")
  elseif(FLUTTER_TARGET_PLATFORM STREQUAL "windows-x64")
    set(arch "x64")
  elseif(CMAKE_GENERATOR_PLATFORM MATCHES "^[Aa][Rr][Mm]64$")
    set(arch "arm64")
  elseif(CMAKE_GENERATOR_PLATFORM MATCHES "^[Xx]64$")
    set(arch "x64")
  else()
    message(FATAL_ERROR "openvpn_flutter_windows: cannot tell the target "
      "architecture (FLUTTER_TARGET_PLATFORM='${FLUTTER_TARGET_PLATFORM}', "
      "CMAKE_GENERATOR_PLATFORM='${CMAKE_GENERATOR_PLATFORM}'); the bundled "
      "runtime exists for x64 and arm64 only.")
  endif()
  set(${out_var} "${arch}" PARENT_SCOPE)
endfunction()

# Windows PowerShell 5.1, always present. PSModulePath is cleared because a
# build started from PowerShell 7 passes it its own module folders, whose
# Microsoft.PowerShell.Security (Get-AuthenticodeSignature) 5.1 cannot load.
function(_ofw_runtime_powershell)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env --unset=PSModulePath
      powershell.exe -NoLogo -NoProfile -NonInteractive
      -ExecutionPolicy Bypass -File "${_ofw_runtime_script}" ${ARGN}
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output)
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "openvpn_flutter_windows: ${output}")
  endif()
  message(STATUS "openvpn_flutter_windows: ${output}")
endfunction()

# Sets |out_var| to the files to bundle, after the checks above.
function(openvpn_flutter_windows_bundled_runtime out_var)
  if(NOT CMAKE_HOST_WIN32)
    message(FATAL_ERROR "openvpn_flutter_windows: the bundled runtime is "
      "built on Windows only.")
  endif()
  _ofw_runtime_arch(arch)
  if(arch STREQUAL "arm64")
    set(msi_arch "arm64")
  else()
    set(msi_arch "amd64")
  endif()
  set(expected_sha256 "${_ofw_runtime_sha256_${arch}}")
  set(version "${OPENVPN_FLUTTER_WINDOWS_RUNTIME_VERSION}")
  set(msi_name "OpenVPN-${version}-${_ofw_runtime_release}-${msi_arch}.msi")
  set(work_dir "${CMAKE_CURRENT_BINARY_DIR}/openvpn_runtime")
  file(MAKE_DIRECTORY "${work_dir}")

  _ofw_runtime_setting(OPENVPN_FLUTTER_WINDOWS_RUNTIME_DIR runtime_dir)
  _ofw_runtime_setting(OPENVPN_FLUTTER_WINDOWS_RUNTIME_MSI msi)
  set(verify_msi "")

  if(NOT runtime_dir STREQUAL "")
    file(TO_CMAKE_PATH "${runtime_dir}" bin_dir)
    get_filename_component(bin_dir "${bin_dir}" ABSOLUTE)
    message(STATUS "openvpn_flutter_windows: bundled runtime from ${bin_dir}")
    set(license "")
    foreach(candidate "${bin_dir}/openvpn-license.txt"
        "${bin_dir}/license.txt" "${bin_dir}/../license.txt")
      if(license STREQUAL "" AND EXISTS "${candidate}")
        get_filename_component(license "${candidate}" ABSOLUTE)
      endif()
    endforeach()
  else()
    if(msi STREQUAL "")
      set(msi "${work_dir}/${msi_name}")
      set(url "${_ofw_runtime_url_base}/${msi_name}")
      set(have_msi FALSE)
      if(EXISTS "${msi}")
        file(SHA256 "${msi}" actual)
        if(actual STREQUAL expected_sha256)
          set(have_msi TRUE)
        endif()
      endif()
      if(NOT have_msi)
        message(STATUS "openvpn_flutter_windows: downloading ${url}")
        file(DOWNLOAD "${url}" "${msi}.part"
          EXPECTED_HASH SHA256=${expected_sha256}
          TLS_VERIFY ON
          STATUS status)
        list(GET status 0 code)
        if(NOT code EQUAL 0)
          file(REMOVE "${msi}.part")
          list(GET status 1 reason)
          message(FATAL_ERROR "openvpn_flutter_windows: cannot download "
            "${url}: ${reason}")
        endif()
        file(RENAME "${msi}.part" "${msi}")
      endif()
    else()
      file(TO_CMAKE_PATH "${msi}" msi)
      get_filename_component(msi "${msi}" ABSOLUTE)
    endif()
    file(SHA256 "${msi}" actual)
    if(NOT actual STREQUAL expected_sha256)
      message(FATAL_ERROR "openvpn_flutter_windows: ${msi} has SHA-256 "
        "${actual}, expected ${expected_sha256} (${msi_name})")
    endif()
    set(verify_msi "${msi}")

    set(extract_dir "${work_dir}/${version}-${_ofw_runtime_release}-${arch}")
    set(stamp "${extract_dir}.sha256")
    set(stamped "")
    if(EXISTS "${stamp}")
      file(READ "${stamp}" stamped)
    endif()
    if(NOT stamped STREQUAL expected_sha256 OR NOT EXISTS "${extract_dir}")
      file(REMOVE_RECURSE "${extract_dir}")
      file(REMOVE "${stamp}")
      file(TO_NATIVE_PATH "${msi}" native_msi)
      file(TO_NATIVE_PATH "${extract_dir}" native_extract_dir)
      _ofw_runtime_powershell(-Extract -Msi "${native_msi}"
        -Destination "${native_extract_dir}")
      file(WRITE "${stamp}" "${expected_sha256}")
    endif()
    file(GLOB_RECURSE found LIST_DIRECTORIES false
      "${extract_dir}/openvpn.exe")
    list(FILTER found INCLUDE REGEX "/bin/openvpn\\.exe$")
    list(LENGTH found count)
    if(NOT count EQUAL 1)
      message(FATAL_ERROR "openvpn_flutter_windows: expected one "
        "bin/openvpn.exe in ${extract_dir}, found ${count}")
    endif()
    get_filename_component(bin_dir "${found}" DIRECTORY)
    # OpenVPN's license.txt: GPL-2.0, and the bundled components' licenses.
    file(GLOB_RECURSE license LIST_DIRECTORIES false
      "${extract_dir}/license.txt")
    list(LENGTH license count)
    if(count GREATER 1)
      list(GET license 0 license)
    endif()
  endif()

  # openvpn.exe's own imports, besides Windows and the Visual C++ runtime
  # (vcruntime140.dll, which the app already needs and is not replaced).
  set(files
    "${bin_dir}/openvpn.exe"
    "${bin_dir}/libcrypto-3-${arch}.dll"
    "${bin_dir}/libssl-3-${arch}.dll"
    "${bin_dir}/libpkcs11-helper-1.dll")
  foreach(file IN LISTS files)
    if(NOT EXISTS "${file}")
      message(FATAL_ERROR "openvpn_flutter_windows: ${file} is missing")
    endif()
  endforeach()

  set(native_files "")
  foreach(file IN LISTS files)
    file(TO_NATIVE_PATH "${file}" native)
    list(APPEND native_files "${native}")
  endforeach()
  string(REPLACE ";" "|" joined "${native_files}")
  set(verify_args -Verify -Arch ${arch} -Version ${version} -Files "${joined}")
  if(NOT verify_msi STREQUAL "")
    file(TO_NATIVE_PATH "${verify_msi}" native_msi)
    list(APPEND verify_args -Msi "${native_msi}")
  endif()
  _ofw_runtime_powershell(${verify_args})

  # The license goes with the binaries, renamed so that it cannot be taken
  # for the app's own.
  if(NOT license STREQUAL "" AND EXISTS "${license}")
    configure_file("${license}" "${work_dir}/openvpn-license.txt" COPYONLY)
    list(APPEND files "${work_dir}/openvpn-license.txt")
  else()
    message(WARNING "openvpn_flutter_windows: no OpenVPN license.txt found "
      "next to ${bin_dir}: ship OpenVPN's license with the app yourself.")
  endif()

  set(${out_var} "${files}" PARENT_SCOPE)
endfunction()
