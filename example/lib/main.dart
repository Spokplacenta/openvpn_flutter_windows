import 'dart:async';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:openvpn_flutter/openvpn_flutter.dart';
import 'package:openvpn_flutter_windows/openvpn_flutter_windows.dart';

void main() => runApp(const ExampleApp());

class ExampleApp extends StatelessWidget {
  const ExampleApp({super.key});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'openvpn_flutter_windows',
      theme: ThemeData(colorSchemeSeed: Colors.teal, useMaterial3: true),
      home: const VpnPage(),
    );
  }
}

class VpnPage extends StatefulWidget {
  const VpnPage({super.key});

  @override
  State<VpnPage> createState() => _VpnPageState();
}

class _VpnPageState extends State<VpnPage> {
  final OpenVPN _engine = OpenVPN();
  StreamSubscription<VPNStage>? _stageSubscription;
  StreamSubscription<VpnStatus>? _statusSubscription;

  VPNStage? _stage;
  VpnStatus _status = VpnStatus.empty();
  WindowsDiagnostics? _diagnostics;
  String? _message;

  @override
  void initState() {
    super.initState();
    _stageSubscription = _engine.stageStream.listen((stage) {
      setState(() => _stage = stage);
    });
    _statusSubscription = _engine.statusStream.listen((status) {
      setState(() => _status = status);
    });
    _start();
  }

  Future<void> _start() async {
    try {
      await _engine.initialize(
        lastStatus: (status) => setState(() => _status = status),
      );
    } on PlatformException catch (e) {
      _show('initialize: ${e.code} ${e.message}');
    }
    await _refreshDiagnostics();
  }

  Future<void> _refreshDiagnostics() async {
    try {
      final diagnostics = await OpenVpnFlutterWindows.diagnostics();
      setState(() => _diagnostics = diagnostics);
    } on PlatformException catch (e) {
      _show('diagnostics: ${e.code} ${e.message}');
    }
  }

  Future<void> _connect() async {
    try {
      // A placeholder: connecting is not implemented yet.
      await _engine.connect('client\n', 'example');
    } on PlatformException catch (e) {
      _show('connect: ${e.code} ${e.message}');
    }
  }

  Future<void> _disconnect() async {
    await _engine.disconnect();
    _show('disconnect: done');
  }

  void _show(String message) {
    if (mounted) setState(() => _message = message);
  }

  @override
  void dispose() {
    _stageSubscription?.cancel();
    _statusSubscription?.cancel();
    _engine.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final diagnostics = _diagnostics;
    return Scaffold(
      appBar: AppBar(title: const Text('openvpn_flutter_windows')),
      body: ListView(
        padding: const EdgeInsets.all(16),
        children: [
          _Section(title: 'Stage', rows: {
            'stageStream': _stage?.name ?? '(nothing yet)',
          }),
          _Section(title: 'Status', rows: {
            'connected on': '${_status.connectedOn ?? '-'}',
            'duration': _status.duration ?? '-',
            'bytes in': _status.byteIn ?? '-',
            'bytes out': _status.byteOut ?? '-',
          }),
          _Section(
            title: 'Diagnostics',
            rows: diagnostics == null
                ? const {'': 'loading…'}
                : {
                    for (final entry in diagnostics.raw.entries)
                      entry.key: '${entry.value}',
                  },
          ),
          const SizedBox(height: 8),
          Wrap(spacing: 8, runSpacing: 8, children: [
            FilledButton(
              onPressed: _refreshDiagnostics,
              child: const Text('Refresh diagnostics'),
            ),
            OutlinedButton(
              onPressed: _connect,
              child: const Text('Connect'),
            ),
            OutlinedButton(
              onPressed: _disconnect,
              child: const Text('Disconnect'),
            ),
          ]),
          if (_message != null) ...[
            const SizedBox(height: 16),
            SelectableText(_message!),
          ],
        ],
      ),
    );
  }
}

class _Section extends StatelessWidget {
  const _Section({required this.title, required this.rows});

  final String title;
  final Map<String, String> rows;

  @override
  Widget build(BuildContext context) {
    return Card(
      child: Padding(
        padding: const EdgeInsets.all(12),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Text(title, style: Theme.of(context).textTheme.titleMedium),
            const SizedBox(height: 8),
            for (final row in rows.entries)
              Row(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  SizedBox(width: 160, child: Text(row.key)),
                  Expanded(child: SelectableText(row.value)),
                ],
              ),
          ],
        ),
      ),
    );
  }
}
