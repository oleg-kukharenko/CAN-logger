import 'package:material_ui/material_ui.dart';

import '../api/logger_api.dart';
import '../api/status.dart';
import '../format.dart';
import '../link.dart';
import '../modes.dart';
import '../ui/theme.dart';
import '../ui/widgets.dart';

/// Page 1: the health of the system, the buses, the recording and requests.
class DashboardPage extends StatelessWidget {
  const DashboardPage(
      {super.key, required this.link, required this.requestDestination});

  final LinkController link;
  final int Function() requestDestination;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
        listenable: link,
        builder: (context, _) {
          final status = link.status;
          return ListView(
            padding: const EdgeInsets.fromLTRB(16, 8, 16, 24),
            children: [
              _HealthPanel(link: link),
              if (status != null) ...[
                if (status.generators.isNotEmpty || status.off)
                  GeneratorPanel(status: status),
                for (final bus in status.buses)
                  BusPanel(
                      key: ValueKey('bus ${bus.interface}'),
                      bus: bus,
                      history: link.rateHistory(bus.interface),
                      api: link.api),
                if (!status.off) _ControlPanel(status: status, api: link.api),
                if (status.requestPort != null)
                  _RequestPanel(
                      status: status,
                      api: link.api,
                      destination: requestDestination),
                _StoragePanel(status: status),
                _EventsPanel(events: status.events),
              ],
            ],
          );
        },
      );
}

/// The worst news first: link, mode switch, recording state.
({Color color, String title, String detail}) health(LinkController link) {
  final s = link.status;
  switch (link.state) {
    case LinkState.unauthorized:
      return (
        color: Palette.alarm,
        title: 'Wrong token',
        detail: 'Set the logger token in Service'
      );
    case LinkState.searching:
      return (
        color: Palette.text3,
        title: 'Searching for the logger',
        detail: link.error ?? ''
      );
    case LinkState.lost:
      return (
        color: Palette.alarm,
        title: 'Logger lost',
        detail: 'Searching again · ${link.error ?? ''}'
      );
    case LinkState.stale:
      return (
        color: Palette.warning,
        title: 'Data is stale',
        detail: 'No answer from ${link.host}'
      );
    case LinkState.online:
      break;
  }
  final where = '${link.host} · mode ${s?.mode ?? '—'}';
  if (s != null && s.switching) {
    return (color: Palette.warning, title: 'Switching mode…', detail: where);
  }
  if (s != null && s.off) {
    final down = s.generators
        .expand((g) => g.programs)
        .where((p) => !p.running)
        .map((p) => '${p.program} on ${p.interface}');
    return (
      color: down.isEmpty ? Palette.paleBlue : Palette.warning,
      title: 'Recording off',
      detail: down.isEmpty
          ? '${offSummary(s)} · $where'
          : 'Not running: ${down.join(', ')} · $where'
    );
  }
  return switch (s?.state) {
    'recording' => (
        color: Palette.blue,
        title: 'Healthy · recording',
        detail: where
      ),
    'stopped' => (
        color: Palette.warning,
        title: 'Recording stopped',
        detail: where
      ),
    'detecting' => (
        color: Palette.warning,
        title: 'Detecting bus bitrate',
        detail: where
      ),
    'bus_silent' => (
        color: Palette.warning,
        title: 'Bus silent',
        detail: 'Ignition off or cable · $where'
      ),
    'bus_off' => (
        color: Palette.alarm,
        title: 'Controller bus-off',
        detail: where
      ),
    'error_passive' => (
        color: Palette.alarm,
        title: 'Controller error-passive',
        detail: where
      ),
    'port_down' => (
        color: Palette.alarm,
        title: 'Recording port down',
        detail: 'The logger is bringing it back · $where'
      ),
    'disk_low' => (
        color: Palette.alarm,
        title: 'Disk almost full',
        detail: where
      ),
    _ => (color: Palette.text3, title: s?.state ?? '—', detail: where),
  };
}

class _HealthPanel extends StatelessWidget {
  const _HealthPanel({required this.link});

  final LinkController link;

  @override
  Widget build(BuildContext context) {
    final h = health(link);
    final s = link.status;
    return Panel(children: [
      Row(children: [
        Container(
          width: 26,
          height: 26,
          decoration:
              BoxDecoration(color: h.color, shape: BoxShape.circle, boxShadow: [
            BoxShadow(
                color: h.color.withValues(alpha: 0.35),
                blurRadius: 10,
                spreadRadius: 2),
          ]),
        ),
        const SizedBox(width: 16),
        Expanded(
          child:
              Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
            Text(h.title,
                style:
                    const TextStyle(fontSize: 26, fontWeight: FontWeight.w600)),
            if (h.detail.isNotEmpty)
              Text(h.detail,
                  style: const TextStyle(fontSize: 16, color: Palette.text2)),
          ]),
        ),
      ]),
      if (s != null) ...[
        const SizedBox(height: 12),
        Text(
          'Pi clock ${s.clock} · up ${duration(Duration(seconds: s.uptimeS))}',
          style: const TextStyle(fontSize: 15, color: Palette.text3),
        ),
      ],
    ]);
  }
}

/// The state of one recording port, in words and colour.
({String text, Color color}) busState(String state) => switch (state) {
      'recording' => (text: 'recording', color: Palette.blue),
      'detecting' => (text: 'detecting bitrate', color: Palette.warning),
      'bus_silent' => (text: 'bus silent', color: Palette.warning),
      'stopped' => (text: 'stopped', color: Palette.warning),
      'bus_off' => (text: 'bus-off', color: Palette.alarm),
      'error_passive' => (text: 'error-passive', color: Palette.alarm),
      'port_down' => (text: 'port down', color: Palette.alarm),
      _ => (text: state, color: Palette.text3),
    };

/// One recording port: its traffic, its state and its bitrate control.
class BusPanel extends StatefulWidget {
  const BusPanel(
      {super.key, required this.bus, required this.history, required this.api});

  final BusStatus bus;
  final List<double> history;
  final LoggerApi? api;

  @override
  State<BusPanel> createState() => _BusPanelState();
}

class _BusPanelState extends State<BusPanel> {
  // An extended frame of 8 bytes is about 128 bits on the wire with stuffing.
  static const _bitsPerFrame = 128;

  bool _sending = false;

  Future<void> _setBitrate(LoggerApi api, String mode) async {
    setState(() => _sending = true);
    try {
      await api.setBitrate(mode, interface: widget.bus.interface);
    } on ApiException catch (e) {
      if (mounted) showMessage(context, e.message, error: true);
    } catch (_) {
      if (mounted) {
        showMessage(context, 'The logger did not answer', error: true);
      }
    } finally {
      if (mounted) setState(() => _sending = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    final bus = widget.bus;
    final api = widget.api;
    final state = busState(bus.state);
    final load = bus.bitrate == 0
        ? 0.0
        : bus.framesPerSecond * _bitsPerFrame / bus.bitrate;
    final recognizedShare = bus.framesReceived == 0
        ? 0.0
        : bus.framesRecognized / bus.framesReceived;
    return Panel(
      title: 'Bus ${bus.interface}',
      trailing: Text(state.text,
          style: TextStyle(
              fontSize: 17, fontWeight: FontWeight.w600, color: state.color)),
      children: [
        Row(children: [
          Expanded(child: BigValue('${bus.framesPerSecond}', 'frames / s')),
          const SizedBox(width: 12),
          Expanded(child: BigValue(count(bus.framesReceived), 'received')),
          const SizedBox(width: 12),
          Expanded(child: BigValue(count(bus.framesRecognized), 'recognized')),
        ]),
        const SizedBox(height: 14),
        Sparkline(values: widget.history),
        const Padding(
          padding: EdgeInsets.only(top: 4, bottom: 12),
          child: Row(children: [
            Text('−2 min',
                style: TextStyle(fontSize: 13, color: Palette.text3)),
            Spacer(),
            Text('now', style: TextStyle(fontSize: 13, color: Palette.text3)),
          ]),
        ),
        MeterBar(
          label: 'Bus load',
          fraction: load,
          text: '${(load * 100).toStringAsFixed(1)} %',
          color: load > 0.7 ? Palette.alarm : null,
        ),
        MeterBar(
          label: 'Recognized by the J1939 database',
          fraction: recognizedShare,
          text: '${(recognizedShare * 100).toStringAsFixed(1)} %',
        ),
        Text(
          '${bus.lastFrameAgeMs == null ? 'No frame received yet' : 'Last frame ${bus.lastFrameAgeMs} ms ago'}'
          ' · controller ${bus.controller} · lost by the controller ${bus.rxOverruns}',
          style: const TextStyle(fontSize: 15, color: Palette.text3),
        ),
        const SizedBox(height: 16),
        Text('Bitrate of ${bus.interface}',
            style: const TextStyle(fontSize: 16, color: Palette.text2)),
        const SizedBox(height: 8),
        SegmentedButton<String>(
          style: SegmentedButton.styleFrom(
              textStyle:
                  const TextStyle(fontSize: 17, fontWeight: FontWeight.w600),
              minimumSize: const Size.fromHeight(52)),
          // Auto, and the bitrates the logger itself may be fixed to.
          segments: [
            const ButtonSegment(value: 'auto', label: Text('Auto')),
            for (final b in bus.bitrates)
              ButtonSegment(value: '$b', label: Text('${b ~/ 1000} kbit/s')),
          ],
          selected: {bus.bitrateMode},
          onSelectionChanged: _sending || api == null
              ? null
              : (choice) => _setBitrate(api, choice.first),
        ),
        const SizedBox(height: 8),
        Text(
          bus.bitrate == 0
              ? 'Bitrate not found yet'
              : 'On the bus: ${bus.bitrate ~/ 1000} kbit/s'
                  '${bus.bitrateMode == 'auto' ? ' (detected)' : ' (fixed)'}',
          style: const TextStyle(fontSize: 15, color: Palette.text3),
        ),
      ],
    );
  }
}

/// The generators of the mode, and in a mode without recording what runs
/// instead.
class GeneratorPanel extends StatelessWidget {
  const GeneratorPanel({super.key, required this.status});

  final LoggerStatus status;

  @override
  Widget build(BuildContext context) {
    final s = status;
    return Panel(
      title: s.buses.isEmpty ? offSummary(s) : 'Generators',
      children: [
        if (s.scenario != null)
          Text('Scenario ${s.scenario}',
              style: const TextStyle(fontSize: 16, color: Palette.text2)),
        for (final g in s.generators) ...[
          const SizedBox(height: 10),
          Text('Bus ${g.bus} · ${g.bitrate ~/ 1000} kbit/s',
              style:
                  const TextStyle(fontSize: 18, fontWeight: FontWeight.w600)),
          for (final p in g.programs)
            Padding(
              padding: const EdgeInsets.only(top: 4),
              child: Row(children: [
                Icon(p.running ? Icons.check_circle : Icons.cancel,
                    size: 22, color: p.running ? Palette.blue : Palette.alarm),
                const SizedBox(width: 8),
                Expanded(
                  child: Text(
                      '${p.program} on ${p.interface} · '
                      '${p.running ? 'running' : 'not running'}'
                      '${p.restarts == 0 ? '' : ' · restarts ${p.restarts}'}',
                      style: const TextStyle(fontSize: 16)),
                ),
              ]),
            ),
        ],
        if (s.generators.isEmpty)
          const Text('No generator runs in this mode',
              style: TextStyle(fontSize: 16, color: Palette.text2)),
      ],
    );
  }
}

class _ControlPanel extends StatefulWidget {
  const _ControlPanel({required this.status, required this.api});

  final LoggerStatus status;
  final LoggerApi? api;

  @override
  State<_ControlPanel> createState() => _ControlPanelState();
}

class _ControlPanelState extends State<_ControlPanel> {
  bool _sending = false;

  Future<void> _run(Future<Object?> Function() command) async {
    setState(() => _sending = true);
    try {
      await command();
    } on ApiException catch (e) {
      if (mounted) showMessage(context, e.message, error: true);
    } catch (_) {
      if (mounted) {
        showMessage(context, 'The logger did not answer', error: true);
      }
    } finally {
      if (mounted) setState(() => _sending = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    final s = widget.status;
    final api = widget.api;
    final recording = s.state != 'stopped';
    final busy = _sending || api == null;
    return Panel(title: 'Logger control', children: [
      FilledButton.icon(
        icon: Icon(recording ? Icons.stop_rounded : Icons.play_arrow_rounded,
            size: 30),
        label:
            Text(recording ? 'Stop reading packets' : 'Start reading packets'),
        style: FilledButton.styleFrom(
            backgroundColor: recording ? Palette.alarm : Palette.blue,
            minimumSize: const Size.fromHeight(60)),
        onPressed:
            busy ? null : () => _run(() => api.record(start: !recording)),
      ),
    ]);
  }
}

class _RequestPanel extends StatefulWidget {
  const _RequestPanel(
      {required this.status, required this.api, required this.destination});

  final LoggerStatus status;
  final LoggerApi? api;
  final int Function() destination;

  @override
  State<_RequestPanel> createState() => _RequestPanelState();
}

class _RequestPanelState extends State<_RequestPanel> {
  static const _kinds = [
    (what: 'vin', label: 'Request VIN', icon: Icons.badge_outlined),
    (what: 'hours', label: 'Engine hours', icon: Icons.timer_outlined),
  ];
  static const _results = {
    'ok': 'OK',
    'nack': 'Refused by the ECU (NACK)',
    'timeout': 'No answer',
    'broken': 'Multi-frame answer broken off',
    'busy': 'Another request is running',
    'no_bitrate': 'Bus bitrate not known',
    'bus_off': 'Request port bus-off',
    'port_error': 'Request port error',
    'cancelled': 'Cancelled',
  };

  String? _asked; // the kind asked for by this screen, until its result shows

  Future<void> _ask(String what) async {
    final api = widget.api;
    if (api == null) return;
    setState(() => _asked = what);
    try {
      await api.request(what, destination: widget.destination());
    } on ApiException catch (e) {
      if (mounted) showMessage(context, e.message, error: true);
      setState(() => _asked = null);
    } catch (_) {
      if (mounted) {
        showMessage(context, 'The logger did not answer', error: true);
      }
      setState(() => _asked = null);
    }
  }

  @override
  Widget build(BuildContext context) {
    final s = widget.status;
    final last = s.lastRequest;
    if (_asked != null && !s.requestsBusy && last?.what == _asked) {
      _asked = null;
    }
    final waiting = s.requestsBusy || _asked != null;
    return Panel(title: 'Requests to the ECU', children: [
      if (s.requestPort != null) ...[
        Text(
            'Through ${s.requestPort!.interface} · '
            '${s.requestPort!.loggerTx} frames sent by the logger',
            style: const TextStyle(fontSize: 15, color: Palette.text3)),
        const SizedBox(height: 10),
      ],
      Row(children: [
        for (final k in _kinds) ...[
          Expanded(
            child: OutlinedButton.icon(
              icon: waiting &&
                      (_asked == k.what ||
                          last?.what == k.what && s.requestsBusy)
                  ? const SizedBox.square(
                      dimension: 22,
                      child: CircularProgressIndicator(strokeWidth: 2.5))
                  : Icon(k.icon, size: 26),
              label: Text(k.label),
              // The logger refuses requests (no_bitrate) until the bitrate
              // of a recording port is known.
              onPressed: waiting ||
                      widget.api == null ||
                      s.buses.every((b) => b.bitrate == 0)
                  ? null
                  : () => _ask(k.what),
            ),
          ),
          if (k != _kinds.last) const SizedBox(width: 12),
        ],
      ]),
      const SizedBox(height: 14),
      Container(
        padding: const EdgeInsets.all(16),
        decoration: BoxDecoration(
            color: Colors.white,
            borderRadius: BorderRadius.circular(14),
            border: Border.all(color: Palette.line)),
        child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
          for (final k in _kinds)
            _resultLine(k.what, k.label, s.requests[k.what]),
        ]),
      ),
    ]);
  }

  Widget _resultLine(String what, String label, RequestOutcome? r) {
    final name = what == 'vin' ? 'VIN' : 'Engine hours';
    final value = r?.value;
    final ok = r?.result == 'ok' && value != null;
    final text = r == null
        ? 'not requested yet'
        : ok
            ? '$value${r.unit == null ? '' : ' ${r.unit}'}'
            : _results[r.result] ?? r.result;
    return Padding(
      padding: const EdgeInsets.symmetric(vertical: 6),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Text(name, style: const TextStyle(fontSize: 15, color: Palette.text3)),
        SelectableText(text,
            style: TextStyle(
                fontSize: 24,
                fontWeight: FontWeight.w600,
                color: r == null
                    ? Palette.text3
                    : ok
                        ? Palette.text
                        : Palette.alarm,
                fontFeatures: const [FontFeature.tabularFigures()])),
        if (r != null)
          Text('at ${clockTime(DateTime.fromMillisecondsSinceEpoch(r.tMs))}',
              style: const TextStyle(fontSize: 14, color: Palette.text3)),
      ]),
    );
  }
}

class _StoragePanel extends StatelessWidget {
  const _StoragePanel({required this.status});

  final LoggerStatus status;

  @override
  Widget build(BuildContext context) {
    final file = status.file;
    return Panel(title: 'Recording', children: [
      if (status.off)
        const Text('Recording off: this mode has no recording ports',
            style: TextStyle(color: Palette.text2))
      else if (file == null)
        const Text('No file open: reading is stopped',
            style: TextStyle(color: Palette.text2))
      else ...[
        Text(file.name,
            style: const TextStyle(fontSize: 17, fontWeight: FontWeight.w600)),
        Text(
            '${bytes(file.size)} since ${clockTime(DateTime.fromMillisecondsSinceEpoch(file.sinceMs))}',
            style: const TextStyle(fontSize: 15, color: Palette.text3)),
        const SizedBox(height: 12),
      ],
      MeterBar(
        label: 'Logger disk used',
        fraction:
            status.diskTotal == 0 ? 0 : 1 - status.diskFree / status.diskTotal,
        text: '${bytes(status.diskFree)} free of ${bytes(status.diskTotal)}',
        color: status.diskLow ? Palette.alarm : null,
      ),
    ]);
  }
}

/// The last events of the logger, newest on top.
class _EventsPanel extends StatelessWidget {
  const _EventsPanel({required this.events});

  final List<LoggerEvent> events;

  @override
  Widget build(BuildContext context) => Panel(title: 'Events', children: [
        if (events.isEmpty)
          const Text('No events yet', style: TextStyle(color: Palette.text3))
        else
          for (final e in events.reversed)
            Padding(
              padding: const EdgeInsets.only(bottom: 6),
              child:
                  Row(crossAxisAlignment: CrossAxisAlignment.start, children: [
                SizedBox(
                  width: 92,
                  child: Text(
                      clockTime(DateTime.fromMillisecondsSinceEpoch(e.tMs)),
                      style: const TextStyle(
                          fontSize: 15,
                          color: Palette.text3,
                          fontFeatures: [FontFeature.tabularFigures()])),
                ),
                Expanded(
                    child: Text(e.text,
                        style: const TextStyle(fontSize: 15, height: 1.3))),
              ]),
            ),
      ]);
}
