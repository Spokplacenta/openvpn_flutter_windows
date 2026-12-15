#include "direct_launcher.h"

#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "openvpn_installation.h"
#include "service_launcher.h"

namespace openvpn_flutter_windows {

namespace {

// How long Terminate waits for the killed process to be gone.
constexpr DWORD kTerminateWaitMs = 2000;

// Any address inside the plugin's module.
const char kModuleAnchor = 0;

std::wstring WideFromUtf8(const std::string& text) {
  const std::optional<std::u16string> wide = Utf16FromUtf8(text);
  return wide ? std::wstring(wide->begin(), wide->end()) : std::wstring();
}

}  // namespace

std::filesystem::path OpenvpnNextTo(const std::filesystem::path& dir) {
  const std::filesystem::path exe = dir / L"openvpn.exe";
  std::error_code error;
  return std::filesystem::is_regular_file(exe, error) ? exe
                                                      : std::filesystem::path();
}

std::filesystem::path BundledOpenvpnPath() {
#if defined(OPENVPN_FLUTTER_WINDOWS_BUNDLED_RUNTIME)
  HMODULE module = nullptr;
  if (!::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&kModuleAnchor),
                            &module)) {
    return {};
  }
  std::wstring path(MAX_PATH, L'\0');
  for (;;) {
    const DWORD length = ::GetModuleFileNameW(
        module, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0) {
      return {};
    }
    if (length < path.size()) {
      path.resize(length);
      break;
    }
    path.resize(path.size() * 2);
  }
  return OpenvpnNextTo(std::filesystem::path(path).parent_path());
#else
  (void)kModuleAnchor;
  return {};
#endif
}

bool IsProcessElevated() {
  HANDLE token = nullptr;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) {
    return false;
  }
  TOKEN_ELEVATION elevation = {};
  DWORD size = 0;
  const bool ok = ::GetTokenInformation(token, TokenElevation, &elevation,
                                        sizeof(elevation), &size) != FALSE;
  ::CloseHandle(token);
  return ok && elevation.TokenIsElevated != 0;
}

DirectLauncher::DirectLauncher(std::filesystem::path openvpn_exe)
    : openvpn_exe_(std::move(openvpn_exe)) {}

DirectLauncher::~DirectLauncher() {
  Close();
  if (process_ != nullptr) {
    ::CloseHandle(process_);
  }
  if (job_ != nullptr) {
    ::CloseHandle(job_);
  }
  if (cancel_ != nullptr) {
    ::CloseHandle(cancel_);
  }
}

LaunchResult DirectLauncher::Launch(const StartupData& data,
                                    ExitCallback on_exit) {
  LaunchResult result;
  const std::wstring exe = openvpn_exe_.wstring();
  const std::wstring options = WideFromUtf8(data.options);
  const std::wstring working_dir = WideFromUtf8(data.working_dir);
  if (options.empty() || working_dir.empty()) {
    result.error = ServiceError{kErrorStartFailed,
                                "Invalid options or working folder"};
    return result;
  }
  std::wstring command_line = L"\"" + exe + L"\" " + options;
  std::vector<wchar_t> buffer(command_line.begin(), command_line.end());
  buffer.push_back(L'\0');

  // Created suspended, so that it is in the job before it runs.
  STARTUPINFOW startup = {};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION info = {};
  if (!::CreateProcessW(exe.c_str(), buffer.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr,
                        working_dir.c_str(), &startup, &info)) {
    result.error = ServiceError{
        kErrorStartFailed, "Cannot start " + Utf8FromWide(exe) + ": " +
                               Win32ErrorText(::GetLastError())};
    return result;
  }
  // The job stops openvpn.exe when the app exits, even when it crashes. If
  // the app's own job refuses it, openvpn.exe runs without one.
  job_ = ::CreateJobObjectW(nullptr, nullptr);
  if (job_ != nullptr) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!::SetInformationJobObject(job_, JobObjectExtendedLimitInformation,
                                   &limits, sizeof(limits)) ||
        !::AssignProcessToJobObject(job_, info.hProcess)) {
      ::CloseHandle(job_);
      job_ = nullptr;
    }
  }
  ::ResumeThread(info.hThread);
  ::CloseHandle(info.hThread);
  process_ = info.hProcess;
  result.pid = info.dwProcessId;

  cancel_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  watcher_ = std::thread([this, on_exit = std::move(on_exit)] {
    HANDLE handles[] = {process_, cancel_};
    const DWORD count = cancel_ != nullptr ? 2 : 1;
    if (::WaitForMultipleObjects(count, handles, FALSE, INFINITE) !=
        WAIT_OBJECT_0) {
      return;
    }
    DWORD code = 0;
    // Same text as the Interactive Service's exit message.
    if (::GetExitCodeProcess(process_, &code) && code != 0 && on_exit) {
      on_exit("OpenVPN exited with error: exit code = " +
              std::to_string(code));
    }
  });
  return result;
}

std::optional<std::string> DirectLauncher::Terminate() {
  if (process_ == nullptr) {
    return std::string("openvpn.exe was not started");
  }
  if (::WaitForSingleObject(process_, 0) == WAIT_OBJECT_0) {
    return std::nullopt;
  }
  if (!::TerminateProcess(process_, 1)) {
    const DWORD error = ::GetLastError();
    if (::WaitForSingleObject(process_, 0) == WAIT_OBJECT_0) {
      return std::nullopt;
    }
    return "TerminateProcess failed: " + Win32ErrorText(error);
  }
  ::WaitForSingleObject(process_, kTerminateWaitMs);
  return std::nullopt;
}

void DirectLauncher::Close() {
  if (cancel_ != nullptr) {
    ::SetEvent(cancel_);
  }
  if (watcher_.joinable()) {
    watcher_.join();
  }
}

}  // namespace openvpn_flutter_windows
