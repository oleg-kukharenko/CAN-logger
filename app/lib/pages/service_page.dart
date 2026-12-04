import 'dart:io' show InternetAddress;

import 'package:material_ui/material_ui.dart';

import '../api/logger_api.dart';
import '../api/status.dart';
import '../bench_commands.dart';
import '../link.dart';
import '../ui/theme.dart';
import '../ui/widgets.dart';
import '../user_settings.dart';
import 'bench_panels.dart';

/// Page 3: settings and a self-test run on the logger.
class ServicePage extends StatefulWidget {
  const ServicePage(
      {super.key,
      required this.link,
      required this.settings,
      required this.bench,
      required this.accessPointAddress,
      required this.appVersion});

  final LinkController link;
  final UserSettings settings;
  final BenchCommands bench;
  final String accessPointAddress; // tried after the address of the settings
  final String appVersion;

  @override
  State<ServicePage> createState() => _ServicePageState();
}

class _ServicePageState extends State<ServicePage> {
  late final _token = TextEditingController(text: widget.settings.token);
  late final _address =
      TextEditingController(text: widget.settings.loggerAddress);
  late int _destination = widget.settings.requestDestination;
  bool _showToken = false;
  String? _addressError;

  bool _testing = false;
  List<SelfTestCheck>? _checks;
  String? _testError;
  DateTime? _testedAt;

  @override
  void dispose() {
    _token.dispose();
    _address.dispose();
    super.dispose();
  }

  Future<void> _saveConnection() async {
    final address = _address.text.trim();
    if (InternetAddress.tryParse(address) == null) {
      setState(() => _addressError = 'Not an IP address');
      return;
    }
    setState(() => _addressError = null);
    await widget.settings.setToken(_token.text);
    await widget.settings.setLoggerAddress(address);
    widget.link.restart();
    if (mounted) showMessage(context, 'Saved · searching for the logger');
  }

  Future<void> _selfTest() async {
    final api = widget.link.api;
    if (api == null) {
      setState(() => _testError = 'Not connected to the logger');
      return;
    }
    setState(() {
      _testing = true;
      _testError = null;
    });
    try {
      final checks = await api.selfTest();
      setState(() {
        _checks = checks;
        _testedAt = DateTime.now();
      });
    } on ApiException catch (e) {
      setState(() => _testError = e.message);
    } catch (_) {
      setState(() => _testError = 'The logger did not answer');
    } finally {
      if (mounted) setState(() => _testing = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    final checks = _checks;
    final passed = checks?.where((c) => c.ok).length ?? 0;
    return ListView(
      padding: const EdgeInsets.fromLTRB(16, 8, 16, 24),
      children: [
        Panel(title: 'Logger self-test', children: [
          const Text(
            'Runs on the logger: CAN ports, recording, disk, clock, the request port '
            'and an engine-hours request to the ECU.',
            style: TextStyle(fontSize: 16, color: Palette.text2),
          ),
          const SizedBox(height: 14),
          FilledButton.icon(
            icon: _testing
                ? const SizedBox.square(
                    dimension: 22,
                    child: CircularProgressIndicator(
                        strokeWidth: 2.5, color: Colors.white))
                : const Icon(Icons.health_and_safety_outlined, size: 28),
            label: Text(_testing ? 'Testing…' : 'Run self-test'),
            onPressed: _testing ? null : _selfTest,
          ),
          if (_testError != null) ...[
            const SizedBox(height: 12),
            Text(_testError!, style: const TextStyle(color: Palette.alarm)),
          ],
          if (checks != null) ...[
            const SizedBox(height: 16),
            Text(
              passed == checks.length
                  ? 'All ${checks.length} checks passed'
                  : '${checks.length - passed} of ${checks.length} checks failed',
              style: TextStyle(
                  fontSize: 22,
                  fontWeight: FontWeight.w600,
                  color:
                      passed == checks.length ? Palette.blue : Palette.alarm),
            ),
            if (_testedAt != null)
              Text('at ${_testedAt!.toLocal().toString().substring(11, 19)}',
                  style: const TextStyle(fontSize: 14, color: Palette.text3)),
            const SizedBox(height: 8),
            for (final c in checks)
              ListTile(
                contentPadding: EdgeInsets.zero,
                leading: Icon(c.ok ? Icons.check_circle : Icons.cancel,
                    color: c.ok ? Palette.blue : Palette.alarm, size: 30),
                title: Text(c.name, style: const TextStyle(fontSize: 18)),
                subtitle: Text(c.detail, style: const TextStyle(fontSize: 15)),
              ),
          ],
        ]),
        ModePanel(link: widget.link),
        EmulatorPanel(link: widget.link, commands: widget.bench),
        Panel(title: 'Connection', children: [
          TextField(
            controller: _token,
            obscureText: !_showToken,
            autocorrect: false,
            enableSuggestions: false,
            style: const TextStyle(fontSize: 18),
            decoration: InputDecoration(
              labelText: 'Logger token',
              helperText: 'The token file made when the logger was installed',
              suffixIcon: IconButton(
                icon:
                    Icon(_showToken ? Icons.visibility_off : Icons.visibility),
                onPressed: () => setState(() => _showToken = !_showToken),
              ),
            ),
          ),
          const SizedBox(height: 16),
          TextField(
            controller: _address,
            keyboardType: TextInputType.number,
            style: const TextStyle(fontSize: 18),
            decoration: InputDecoration(
                labelText: 'Logger address',
                helperText: 'Tried first; then the logger access point '
                    '${widget.accessPointAddress}',
                errorText: _addressError),
          ),
          const SizedBox(height: 16),
          FilledButton(
              onPressed: _saveConnection,
              child: const Text('Save and reconnect')),
        ]),
        Panel(title: 'Requests', children: [
          const Text('Send VIN and engine-hours requests to',
              style: TextStyle(fontSize: 16, color: Palette.text2)),
          const SizedBox(height: 8),
          SegmentedButton<int>(
            style: SegmentedButton.styleFrom(
                textStyle:
                    const TextStyle(fontSize: 17, fontWeight: FontWeight.w600),
                minimumSize: const Size.fromHeight(52)),
            segments: const [
              ButtonSegment(
                  value: UserSettings.engine, label: Text('Engine 0x00')),
              ButtonSegment(
                  value: UserSettings.everyone, label: Text('Global 0xFF')),
            ],
            selected: {_destination},
            onSelectionChanged: (s) async {
              setState(() => _destination = s.first);
              await widget.settings.setRequestDestination(s.first);
            },
          ),
          const SizedBox(height: 8),
          const Text(
            'A global request reaches every ECU; a VIN then comes by broadcast (BAM).',
            style: TextStyle(fontSize: 14, color: Palette.text3),
          ),
        ]),
        ListenableBuilder(
          listenable: widget.link,
          builder: (context, _) => Panel(title: 'About', children: [
            Text('OCULUS ${widget.appVersion}',
                style: const TextStyle(fontSize: 18)),
            Text('Logger: ${widget.link.host ?? 'not connected'}',
                style: const TextStyle(fontSize: 16, color: Palette.text2)),
            if (widget.link.time != null)
              Text(
                'Clock offset phone − Pi: ${widget.link.time!.offsetMs} ms '
                '(Pi clock: ${widget.link.time!.clock})',
                style: const TextStyle(fontSize: 16, color: Palette.text2),
              ),
          ]),
        ),
      ],
    );
  }
}
