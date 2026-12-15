#include "service_launcher.h"

#include <knownfolders.h>
#include <shlobj.h>

#include <cstdio>
#include <utility>
#include <vector>

#include "openvpn_installation.h"

namespace openvpn_flutter_windows {

namespace {

// How long Terminate waits for the killed process to be gone.
constexpr DWORD kTerminateWaitMs = 2000;

// "<system text> (<code>)", in English when the system has it.
std::string Win32ErrorText(DWORD code) {
  wchar_t* buffer = nullptr;
  DWORD size = 0;
  // English first; any language the system has otherwise.
  for (const DWORD language :
       {static_cast<DWORD>(MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US)),
        DWORD{0}}) {
    size = ::FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER |
                                FORMAT_MESSAGE_FROM_SYSTEM |
                                FORMAT_MESSAGE_IGNORE_INSERTS,
                            nullptr, code, language,
                            reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    if (size > 0) {
      break;
    }
  }
  std::wstring text;
  if (size > 0 && buffer != nullptr) {
    text.assign(buffer, size);
  }
  if (buffer != nullptr) {
    ::LocalFree(buffer);
  }
  while (!text.empty() && (text.back() == L'\n' || text.back() == L'\r' ||
                           text.back() == L' ')) {
    text.pop_back();
  }
  std::string result = Utf8FromWide(text);
  return (result.empty() ? std::string("Error") : result) + " (" +
         std::to_string(code) + ")";
}

// Whether |process| runs openvpn.exe (and not a process that reused the
// PID).
bool IsOpenvpnProcess(HANDLE process) {
  std::vector<wchar_t> path(32768);
  DWORD size = static_cast<DWORD>(path.size());
  if (!::QueryFullProcessImageNameW(process, 0, path.data(), &size)) {
    return false;
  }
  const std::wstring name =
      std::filesystem::path(std::wstring(path.data(), size))
          .filename()
          .wstring();
  return ::CompareStringOrdinal(name.c_str(), -1, L"openvpn.exe", -1, TRUE) ==
         CSTR_EQUAL;
}

}  // namespace

std::filesystem::path DefaultDataDirectory() {
  PWSTR local = nullptr;
  if (FAILED(::SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT,
                                    nullptr, &local))) {
    return {};
  }
  std::filesystem::path base(local);
  ::CoTaskMemFree(local);

  std::wstring module(MAX_PATH, L'\0');
  for (;;) {
    const DWORD length = ::GetModuleFileNameW(
        nullptr, module.data(), static_cast<DWORD>(module.size()));
    if (length == 0) {
      module.clear();
      break;
    }
    if (length < module.size()) {
      module.resize(length);
      break;
    }
    module.resize(module.size() * 2);
  }
  std::filesystem::path name = std::filesystem::path(module).stem();
  if (name.empty()) {
    name = L"flutter_app";
  }
  return base / name / L"openvpn_flutter";
}

std::wstring DefaultServicePipeName() {
  const std::u16string name = ServicePipeName();
  return std::wstring(name.begin(), name.end());
}

ServiceLauncher::ServiceLauncher(std::wstring pipe_name,
                                 bool check_installation, DWORD timeout_ms)
    : client_(std::move(pipe_name)),
      check_installation_(check_installation),
      timeout_ms_(timeout_ms) {}

ServiceLauncher::~ServiceLauncher() {
  Close();
  if (process_ != nullptr) {
    ::CloseHandle(process_);
  }
}

LaunchResult ServiceLauncher::Launch(const StartupData& data,
                                     ExitCallback on_exit) {
  LaunchResult result;
  if (check_installation_) {
    if (std::optional<ServiceError> missing = CheckInstalledService()) {
      result.error = std::move(missing);
      return result;
    }
  }
  const ServiceStartResult started = client_.Start(data, timeout_ms_);
  if (started.error || !started.pid) {
    result.error = started.error;
    return result;
  }
  result.pid = started.pid;

  // Opened now, while the PID surely is openvpn.exe's.
  process_ = ::OpenProcess(
      PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION,
      FALSE, *started.pid);
  if (process_ == nullptr) {
    open_error_ = "cannot open openvpn.exe (PID " +
                  std::to_string(*started.pid) +
                  "): " + Win32ErrorText(::GetLastError());
  } else if (!IsOpenvpnProcess(process_)) {
    ::CloseHandle(process_);
    process_ = nullptr;
    open_error_ = "PID " + std::to_string(*started.pid) +
                  " is not openvpn.exe";
  }

  watcher_ = std::thread([this, on_exit = std::move(on_exit)] {
    // The service writes again only when openvpn.exe fails.
    const std::optional<ServiceMessage> message = client_.WaitForMessage();
    if (message && on_exit) {
      if (message->code == kServiceErrorOpenvpnStartup) {
        on_exit(message->line2);
      } else {
        char code[16];
        std::snprintf(code, sizeof(code), "0x%08x",
                      static_cast<unsigned int>(message->code));
        on_exit(std::string(code) + ": " + message->line2);
      }
    }
  });
  return result;
}

std::optional<std::string> ServiceLauncher::Terminate() {
  if (process_ == nullptr) {
    return open_error_.empty() ? std::string("openvpn.exe was not started")
                               : open_error_;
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

void ServiceLauncher::Close() {
  client_.Cancel();
  if (watcher_.joinable()) {
    watcher_.join();
  }
}

}  // namespace openvpn_flutter_windows
