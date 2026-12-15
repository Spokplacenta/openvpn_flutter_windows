// The Windows side of VpnSession: openvpn.exe started by the OpenVPN 2.7
// Interactive Service (interactive_service.h), killed as a last resort, and
// the default data folder.

#ifndef FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_SERVICE_LAUNCHER_H_
#define FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_SERVICE_LAUNCHER_H_

#include <windows.h>

#include <filesystem>
#include <optional>
#include <string>
#include <thread>

#include "interactive_service.h"
#include "vpn_session.h"

namespace openvpn_flutter_windows {

// `%LOCALAPPDATA%\<name of the app's executable>\openvpn_flutter`, the data
// folder when the app does not set one with `configure(dataDir:)`. Empty
// when %LOCALAPPDATA% cannot be found.
std::filesystem::path DefaultDataDirectory();

// "<system text> (<code>)", in English when the system has it.
std::string Win32ErrorText(DWORD code);

// The pipe of the default Interactive Service instance.
std::wstring DefaultServicePipeName();

class ServiceLauncher : public OpenvpnLauncher {
 public:
  // |pipe_name|: the service's pipe; tests use a fake one, without
  // |check_installation| (the registry and service checks).
  explicit ServiceLauncher(std::wstring pipe_name = DefaultServicePipeName(),
                           bool check_installation = true,
                           DWORD timeout_ms = 10000);
  ~ServiceLauncher() override;

  // Checks the installation, asks the service to start openvpn.exe, opens
  // the process to be able to kill it later, and watches the pipe for the
  // service's exit message.
  LaunchResult Launch(const StartupData& data, ExitCallback on_exit) override;

  // TerminateProcess. The service starts openvpn.exe under the user's
  // account, but the process's own security decides whether the user may
  // kill it: when it may not, this returns why.
  std::optional<std::string> Terminate() override;

  void Close() override;

 private:
  InteractiveServiceClient client_;
  const bool check_installation_;
  const DWORD timeout_ms_;
  HANDLE process_ = nullptr;
  // Why process_ could not be opened.
  std::string open_error_;
  std::thread watcher_;
};

}  // namespace openvpn_flutter_windows

#endif  // FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_SERVICE_LAUNCHER_H_
