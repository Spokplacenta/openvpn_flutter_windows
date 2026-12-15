// Who starts openvpn.exe for a `connect`. Portable C++17.

#ifndef OPENVPN_FLUTTER_WINDOWS_LAUNCH_MODE_H_
#define OPENVPN_FLUTTER_WINDOWS_LAUNCH_MODE_H_

namespace openvpn_flutter_windows {

enum class LaunchMode {
  // The OpenVPN Interactive Service starts the system's openvpn.exe under
  // the user's account (service_launcher.h). Always, unless kDirect applies.
  kService,
  // The plugin starts the bundled openvpn.exe itself (direct_launcher.h).
  kDirect,
};

// kDirect only when all three hold: the app opted in with
// `configure(allowDirectMode: true)`, it was built with the bundled runtime
// and openvpn.exe is next to the plugin, and the app runs elevated (openvpn.exe
// needs administrator rights to configure the adapter, routes and DNS
// without the service). Otherwise kService, exactly as without the bundled
// runtime.
inline LaunchMode ChooseLaunchMode(bool allow_direct_mode,
                                   bool bundled_openvpn_found, bool elevated) {
  return allow_direct_mode && bundled_openvpn_found && elevated
             ? LaunchMode::kDirect
             : LaunchMode::kService;
}

inline const char* LaunchModeName(LaunchMode mode) {
  return mode == LaunchMode::kDirect ? "direct" : "service";
}

}  // namespace openvpn_flutter_windows

#endif  // OPENVPN_FLUTTER_WINDOWS_LAUNCH_MODE_H_
