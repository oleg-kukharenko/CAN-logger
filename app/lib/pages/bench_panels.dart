import 'package:material_ui/material_ui.dart';

import '../api/logger_api.dart';
import '../api/status.dart';
import '../bench_commands.dart';
import '../format.dart';
import '../link.dart';
import '../modes.dart';
import '../ui/theme.dart';
import '../ui/widgets.dart';

/// The device mode: what the logger's ports do. The modes, their roles and
/// the scenarios come from `GET /status`; the switch runs on the logger in
/// the background while the status says "switching".
class ModePanel extends StatefulWidget {
  const ModePanel({super.key, required this.link});

  final LinkController link;

  @override
  State<ModePanel> createState() => _ModePanelState();
}

class _ModePanelState extends State<ModePanel> {
  bool _sending = false;

  Future<void> _choose(LoggerStatus status) async {
    final choice = await showDialog<({String mode, String? scenario})>(
      context: context,
      builder: (_) => ModeDialog(status: status),
    );
    final api = widget.link.api;
    if (choice == null || !mounted) return;
    if (api == null) {
      showMessage(context, 'Not connected to the logger', error: true);
      return;
    }
    setState(() => _sending = true);
    try {
      final started = await api.setMode(choice.mode, scenario: choice.scenario);
      if (mounted) {
        showMessage(
            context,
            started
                ? 'Switching to ${choice.mode}…'
                : 'Already in ${choice.mode}');
      }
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
  Widget build(BuildContext context) => ListenableBuilder(
        listenable: widget.link,
        builder: (context, _) {
          final s = widget.link.status;
          final mode = s?.currentMode;
          final switching = _sending || (s?.switching ?? false);
          return Panel(title: 'Logger mode', children: [
            if (s == null)
              const Text('Not connected to the logger',
                  style: TextStyle(fontSize: 17, color: Palette.text2))
            else ...[
              Text(s.mode,
                  style: const TextStyle(
                      fontSize: 22, fontWeight: FontWeight.w600)),
              if (mode != null)
                Text(describeMode(mode),
                    style: const TextStyle(fontSize: 16, color: Palette.text2)),
              if (s.scenario != null)
                Text('Scenario ${s.scenario}',
                    style: const TextStyle(fontSize: 16, color: Palette.text2)),
              if (s.off) ...[
                const SizedBox(height: 8),
                Text(offSummary(s),
                    style: const TextStyle(
                        fontSize: 17,
                        fontWeight: FontWeight.w600,
                        color: Palette.warning)),
              ],
            ],
            const SizedBox(height: 12),
            OutlinedButton.icon(
              icon: switching
                  ? const SizedBox.square(
                      dimension: 22,
                      child: CircularProgressIndicator(strokeWidth: 2.5))
                  : const Icon(Icons.swap_horiz),
              label: Text(switching ? 'Switching…' : 'Change mode'),
              onPressed: switching ||
                      s == null ||
                      s.modes.isEmpty ||
                      widget.link.api == null
                  ? null
                  : () => _choose(s),
            ),
          ]);
        },
      );
}

/// Picks a mode, and the scenario of its generators when there is a choice.
/// Pops `(mode, scenario)`; the scenario is null when not asked.
class ModeDialog extends StatefulWidget {
  const ModeDialog({super.key, required this.status});

  final LoggerStatus status;

  @override
  State<ModeDialog> createState() => _ModeDialogState();
}

class _ModeDialogState extends State<ModeDialog> {
  late String _mode = widget.status.mode;
  late String? _scenario =
      widget.status.scenario ?? widget.status.scenarios.firstOrNull;

  ModeInfo? get _chosen =>
      widget.status.modes.where((m) => m.name == _mode).firstOrNull;

  bool get _asksScenario =>
      (_chosen?.generators.isNotEmpty ?? false) &&
      widget.status.scenarios.length > 1;

  @override
  Widget build(BuildContext context) {
    final s = widget.status;
    return AlertDialog(
      title: const Text('Logger mode'),
      content: SingleChildScrollView(
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            RadioGroup<String>(
              groupValue: _mode,
              onChanged: (m) => setState(() => _mode = m ?? _mode),
              child: Column(mainAxisSize: MainAxisSize.min, children: [
                for (final m in s.modes)
                  RadioListTile<String>(
                    contentPadding: EdgeInsets.zero,
                    value: m.name,
                    title: Text(m.name + (m.name == s.mode ? ' (now)' : ''),
                        style: const TextStyle(fontSize: 18)),
                    subtitle: Text(describeMode(m),
                        style: const TextStyle(fontSize: 15)),
                  ),
              ]),
            ),
            if (_asksScenario) ...[
              const SizedBox(height: 8),
              DropdownButtonFormField<String>(
                initialValue: _scenario,
                isExpanded: true,
                decoration:
                    const InputDecoration(labelText: 'Generator scenario'),
                items: [
                  for (final name in s.scenarios)
                    DropdownMenuItem(value: name, child: Text(name)),
                ],
                onChanged: (name) => setState(() => _scenario = name),
              ),
            ],
            const SizedBox(height: 12),
            const Text(
              'Check the wiring before switching: generators and replay '
              'transmit on their ports. The link may drop for a while.',
              style: TextStyle(fontSize: 15, color: Palette.text2),
            ),
          ],
        ),
      ),
      actions: [
        TextButton(
            onPressed: () => Navigator.pop(context),
            child: const Text('Cancel')),
        FilledButton(
          onPressed: _chosen == null
              ? null
              : () => Navigator.pop(context, (
                    mode: _mode,
                    scenario: _asksScenario ? _scenario : null,
                  )),
          child: const Text('Switch'),
        ),
      ],
    );
  }
}

/// Commands to the generators, shown while generators run, with
/// the journal of what was sent. With several generators the user picks the
/// bus of the scenario the command goes to.
class EmulatorPanel extends StatefulWidget {
  const EmulatorPanel({super.key, required this.link, required this.commands});

  final LinkController link;
  final BenchCommands commands;

  @override
  State<EmulatorPanel> createState() => _EmulatorPanelState();
}

class _EmulatorPanelState extends State<EmulatorPanel> {
  final _journal = <({DateTime t, String text, String? error})>[];
  bool _sending = false;
  String? _bus; // chosen by the user; the first generator otherwise

  Future<void> _send(BenchCommand c, String bus) async {
    final api = widget.link.api;
    if (api == null) {
      showMessage(context, 'Not connected to the logger', error: true);
      return;
    }
    setState(() => _sending = true);
    String? error;
    try {
      // The bus is always named: a command goes to the generator the user
      // saw, even if the mode changed since the last status.
      await api.emulator(c.target, c.cmd, bus: bus);
    } on ApiException catch (e) {
      error = e.message;
    } catch (_) {
      error = 'the logger did not answer';
    }
    if (!mounted) return;
    setState(() {
      _sending = false;
      _journal.insert(
          0, (t: DateTime.now(), text: 'bus $bus: ${c.cmd}', error: error));
      if (_journal.length > widget.commands.journal) _journal.removeLast();
    });
  }

  @override
  Widget build(BuildContext context) => ListenableBuilder(
        listenable: widget.link,
        builder: (context, _) {
          final generators = widget.link.status?.generators ?? const [];
          if (generators.isEmpty) return const SizedBox.shrink();
          final names = [for (final g in generators) g.bus];
          final bus = names.contains(_bus) ? _bus! : names.first;
          return Panel(title: 'Generator commands', children: [
            if (names.length > 1) ...[
              const Text('Send to the generator of bus',
                  style: TextStyle(fontSize: 16, color: Palette.text2)),
              const SizedBox(height: 6),
              SegmentedButton<String>(
                style: SegmentedButton.styleFrom(
                    textStyle: const TextStyle(
                        fontSize: 17, fontWeight: FontWeight.w600),
                    minimumSize: const Size.fromHeight(48)),
                segments: [
                  for (final n in names)
                    ButtonSegment(value: n, label: Text('Bus $n')),
                ],
                selected: {bus},
                onSelectionChanged: (s) => setState(() => _bus = s.first),
              ),
              const SizedBox(height: 14),
            ] else ...[
              Text('Generator of bus $bus',
                  style: const TextStyle(fontSize: 16, color: Palette.text2)),
              const SizedBox(height: 10),
            ],
            for (final g in widget.commands.groups) ...[
              Text(g.title,
                  style: const TextStyle(fontSize: 16, color: Palette.text2)),
              const SizedBox(height: 6),
              Wrap(spacing: 8, runSpacing: 8, children: [
                for (final c in g.commands)
                  OutlinedButton(
                    onPressed: _sending ? null : () => _send(c, bus),
                    child: Text(c.label),
                  ),
              ]),
              const SizedBox(height: 14),
            ],
            const Divider(color: Palette.line),
            Text('Sent', style: Theme.of(context).textTheme.titleSmall),
            const SizedBox(height: 6),
            if (_journal.isEmpty)
              const Text('Nothing sent yet',
                  style: TextStyle(color: Palette.text3))
            else
              for (final j in _journal)
                Padding(
                  padding: const EdgeInsets.only(bottom: 4),
                  child: Text(
                    '${clockTime(j.t)}  ${j.text}${j.error == null ? '' : ' — ${j.error}'}',
                    style: TextStyle(
                        fontSize: 15,
                        color: j.error == null ? Palette.text2 : Palette.alarm,
                        fontFeatures: const [FontFeature.tabularFigures()]),
                  ),
                ),
          ]);
        },
      );
}
