import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

import 'channel_names.dart';
import 'windows_diagnostics.dart';

/// Windows-only settings and diagnostics of the OpenVPN plugin.
///
/// Connecting, disconnecting and following the stages stay on `OpenVPN` from
/// `openvpn_flutter`; this class is optional. Both methods use the package's
/// own channel, [OpenVpnFlutterWindowsChannels.control], and only work in a
/// Windows build.
abstract final class OpenVpnFlutterWindows {
  /// The package's own channel; exposed so tests can mock it.
  @visibleForTesting
  static const MethodChannel channel =
      MethodChannel(OpenVpnFlutterWindowsChannels.control);

  /// Sets the Windows-only options. Call it before `OpenVPN.initialize`.
  ///
  /// Only the given values change; the others keep their current value. An
  /// unknown option or a wrong type fails with a `PlatformException` whose
  /// code is `invalid_argument`.
  ///
  /// * [dataDir]: folder for the plugin's files (the configuration and the
  ///   management password of the running connection, deleted when it
  ///   ends). Defaults to `%LOCALAPPDATA%\<name of the app's executable>\
  ///   openvpn_flutter`. Used by the next `connect`.
  /// * [preferDco]: try the ovpn-dco driver before TAP (default `true`).
  ///   Stored, not used yet: OpenVPN picks its driver as the configuration
  ///   says.
  /// * [allowDirectMode]: start `openvpn.exe` directly, without the
  ///   Interactive Service (default `false`). Used only when the app was
  ///   built with the bundled runtime (`OPENVPN_FLUTTER_WINDOWS_BUNDLE_RUNTIME`)
  ///   **and** runs elevated (as administrator): without the service,
  ///   `openvpn.exe` sets up the adapter, routes and DNS itself, which needs
  ///   administrator rights. Otherwise the Interactive Service starts the
  ///   system's `openvpn.exe`, as without this option: the Interactive
  ///   Service never uses the bundled `openvpn.exe`, so an app that runs as
  ///   a standard user still needs the official installer, the service and
  ///   the "OpenVPN Administrators" group. The drivers always come from the
  ///   official OpenVPN installer. Used by the next `connect`; see
  ///   [WindowsDiagnostics.launchMode].
  static Future<void> configure({
    String? dataDir,
    bool? preferDco,
    bool? allowDirectMode,
  }) {
    return channel.invokeMethod<void>('configure', <String, Object>{
      if (dataDir != null) 'data_dir': dataDir,
      if (preferDco != null) 'prefer_dco': preferDco,
      if (allowDirectMode != null) 'allow_direct_mode': allowDirectMode,
    });
  }

  /// Reports what the plugin finds on this machine: the installed OpenVPN,
  /// its Interactive Service, whether the current user may use it, the
  /// bundled runtime and the launch mode. It only reads (registry, file
  /// versions, service manager, the user's token) and changes nothing.
  static Future<WindowsDiagnostics> diagnostics() async {
    final value = await channel.invokeMethod<Object?>('diagnostics');
    return WindowsDiagnostics.fromMap(
        value is Map ? value : const <Object?, Object?>{});
  }
}
