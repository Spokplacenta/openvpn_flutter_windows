import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:openvpn_flutter_windows/openvpn_flutter_windows.dart';

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  final calls = <MethodCall>[];
  Object? reply;

  setUp(() {
    calls.clear();
    reply = null;
    TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
        .setMockMethodCallHandler(OpenVpnFlutterWindows.channel, (call) async {
      calls.add(call);
      return reply;
    });
  });

  tearDown(() {
    TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
        .setMockMethodCallHandler(OpenVpnFlutterWindows.channel, null);
  });

  test('uses the package channel', () {
    expect(OpenVpnFlutterWindows.channel.name,
        OpenVpnFlutterWindowsChannels.control);
  });

  group('configure', () {
    test('sends only the given options', () async {
      await OpenVpnFlutterWindows.configure(dataDir: r'C:\Data');
      expect(calls.single.method, 'configure');
      expect(calls.single.arguments, {'data_dir': r'C:\Data'});
    });

    test('sends every option with its native key', () async {
      await OpenVpnFlutterWindows.configure(
          dataDir: r'C:\Data', preferDco: false, allowDirectMode: true);
      expect(calls.single.arguments, {
        'data_dir': r'C:\Data',
        'prefer_dco': false,
        'allow_direct_mode': true,
      });
    });

    test('passes native errors on', () async {
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
          .setMockMethodCallHandler(OpenVpnFlutterWindows.channel, (_) {
        throw PlatformException(code: 'invalid_argument');
      });
      expect(OpenVpnFlutterWindows.configure(preferDco: true),
          throwsA(isA<PlatformException>()));
    });
  });

  group('diagnostics', () {
    test('reads the native map', () async {
      reply = <String, Object?>{
        'openvpn_installed': true,
        'install_dir': r'C:\Program Files\OpenVPN\',
        'exe_path': r'C:\Program Files\OpenVPN\bin\openvpn.exe',
        'config_dir': r'C:\Program Files\OpenVPN\config\',
        'openvpn_version': '2.7.5',
        'ovpn_admin_group': 'OpenVPN Administrators',
        'user_authorized': false,
        'service_installed': true,
        'service_running': true,
        'service_state': 'running',
        'service_start_type': 'auto',
        'dco_available': null,
        'tap_available': null,
        'active_driver': null,
        'bundled_openvpn_path': null,
        'bundled_openvpn_version': null,
        'launch_mode': 'service',
        'future_key': 42,
      };

      final diagnostics = await OpenVpnFlutterWindows.diagnostics();

      expect(calls.single.method, 'diagnostics');
      expect(diagnostics.openvpnInstalled, isTrue);
      expect(diagnostics.installDir, r'C:\Program Files\OpenVPN\');
      expect(diagnostics.exePath, r'C:\Program Files\OpenVPN\bin\openvpn.exe');
      expect(diagnostics.configDir, r'C:\Program Files\OpenVPN\config\');
      expect(diagnostics.openvpnVersion, '2.7.5');
      expect(diagnostics.adminGroup, 'OpenVPN Administrators');
      expect(diagnostics.userAuthorized, isFalse);
      expect(diagnostics.serviceInstalled, isTrue);
      expect(diagnostics.serviceRunning, isTrue);
      expect(diagnostics.serviceState, 'running');
      expect(diagnostics.serviceStartType, 'auto');
      expect(diagnostics.dcoAvailable, isNull);
      expect(diagnostics.tapAvailable, isNull);
      expect(diagnostics.activeDriver, isNull);
      expect(diagnostics.bundledOpenvpnPath, isNull);
      expect(diagnostics.bundledOpenvpnVersion, isNull);
      expect(diagnostics.launchMode, 'service');
      expect(diagnostics.raw['future_key'], 42);
    });

    test('reads the bundled runtime', () async {
      reply = <String, Object?>{
        'openvpn_installed': true,
        'service_installed': true,
        'service_running': true,
        'bundled_openvpn_path': r'C:\Apps\Demo\openvpn.exe',
        'bundled_openvpn_version': '2.7.8',
        'launch_mode': 'direct',
      };

      final diagnostics = await OpenVpnFlutterWindows.diagnostics();

      expect(diagnostics.bundledOpenvpnPath, r'C:\Apps\Demo\openvpn.exe');
      expect(diagnostics.bundledOpenvpnVersion, '2.7.8');
      expect(diagnostics.launchMode, 'direct');
    });

    test('without OpenVPN', () async {
      reply = <String, Object?>{
        'openvpn_installed': false,
        'install_dir': null,
        'service_installed': false,
        'service_running': false,
      };

      final diagnostics = await OpenVpnFlutterWindows.diagnostics();

      expect(diagnostics.openvpnInstalled, isFalse);
      expect(diagnostics.installDir, isNull);
      expect(diagnostics.serviceInstalled, isFalse);
      expect(diagnostics.serviceRunning, isFalse);
    });

    test('tolerates a null or malformed answer', () async {
      reply = null;
      final empty = await OpenVpnFlutterWindows.diagnostics();
      expect(empty.openvpnInstalled, isFalse);
      expect(empty.raw, isEmpty);

      reply = <String, Object?>{'openvpn_installed': 'yes', 'exe_path': 3};
      final malformed = await OpenVpnFlutterWindows.diagnostics();
      expect(malformed.openvpnInstalled, isFalse);
      expect(malformed.exePath, isNull);
    });
  });
}
