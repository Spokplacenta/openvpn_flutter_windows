/// Channel names shared with the native plugin.
///
/// The first three are the `openvpn_flutter` 2.x contract and must match the
/// names used by its Dart side; [control] belongs to this package.
abstract final class OpenVpnFlutterWindowsChannels {
  /// `MethodChannel` of `openvpn_flutter` (initialize, connect, stage…).
  static const String vpnControl = 'id.laskarmedia.openvpn_flutter/vpncontrol';

  /// `EventChannel` of `openvpn_flutter` carrying the raw stage strings.
  static const String vpnStage = 'id.laskarmedia.openvpn_flutter/vpnstage';

  /// `EventChannel` of `openvpn_flutter` carrying the log maps.
  static const String vpnLog = 'id.laskarmedia.openvpn_flutter/vpnlog';

  /// `MethodChannel` of this package (configure, diagnostics).
  static const String control =
      'id.spokplacenta.openvpn_flutter_windows/control';
}
