/// Windows implementation of `openvpn_flutter`.
///
/// Apps keep using `OpenVPN` from `openvpn_flutter`; this library only adds
/// the Windows-specific [OpenVpnFlutterWindows] API (settings and
/// diagnostics), on the package's own channel.
library;

export 'src/channel_names.dart';
export 'src/openvpn_flutter_windows.dart';
export 'src/windows_diagnostics.dart';
