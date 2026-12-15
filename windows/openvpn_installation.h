#ifndef FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_OPENVPN_INSTALLATION_H_
#define FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_OPENVPN_INSTALLATION_H_

#include <windows.h>

#include <optional>
#include <string>

namespace openvpn_flutter_windows {

// The official OpenVPN installation, as the Interactive Service sees it
// (openvpnserv common.c, GetOpenvpnSettings). Read-only: nothing is written.
struct OpenvpnInstallation {
  // HKLM\SOFTWARE\OpenVPN exists.
  bool installed = false;
  // Default value of the key.
  std::wstring install_dir;
  // `exe_path`, else <install_dir>\bin\openvpn.exe.
  std::wstring exe_path;
  // `config_dir`, else <install_dir>\config\, always with a trailing '\'.
  std::wstring config_dir;
  // `ovpn_admin_group`, else "OpenVPN Administrators".
  std::wstring admin_group;
  // Product version of exe_path ("2.7.5"), empty when unreadable.
  std::wstring version;
};

// State of the OpenVPNServiceInteractive service.
struct InteractiveServiceInfo {
  bool installed = false;
  // SERVICE_STOPPED, SERVICE_RUNNING… (0 when unknown).
  DWORD state = 0;
  // SERVICE_AUTO_START, SERVICE_DEMAND_START… (MAXDWORD when unknown).
  DWORD start_type = MAXDWORD;
};

OpenvpnInstallation DetectOpenvpnInstallation();

// Product version of an executable ("2.7.8"), empty when unreadable.
std::wstring FileProductVersion(const std::wstring& path);

InteractiveServiceInfo QueryInteractiveService();

// Whether the current process token holds the built-in Administrators group
// (even as a deny-only group, as with UAC) or |admin_group|: the Interactive
// Service then accepts any option and configuration location
// (openvpnserv validate.c, IsAuthorizedUser). nullopt when the token cannot
// be read. The service also checks direct group membership through
// NetLocalGroupGetMembers, which catches a membership added since logon;
// this check does not.
std::optional<bool> IsUserAuthorized(const std::wstring& admin_group);

// "stopped", "running"… for a SERVICE_* state.
std::string ServiceStateName(DWORD state);

// "auto", "manual", "disabled"… for a SERVICE_*_START value.
std::string ServiceStartTypeName(DWORD start_type);

std::string Utf8FromWide(const std::wstring& text);

}  // namespace openvpn_flutter_windows

#endif  // FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_OPENVPN_INSTALLATION_H_
