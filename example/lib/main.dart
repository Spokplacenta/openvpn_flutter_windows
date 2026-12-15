import 'dart:async';
import 'dart:io';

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
  StreamSubscription<VpnLog>? _logSubscription;

  final _configPath = TextEditingController();
  final _username = TextEditingController();
  final _password = TextEditingController();
  final _expireMinutes = TextEditingController();

  VPNStage? _stage;
  String? _lastError;
  final List<VpnLog> _logs = [];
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
    _logSubscription = _engine.logStream.listen((log) {
      setState(() {
        _logs.add(log);
        if (_logs.length > 200) _logs.removeAt(0);
      });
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
    final String config;
    try {
      config = await File(_configPath.text.trim()).readAsString();
    } on FileSystemException catch (e) {
      _show('connect: cannot read the .ovpn file: ${e.message}');
      return;
    }
    final minutes = int.tryParse(_expireMinutes.text.trim());
    try {
      final started = await _engine.connect(
        config,
        'example',
        username: _username.text.isEmpty ? null : _username.text,
        password: _password.text.isEmpty ? null : _password.text,
        expireAt: minutes == null
            ? null
            : DateTime.now().add(Duration(minutes: minutes)),
      );
      _show('connect: $started');
    } on PlatformException catch (e) {
      _show('connect: ${e.code} ${e.message}');
    }
    await _refreshLastError();
  }

  Future<void> _disconnect() async {
    final stopwatch = Stopwatch()..start();
    await _engine.disconnect();
    _show('disconnect: done in ${stopwatch.elapsedMilliseconds} ms');
    await _refreshLastError();
  }

  Future<void> _refreshLastError() async {
    final error = await _engine.lastError();
    if (mounted) setState(() => _lastError = error);
  }

  void _show(String message) {
    if (mounted) setState(() => _message = message);
  }

  @override
  void dispose() {
    _stageSubscription?.cancel();
    _statusSubscription?.cancel();
    _logSubscription?.cancel();
    _configPath.dispose();
    _username.dispose();
    _password.dispose();
    _expireMinutes.dispose();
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
            'last error': _lastError ?? '-',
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
          TextField(
            controller: _configPath,
            decoration: const InputDecoration(
              labelText: '.ovpn file (full path)',
            ),
          ),
          TextField(
            controller: _username,
            decoration: const InputDecoration(labelText: 'Username'),
          ),
          TextField(
            controller: _password,
            obscureText: true,
            decoration: const InputDecoration(labelText: 'Password'),
          ),
          TextField(
            controller: _expireMinutes,
            keyboardType: TextInputType.number,
            decoration: const InputDecoration(
              labelText: 'Disconnect after (minutes, optional: expireAt)',
            ),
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
          _Section(title: 'Log (vpnlog)', rows: {
            for (final (index, log) in _logs.reversed.indexed)
              '${index.toString().padLeft(3)} ${log.level.name}': log.message,
          }),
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
