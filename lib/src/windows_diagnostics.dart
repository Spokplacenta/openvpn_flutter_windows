/// What the plugin finds on the machine, as reported by
/// `OpenVpnFlutterWindows.diagnostics()`.
///
/// Values the plugin cannot determine (yet) are `null`. Reading them changes
/// nothing on the machine. The README's "Diagnostics" section lists the key
/// of each field in [raw].
class WindowsDiagnostics {
  /// Creates diagnostics from known values; apps get them from
  /// `OpenVpnFlutterWindows.diagnostics()`, and tests may build their own.
  const WindowsDiagnostics({
    required this.openvpnInstalled,
    this.installDir,
    this.exePath,
    this.configDir,
    this.openvpnVersion,
    this.adminGroup,
    this.userAuthorized,
    required this.serviceInstalled,
    required this.serviceRunning,
    this.serviceState,
    this.serviceStartType,
    this.dcoAvailable,
    this.tapAvailable,
    this.activeDriver,
    this.bundledOpenvpnPath,
    this.bundledOpenvpnVersion,
    this.launchMode,
    this.raw = const <String, Object?>{},
  });

  /// Reads the map sent by the native side; unknown keys stay in [raw].
  factory WindowsDiagnostics.fromMap(Map<Object?, Object?> map) {
    String? string(String key) {
      final value = map[key];
      return value is String && value.isNotEmpty ? value : null;
    }

    bool? flag(String key) {
      final value = map[key];
      return value is bool ? value : null;
    }

    return WindowsDiagnostics(
      openvpnInstalled: flag('openvpn_installed') ?? false,
      installDir: string('install_dir'),
      exePath: string('exe_path'),
      configDir: string('config_dir'),
      openvpnVersion: string('openvpn_version'),
      adminGroup: string('ovpn_admin_group'),
      userAuthorized: flag('user_authorized'),
      serviceInstalled: flag('service_installed') ?? false,
      serviceRunning: flag('service_running') ?? false,
      serviceState: string('service_state'),
      serviceStartType: string('service_start_type'),
      dcoAvailable: flag('dco_available'),
      tapAvailable: flag('tap_available'),
      activeDriver: string('active_driver'),
      bundledOpenvpnPath: string('bundled_openvpn_path'),
      bundledOpenvpnVersion: string('bundled_openvpn_version'),
      launchMode: string('launch_mode'),
      raw: <String, Object?>{
        for (final entry in map.entries)
          if (entry.key is String) entry.key as String: entry.value,
      },
    );
  }

  /// Whether `HKLM\SOFTWARE\OpenVPN` exists (official installer, 64-bit
  /// registry view).
  final bool openvpnInstalled;

  /// Installation folder (default value of `HKLM\SOFTWARE\OpenVPN`).
  final String? installDir;

  /// `openvpn.exe` used by the Interactive Service (`exe_path`).
  final String? exePath;

  /// Global configuration folder accepted by the Interactive Service
  /// (`config_dir`).
  final String? configDir;

  /// Product version of [exePath], e.g. `2.7.8`. The plugin does not check
  /// it; only OpenVPN 2.7.x is targeted.
  final String? openvpnVersion;

  /// Group whose members may use any option and configuration location
  /// (`ovpn_admin_group`, by default "OpenVPN Administrators").
  final String? adminGroup;

  /// Whether the current user's token holds the built-in Administrators group
  /// or [adminGroup], which the Interactive Service accepts for any option.
  final bool? userAuthorized;

  /// Whether the `OpenVPNServiceInteractive` service exists.
  final bool serviceInstalled;

  /// Whether that service is running.
  final bool serviceRunning;

  /// Service state: `stopped`, `start_pending`, `running`, `stop_pending`…
  final String? serviceState;

  /// Service start type: `auto`, `manual`, `disabled`…
  final String? serviceStartType;

  /// Whether an ovpn-dco adapter is available. Not detected yet: always
  /// `null` in this version.
  final bool? dcoAvailable;

  /// Whether a TAP-Windows6 adapter is available. Not detected yet: always
  /// `null` in this version.
  final bool? tapAvailable;

  /// Driver of the current connection (`ovpn-dco` or `tap-windows6`). Not
  /// detected yet: always `null` in this version.
  final String? activeDriver;

  /// The `openvpn.exe` bundled with the app, next to its executable, when
  /// it was built with `OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME=ON` (README,
  /// "Bundled runtime (opt-in)"); `null` otherwise.
  final String? bundledOpenvpnPath;

  /// Product version of [bundledOpenvpnPath], e.g. `2.7.8`.
  final String? bundledOpenvpnVersion;

  /// Who would start `openvpn.exe` for a `connect` now: `service` (the
  /// Interactive Service, with the system's [exePath]) or `direct` (the app
  /// itself, with [bundledOpenvpnPath]: only with the bundled runtime,
  /// `allowDirectMode` and an elevated app).
  final String? launchMode;

  /// Every value sent by the native side.
  final Map<String, Object?> raw;

  @override
  String toString() => 'WindowsDiagnostics($raw)';
}
