import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:openvpn_flutter_windows/openvpn_flutter_windows.dart';
import 'package:openvpn_flutter_windows_example/main.dart';

void main() {
  testWidgets('shows the stage and the diagnostics', (tester) async {
    final messenger =
        TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
    const codec = StandardMethodCodec();
    messenger.setMockMethodCallHandler(
        const MethodChannel(OpenVpnFlutterWindowsChannels.vpnControl),
        (call) async => switch (call.method) {
              'initialize' || 'stage' => 'disconnected',
              _ => null,
            });
    messenger.setMockMessageHandler(OpenVpnFlutterWindowsChannels.vpnStage,
        (message) async {
      final call = codec.decodeMethodCall(message);
      if (call.method == 'listen') {
        await messenger.handlePlatformMessage(
            OpenVpnFlutterWindowsChannels.vpnStage,
            codec.encodeSuccessEnvelope('disconnected'),
            (_) {});
      }
      return codec.encodeSuccessEnvelope(null);
    });
    messenger.setMockMethodCallHandler(
        OpenVpnFlutterWindows.channel,
        (call) async =>
            {'openvpn_installed': false, 'service_installed': false});

    await tester.pumpWidget(const ExampleApp());
    await tester.pumpAndSettle();

    expect(find.text('disconnected'), findsOneWidget);
    expect(find.text('openvpn_installed'), findsOneWidget);
  });
}
