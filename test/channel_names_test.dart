import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:openvpn_flutter_windows/openvpn_flutter_windows.dart';

void main() {
  group('channel names', () {
    test('match the openvpn_flutter 2.x contract', () {
      expect(OpenVpnFlutterWindowsChannels.vpnControl,
          'id.laskarmedia.openvpn_flutter/vpncontrol');
      expect(OpenVpnFlutterWindowsChannels.vpnStage,
          'id.laskarmedia.openvpn_flutter/vpnstage');
      expect(OpenVpnFlutterWindowsChannels.vpnLog,
          'id.laskarmedia.openvpn_flutter/vpnlog');
    });

    test('package channel', () {
      expect(OpenVpnFlutterWindowsChannels.control,
          'id.spokplacenta.openvpn_flutter_windows/control');
    });

    test('match the native plugin constants', () {
      final header =
          File('windows/openvpn_flutter_windows_plugin.h').readAsStringSync();
      String native(String constant) {
        final match =
            RegExp('$constant\\[\\]\\s*=\\s*"([^"]+)"').firstMatch(header);
        expect(match, isNotNull, reason: '$constant not found');
        return match!.group(1)!;
      }

      expect(native('kVpnControlChannel'),
          OpenVpnFlutterWindowsChannels.vpnControl);
      expect(
          native('kVpnStageChannel'), OpenVpnFlutterWindowsChannels.vpnStage);
      expect(native('kVpnLogChannel'), OpenVpnFlutterWindowsChannels.vpnLog);
      expect(native('kControlChannel'), OpenVpnFlutterWindowsChannels.control);
    });
  });
}
