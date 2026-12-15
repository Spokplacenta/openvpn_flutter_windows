// Direct mode (launch_mode.h): the plugin starts the openvpn.exe of the
// opt-in bundled runtime itself, without the Interactive Service. Only for an
// app that runs elevated and called `configure(allowDirectMode: true)`:
// without the service, openvpn.exe configures the adapter, the routes and
// DNS itself, which needs administrator rights. The drivers (ovpn-dco, TAP)
// still come from the official OpenVPN installer.

#ifndef FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_DIRECT_LAUNCHER_H_
#define FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_DIRECT_LAUNCHER_H_

#include <windows.h>

#include <filesystem>
#include <optional>
#include <string>
#include <thread>

#include "vpn_session.h"

namespace openvpn_flutter_windows {

// |dir|\openvpn.exe when that file exists, else empty.
std::filesystem::path OpenvpnNextTo(const std::filesystem::path& dir);

// The bundled openvpn.exe, next to the plugin's DLL: empty when the app was
// built without OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME, or when the file is
// missing.
std::filesystem::path BundledOpenvpnPath();

// Whether the process runs with an elevated (full administrator) token.
bool IsProcessElevated();

class DirectLauncher : public OpenvpnLauncher {
 public:
  explicit DirectLauncher(std::filesystem::path openvpn_exe);
  // Closing the job object stops openvpn.exe if it still runs.
  ~DirectLauncher() override;

  // CreateProcess of openvpn_exe with the same options the service would
  // get, in a job object that stops it when the app goes away. |on_exit|
  // gets the service's text, `OpenVPN exited with error: exit code = N`,
  // when openvpn.exe exits with a non-zero code.
  LaunchResult Launch(const StartupData& data, ExitCallback on_exit) override;

  // TerminateProcess: the plugin created the process, so it may.
  std::optional<std::string> Terminate() override;

  void Close() override;

  const char* exit_reporter() const override { return "openvpn.exe"; }

 private:
  const std::filesystem::path openvpn_exe_;
  HANDLE process_ = nullptr;
  HANDLE job_ = nullptr;
  // Set by Close to stop watcher_.
  HANDLE cancel_ = nullptr;
  std::thread watcher_;
};

}  // namespace openvpn_flutter_windows

#endif  // FLUTTER_PLUGIN_OPENVPN_FLUTTER_WINDOWS_DIRECT_LAUNCHER_H_
