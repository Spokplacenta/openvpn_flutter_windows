#include "openvpn_installation.h"

#include <cwchar>
#include <iterator>
#include <memory>
#include <type_traits>
#include <vector>

namespace openvpn_flutter_windows {

namespace {

constexpr wchar_t kRegistryKey[] = L"SOFTWARE\\OpenVPN";
constexpr wchar_t kServiceName[] = L"OpenVPNServiceInteractive";
constexpr wchar_t kDefaultAdminGroup[] = L"OpenVPN Administrators";

// Reads a REG_SZ value; |name| null reads the default value.
std::optional<std::wstring> ReadRegistryString(HKEY key, const wchar_t* name) {
  DWORD size = 0;
  if (::RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, nullptr,
                     &size) != ERROR_SUCCESS ||
      size == 0) {
    return std::nullopt;
  }
  std::wstring value(size / sizeof(wchar_t), L'\0');
  if (::RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, value.data(),
                     &size) != ERROR_SUCCESS) {
    return std::nullopt;
  }
  value.resize(::wcsnlen(value.c_str(), value.size()));
  return value;
}

std::wstring WithTrailingBackslash(std::wstring path) {
  if (!path.empty() && path.back() != L'\\') {
    path.push_back(L'\\');
  }
  return path;
}

struct ServiceHandleCloser {
  void operator()(SC_HANDLE handle) const { ::CloseServiceHandle(handle); }
};
using ServiceHandle =
    std::unique_ptr<std::remove_pointer_t<SC_HANDLE>, ServiceHandleCloser>;

}  // namespace

std::wstring FileProductVersion(const std::wstring& path) {
  DWORD handle = 0;
  const DWORD size = ::GetFileVersionInfoSizeW(path.c_str(), &handle);
  if (size == 0) {
    return L"";
  }
  std::vector<BYTE> data(size);
  if (!::GetFileVersionInfoW(path.c_str(), 0, size, data.data())) {
    return L"";
  }
  VS_FIXEDFILEINFO* info = nullptr;
  UINT info_size = 0;
  if (!::VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info),
                        &info_size) ||
      info == nullptr || info_size < sizeof(VS_FIXEDFILEINFO)) {
    return L"";
  }
  return std::to_wstring(HIWORD(info->dwProductVersionMS)) + L"." +
         std::to_wstring(LOWORD(info->dwProductVersionMS)) + L"." +
         std::to_wstring(HIWORD(info->dwProductVersionLS));
}

OpenvpnInstallation DetectOpenvpnInstallation() {
  OpenvpnInstallation result;
  HKEY key = nullptr;
  // The 64-bit view: the official installer is native (x64 or ARM64).
  if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, kRegistryKey, 0,
                      KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS) {
    return result;
  }
  result.installed = true;
  result.install_dir = ReadRegistryString(key, nullptr).value_or(L"");
  // Same defaults as the Interactive Service.
  result.exe_path = ReadRegistryString(key, L"exe_path")
                        .value_or(result.install_dir + L"\\bin\\openvpn.exe");
  result.config_dir = WithTrailingBackslash(
      ReadRegistryString(key, L"config_dir")
          .value_or(result.install_dir + L"\\config\\"));
  result.admin_group =
      ReadRegistryString(key, L"ovpn_admin_group").value_or(kDefaultAdminGroup);
  ::RegCloseKey(key);

  result.version = FileProductVersion(result.exe_path);
  return result;
}

InteractiveServiceInfo QueryInteractiveService() {
  InteractiveServiceInfo result;
  ServiceHandle manager(
      ::OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT));
  if (!manager) {
    return result;
  }
  ServiceHandle service(::OpenServiceW(manager.get(), kServiceName,
                                       SERVICE_QUERY_STATUS |
                                           SERVICE_QUERY_CONFIG));
  if (!service) {
    // ERROR_ACCESS_DENIED would mean it exists; the default service DACL
    // grants both rights to every interactive user, so treat it as absent.
    return result;
  }
  result.installed = true;

  SERVICE_STATUS_PROCESS status{};
  DWORD needed = 0;
  if (::QueryServiceStatusEx(service.get(), SC_STATUS_PROCESS_INFO,
                             reinterpret_cast<LPBYTE>(&status), sizeof(status),
                             &needed)) {
    result.state = status.dwCurrentState;
  }

  ::QueryServiceConfigW(service.get(), nullptr, 0, &needed);
  if (::GetLastError() == ERROR_INSUFFICIENT_BUFFER && needed > 0) {
    std::vector<BYTE> buffer(needed);
    auto* config = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buffer.data());
    if (::QueryServiceConfigW(service.get(), config, needed, &needed)) {
      result.start_type = config->dwStartType;
    }
  }
  return result;
}

std::optional<bool> IsUserAuthorized(const std::wstring& admin_group) {
  HANDLE token = nullptr;
  if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) {
    return std::nullopt;
  }
  DWORD size = 0;
  ::GetTokenInformation(token, TokenGroups, nullptr, 0, &size);
  std::vector<BYTE> buffer(size);
  const bool read =
      size > 0 && ::GetTokenInformation(token, TokenGroups, buffer.data(),
                                        size, &size);
  ::CloseHandle(token);
  if (!read) {
    return std::nullopt;
  }
  const auto* groups = reinterpret_cast<const TOKEN_GROUPS*>(buffer.data());

  BYTE admins_sid[SECURITY_MAX_SID_SIZE];
  DWORD admins_sid_size = sizeof(admins_sid);
  const bool has_admins_sid = ::CreateWellKnownSid(
      WinBuiltinAdministratorsSid, nullptr, admins_sid, &admins_sid_size);

  BYTE group_sid[SECURITY_MAX_SID_SIZE];
  DWORD group_sid_size = sizeof(group_sid);
  wchar_t domain[256];
  DWORD domain_size = static_cast<DWORD>(std::size(domain));
  SID_NAME_USE use;
  // Fails when the group does not exist, which is the default: the MSI does
  // not create it, OpenVPN GUI does on demand.
  const bool has_group_sid =
      !admin_group.empty() &&
      ::LookupAccountNameW(nullptr, admin_group.c_str(), group_sid,
                           &group_sid_size, domain, &domain_size, &use);

  for (DWORD i = 0; i < groups->GroupCount; ++i) {
    PSID sid = groups->Groups[i].Sid;
    if ((has_admins_sid && ::EqualSid(sid, admins_sid)) ||
        (has_group_sid && ::EqualSid(sid, group_sid))) {
      return true;
    }
  }
  return false;
}

std::string ServiceStateName(DWORD state) {
  switch (state) {
    case SERVICE_STOPPED:
      return "stopped";
    case SERVICE_START_PENDING:
      return "start_pending";
    case SERVICE_STOP_PENDING:
      return "stop_pending";
    case SERVICE_RUNNING:
      return "running";
    case SERVICE_CONTINUE_PENDING:
      return "continue_pending";
    case SERVICE_PAUSE_PENDING:
      return "pause_pending";
    case SERVICE_PAUSED:
      return "paused";
    default:
      return "unknown";
  }
}

std::string ServiceStartTypeName(DWORD start_type) {
  switch (start_type) {
    case SERVICE_BOOT_START:
      return "boot";
    case SERVICE_SYSTEM_START:
      return "system";
    case SERVICE_AUTO_START:
      return "auto";
    case SERVICE_DEMAND_START:
      return "manual";
    case SERVICE_DISABLED:
      return "disabled";
    default:
      return "unknown";
  }
}

std::string Utf8FromWide(const std::wstring& text) {
  if (text.empty()) {
    return std::string();
  }
  const int size =
      ::WideCharToMultiByte(CP_UTF8, 0, text.data(),
                            static_cast<int>(text.size()), nullptr, 0,
                            nullptr, nullptr);
  if (size <= 0) {
    return std::string();
  }
  std::string result(size, '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        result.data(), size, nullptr, nullptr);
  return result;
}

}  // namespace openvpn_flutter_windows
