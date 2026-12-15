import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

import 'channel_names.dart';
import 'windows_diagnostics.dart';

/// Windows-only settings and diagnostics of the OpenVPN plugin.
///
/// Connecting, disconnecting and following the stages stay on `OpenVPN` from
/// `openvpn_flutter`.
abstract final class OpenVpnFlutterWindows {
  /// The package's own channel; exposed so tests can mock it.
  @visibleForTesting
  static const MethodChannel channel =
      MethodChannel(OpenVpnFlutterWindowsChannels.control);

  /// Sets the Windows-only options. Call it before `OpenVPN.initialize`.
  ///
  /// Only the given values change:
  /// * [dataDir]: folder for the plugin's files (the configuration and the
  ///   management password of the running connection, deleted when it
  ///   ends). Defaults to `%LOCALAPPDATA%\<name of the app's executable>\
  ///   openvpn_flutter`. Used by the next `connect`.
  /// * [preferDco]: try the ovpn-dco driver before TAP (default `true`).
  ///   Stored, not used yet: OpenVPN picks its driver as the configuration
  ///   says.
  /// * [allowDirectMode]: start `openvpn.exe` directly when the app already
  ///   runs elevated, without the Interactive Service (default `false`).
  ///   Stored, not used yet: the Interactive Service always starts it.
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
  /// its Interactive Service and the drivers.
  static Future<WindowsDiagnostics> diagnostics() async {
    final value = await channel.invokeMethod<Object?>('diagnostics');
    return WindowsDiagnostics.fromMap(
        value is Map ? value : const <Object?, Object?>{});
  }
}
