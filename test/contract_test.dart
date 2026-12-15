// Runs the reference cases of test/fixtures/contract_cases.json through the
// real openvpn_flutter code: what the Windows plugin sends must be understood
// by VPNStage.fromRaw, VpnStatus.fromNative and VpnLog.fromMap. The C++ tests
// under windows/test read the same file. See CONTRACT.md.
import 'dart:convert';
import 'dart:io';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:openvpn_flutter/openvpn_flutter.dart';

final Map<String, Object?> cases =
    jsonDecode(File('test/fixtures/contract_cases.json').readAsStringSync())
        as Map<String, Object?>;

List<Map<String, Object?>> section(String name) =>
    (cases[name] as List<Object?>).cast<Map<String, Object?>>();

/// Sends [value] through the codec of the platform channels, as the plugin's
/// answers and events are.
Object? overChannel(Object? value) {
  const codec = StandardMethodCodec();
  return codec.decodeEnvelope(codec.encodeSuccessEnvelope(value));
}

String stageGroup(VPNStage stage) {
  if (stage.isConnected) return 'connected';
  if (stage.isConnecting) return 'connecting';
  if (stage.isDisconnected) return 'disconnected';
  return 'none';
}

/// The version of openvpn_flutter this test runs against, from pub's
/// package configuration.
String resolvedUpstreamVersion() {
  final config =
      jsonDecode(File('.dart_tool/package_config.json').readAsStringSync())
          as Map<String, Object?>;
  final package = (config['packages'] as List<Object?>)
      .cast<Map<String, Object?>>()
      .firstWhere((package) => package['name'] == 'openvpn_flutter');
  final rootUri = package['rootUri'] as String;
  final root = Uri.parse(rootUri.endsWith('/') ? rootUri : '$rootUri/');
  final pubspec = File.fromUri(
          Uri.directory('${Directory.current.path}/.dart_tool/')
              .resolveUri(root)
              .resolve('pubspec.yaml'))
      .readAsStringSync();
  return RegExp(r'^version:\s*(\S+)', multiLine: true)
      .firstMatch(pubspec)!
      .group(1)!;
}

List<int> versionNumbers(String version) =>
    version.split(RegExp(r'[-+]')).first.split('.').map(int.parse).toList();

void main() {
  final emitted = {
    for (final entry in section('emitted_stages'))
      entry['stage'] as String: entry['group'] as String,
  };

  test('runs against openvpn_flutter 2.x, at least the reference version', () {
    final upstream = cases['upstream'] as Map<String, Object?>;
    final reference = versionNumbers(upstream['version'] as String);
    final resolved = versionNumbers(resolvedUpstreamVersion());
    expect(resolved.first, reference.first, reason: 'major version');
    var newer = 0;
    for (var i = 0; i < reference.length && newer == 0; i++) {
      newer = resolved[i].compareTo(reference[i]);
    }
    expect(newer, greaterThanOrEqualTo(0),
        reason: 'openvpn_flutter ${resolved.join('.')} is older than the '
            'reference ${reference.join('.')}');
  });

  group('every stage Windows emits', () {
    for (final MapEntry(key: raw, value: expectedGroup) in emitted.entries) {
      test(raw, () {
        final stage = VPNStage.fromRaw(overChannel(raw) as String);
        expect(stage, isNot(VPNStage.unknown));
        expect(stage.name, raw);
        expect(stageGroup(stage), expectedGroup);
      });
    }

    test('includes the resting stage', () {
      expect(VPNStage.fromRaw(null), VPNStage.disconnected);
      expect(emitted, contains('disconnected'));
    });
  });

  group('management state table', () {
    for (final entry in section('management_states')) {
      final state = entry['state'] as String;
      final raw = entry['stage'] as String;
      test('$state -> $raw', () {
        expect(emitted, contains(raw),
            reason: 'a mapped stage must be listed in emitted_stages');
        expect(VPNStage.fromRaw(raw), isNot(VPNStage.unknown));
      });
    }

    test('maps each state once', () {
      final states = [
        for (final entry in section('management_states')) entry['state'],
      ];
      expect(states.toSet(), hasLength(states.length));
    });
  });

  group('management state variants', () {
    for (final entry in section('management_state_variants')) {
      final raw = entry['stage'] as String;
      test(jsonEncode(entry['state']), () {
        expect(emitted, contains(raw));
      });
    }
  });

  group('stage scenarios', () {
    for (final scenario in section('scenarios')) {
      test(scenario['name'] as String, () {
        final sent = (scenario['stages'] as List<Object?>).cast<String>();
        final stages = [
          for (final raw in sent) VPNStage.fromRaw(overChannel(raw) as String),
        ];
        for (final (index, stage) in stages.indexed) {
          expect(stage, isNot(VPNStage.unknown), reason: sent[index]);
          expect(emitted, contains(sent[index]));
        }
        // OpenVPN.disconnect() waits for a stage of the disconnected group.
        final stop = sent.indexOf('disconnecting');
        if (stop >= 0) {
          expect(stages.skip(stop + 1).any((stage) => stage.isDisconnected),
              isTrue,
              reason: 'disconnecting must end in a disconnected stage');
        }
        final events =
            (scenario['events'] as List<Object?>).cast<Map<String, Object?>>();
        if (events.last['event'] == 'exit') {
          expect(stages.last, VPNStage.disconnected);
        }
        // Like Android: error, then disconnected.
        for (final (index, raw) in sent.indexed) {
          if (raw == 'error') expect(sent[index + 1], 'disconnected');
        }
      });
    }
  });

  group('status', () {
    for (final entry in section('status')) {
      test(entry['name'] as String, () {
        final expected = entry['expected'] as Map<String, Object?>;
        final status = VpnStatus.fromNative(overChannel(entry['native']));
        expect(status.connectedOn?.millisecondsSinceEpoch,
            expected['connected_on']);
        expect(status.byteIn, expected['byte_in']);
        expect(status.byteOut, expected['byte_out']);
        if (expected['connected_on'] == null) {
          expect(status.duration, '00:00:00');
        }
      });
    }
  });

  group('vpnlog and logs', () {
    for (final line in section('logs')) {
      test('${line['level']} line', () {
        final log = VpnLog.fromMap(overChannel(line) as Map<Object?, Object?>);
        expect(log.time.millisecondsSinceEpoch, line['time']);
        expect(log.level.name, line['level'],
            reason: 'an unknown level would silently become info');
        expect(log.message, line['message']);
      });
    }

    test('the logs answer is a list of the same maps', () {
      final answer = overChannel(section('logs')) as List<Object?>;
      final logs = [
        for (final log in answer) VpnLog.fromMap(log! as Map<Object?, Object?>),
      ];
      expect(logs.map((log) => log.message),
          section('logs').map((line) => line['message']));
    });
  });
}
