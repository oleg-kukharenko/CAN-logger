import 'package:material_ui/material_ui.dart';

import '../api/logger_api.dart';
import '../api/status.dart';
import '../app_defaults.dart';
import '../export/converter.dart';
import '../export/dump_service.dart';
import '../format.dart';
import '../j1939/database.dart';
import '../j1939/frame.dart';
import '../link.dart';
import '../live_stream.dart';
import '../modes.dart';
import '../ui/theme.dart';
import '../ui/widgets.dart';

/// Asks CSV or JSON; null when dismissed.
Future<DumpFormat?> askFormat(BuildContext context, String action) =>
    showDialog<DumpFormat>(
      context: context,
      builder: (context) => SimpleDialog(
        title: Text(action),
        children: [
          for (final f in DumpFormat.values)
            SimpleDialogOption(
              onPressed: () => Navigator.pop(context, f),
              padding: const EdgeInsets.symmetric(horizontal: 24, vertical: 14),
              child: Row(children: [
                Icon(
                    f == DumpFormat.csv
                        ? Icons.table_chart_outlined
                        : Icons.data_object,
                    color: Palette.blue),
                const SizedBox(width: 14),
                Text(
                    f == DumpFormat.csv
                        ? 'CSV — spreadsheet'
                        : 'JSON — structured',
                    style: const TextStyle(fontSize: 18)),
              ]),
            ),
        ],
      ),
    );

/// Page 2: raw files of past test drives on the logger, and the live stream.
class FilesPage extends StatefulWidget {
  const FilesPage(
      {super.key,
      required this.link,
      required this.dumps,
      required this.stream,
      required this.db,
      required this.replay});

  final LinkController link;
  final DumpService dumps;
  final LiveStream stream;
  final J1939Database db;
  final ReplayOptions replay;

  @override
  State<FilesPage> createState() => FilesPageState();
}

class FilesPageState extends State<FilesPage> {
  List<LogFile> _files = [];
  LogFile? _selected;
  Set<DumpFormat> _saved = {};
  String? _busy; // what is running, for the screen
  String? _error;

  LoggerApi? get _api => widget.link.api;

  /// The file chosen on this page (the header's Save / Share use it).
  LogFile? get selected => _selected;

  @override
  void initState() {
    super.initState();
    widget.stream.attach(_api);
    widget.stream.start();
    refresh();
  }

  @override
  void dispose() {
    widget.stream.stop();
    super.dispose();
  }

  Future<void> refresh() async {
    final api = _api;
    if (api == null) {
      setState(() => _error = 'Not connected to the logger');
      return;
    }
    try {
      final files = await api.files();
      // Past drives: closed files only; the one being written is still growing.
      final closed = files.where((f) => !f.open).toList();
      final keep = closed.where((f) => f.name == _selected?.name).firstOrNull;
      final selected = keep ?? closed.firstOrNull;
      final saved = selected == null
          ? <DumpFormat>{}
          : await widget.dumps.saved(selected);
      if (!mounted) return;
      setState(() {
        _files = closed;
        _selected = selected;
        _saved = saved;
        _error = null;
      });
    } on ApiException catch (e) {
      setState(() => _error = e.message);
    } catch (_) {
      setState(() => _error = 'The logger did not answer');
    }
  }

  Future<void> _select(LogFile? file) async {
    setState(() => _selected = file);
    if (file == null) return;
    final saved = await widget.dumps.saved(file);
    if (mounted) setState(() => _saved = saved);
  }

  Future<void> _work(
      String what, Future<String?> Function(LoggerApi api) action) async {
    final api = _api;
    if (api == null || _busy != null) return;
    setState(() => _busy = what);
    try {
      final message = await action(api);
      if (mounted && message != null) showMessage(context, message);
    } on ApiException catch (e) {
      if (mounted) showMessage(context, e.message, error: true);
    } catch (e) {
      if (mounted) showMessage(context, '$what failed: $e', error: true);
    } finally {
      if (mounted) setState(() => _busy = null);
      await refresh();
    }
  }

  Future<void> save([LogFile? file]) async {
    final f = file ?? _selected;
    if (f == null) return;
    final format = await askFormat(context, 'Save ${f.stem} to Downloads as');
    if (format == null) return;
    await _work('Saving', (api) async {
      final stats = await widget.dumps.save(api, f, format);
      return 'Saved ${DumpService.dumpName(f, format)} to Downloads · '
          '${stats.frames} frames, ${stats.recognized} recognized';
    });
  }

  Future<void> share([LogFile? file]) async {
    final f = file ?? _selected;
    if (f == null) return;
    final format = await askFormat(context, 'Send ${f.stem} as');
    if (format == null) return;
    await _work('Preparing', (api) async {
      await widget.dumps.share(api, f, format);
      return null;
    });
  }

  Future<void> _delete() async {
    final f = _selected;
    if (f == null) return;
    final sure = await showDialog<bool>(
      context: context,
      builder: (context) => AlertDialog(
        title: const Text('Delete this drive?'),
        content: Text(
            '${f.name} is erased on the logger, and its CSV/JSON dumps in the '
            "phone's Downloads too. This cannot be undone."),
        actions: [
          TextButton(
              onPressed: () => Navigator.pop(context, false),
              child: const Text('Cancel')),
          FilledButton(
              style: FilledButton.styleFrom(backgroundColor: Palette.alarm),
              onPressed: () => Navigator.pop(context, true),
              child: const Text('Delete')),
        ],
      ),
    );
    if (sure != true) return;
    await _work('Deleting', (api) async {
      await widget.dumps.delete(api, f);
      setState(() => _selected = null);
      return 'Deleted ${f.name}';
    });
  }

  /// Plays the chosen recording back onto the replay ports of the mode, or
  /// tells which modes have replay ports.
  Future<void> _replay() async {
    final f = _selected;
    final status = widget.link.status;
    if (f == null) return;
    if (status == null) {
      showMessage(context, 'Not connected to the logger', error: true);
      return;
    }
    final ports = status.currentMode?.replay ?? const <String>[];
    if (ports.isEmpty) {
      final withReplay = status.modes.where((m) => m.replay.isNotEmpty);
      await showDialog<void>(
        context: context,
        builder: (context) => AlertDialog(
          title: const Text('No replay in this mode'),
          content: Text(
            withReplay.isEmpty
                ? 'Mode ${status.mode} has no replay ports, and no mode of '
                    'this logger plays recordings back.'
                : 'Mode ${status.mode} has no replay ports. Switch on the '
                    'Service page to a mode with replay:\n\n'
                    '${withReplay.map((m) => '${m.name}: ${describeMode(m)}').join('\n')}',
            style: const TextStyle(fontSize: 17),
          ),
          actions: [
            FilledButton(
                onPressed: () => Navigator.pop(context),
                child: const Text('Close')),
          ],
        ),
      );
      return;
    }
    final choice = await showDialog<ReplayChoice>(
      context: context,
      builder: (_) => ReplayDialog(
          file: f,
          ports: ports,
          interfaces: recordedInterfaces(status),
          options: widget.replay),
    );
    if (choice == null) return;
    await _work('Starting replay', (api) async {
      await api.startReplay(f.name,
          loop: choice.loop, speed: choice.speed, map: choice.map);
      return 'Replay of ${f.stem} started';
    });
  }

  Future<void> _stopReplay() async {
    final api = _api;
    if (api == null) return;
    try {
      await api.stopReplay();
      if (mounted) showMessage(context, 'Replay stopped');
    } on ApiException catch (e) {
      if (mounted) showMessage(context, e.message, error: true);
    } catch (_) {
      if (mounted) {
        showMessage(context, 'The logger did not answer', error: true);
      }
    }
  }

  void _view() {
    final f = _selected;
    final api = _api;
    if (f == null || api == null) return;
    Navigator.push(
        context,
        MaterialPageRoute(
            builder: (_) => FileViewer(
                file: f, api: api, dumps: widget.dumps, db: widget.db)));
  }

  @override
  Widget build(BuildContext context) {
    final f = _selected;
    return RefreshIndicator(
      onRefresh: refresh,
      child: ListView(
        padding: const EdgeInsets.fromLTRB(16, 8, 16, 24),
        children: [
          Panel(
            title: 'Saved drives on the logger',
            trailing: IconButton(
                tooltip: 'Refresh',
                icon: const Icon(Icons.refresh, size: 28),
                onPressed: refresh),
            children: [
              if (_error != null)
                Text(_error!, style: const TextStyle(color: Palette.alarm))
              else if (_files.isEmpty)
                const Text(
                    'No closed files yet: the file being written appears after rotation '
                    'or after the recording is stopped.',
                    style: TextStyle(color: Palette.text2))
              else ...[
                DropdownButtonFormField<String>(
                  initialValue: f?.name,
                  isExpanded: true,
                  decoration: const InputDecoration(labelText: 'Drive'),
                  items: [
                    for (final file in _files)
                      DropdownMenuItem(
                        value: file.name,
                        child: Text(
                            '${dateTime(DateTime.fromMillisecondsSinceEpoch(file.startMs))} · ${bytes(file.size)}',
                            style: const TextStyle(fontSize: 17)),
                      ),
                  ],
                  onChanged: (name) =>
                      _select(_files.firstWhere((x) => x.name == name)),
                ),
                if (f != null) ...[
                  const SizedBox(height: 10),
                  Text(f.name,
                      style:
                          const TextStyle(fontSize: 15, color: Palette.text3)),
                  Text(
                    _saved.isEmpty
                        ? 'Not saved on the phone'
                        : 'In Downloads: ${_saved.map((s) => s.label).join(', ')}',
                    style: const TextStyle(fontSize: 15, color: Palette.text2),
                  ),
                  const SizedBox(height: 14),
                  Wrap(
                      alignment: WrapAlignment.spaceAround,
                      spacing: 8,
                      runSpacing: 8,
                      children: [
                        _action(Icons.visibility_outlined, 'View', _view),
                        _action(Icons.download_outlined, 'Save', save),
                        _action(Icons.send_outlined, 'Send', share),
                        _action(Icons.replay, 'Replay', _replay),
                        _action(Icons.delete_outline, 'Delete', _delete,
                            color: Palette.alarm),
                      ]),
                ],
                if (_busy != null) ...[
                  const SizedBox(height: 12),
                  Row(children: [
                    const SizedBox.square(
                        dimension: 22,
                        child: CircularProgressIndicator(strokeWidth: 2.5)),
                    const SizedBox(width: 12),
                    Text('$_busy…',
                        style: const TextStyle(color: Palette.text2)),
                  ]),
                ],
              ],
            ],
          ),
          ListenableBuilder(
            listenable: widget.link,
            builder: (context, _) {
              final replay = widget.link.status?.replay;
              return replay == null
                  ? const SizedBox.shrink()
                  : ReplayPanel(replay: replay, onStop: _stopReplay);
            },
          ),
          ListenableBuilder(
            listenable: widget.link,
            builder: (context, _) => LiveStreamPanel(
                stream: widget.stream,
                db: widget.db,
                stopped: widget.link.status?.state == 'stopped',
                off: widget.link.status?.off ?? false),
          ),
        ],
      ),
    );
  }

  Widget _action(IconData icon, String label, VoidCallback onPressed,
          {Color? color}) =>
      Column(
        mainAxisSize: MainAxisSize.min,
        children: [
          IconButton.filledTonal(
            tooltip: label,
            iconSize: 30,
            style: IconButton.styleFrom(
                minimumSize: const Size(62, 62),
                backgroundColor: Palette.paleFill,
                foregroundColor: color ?? Palette.blue),
            onPressed: _busy == null ? onPressed : null,
            icon: Icon(icon),
          ),
          const SizedBox(height: 4),
          Text(label,
              style: const TextStyle(fontSize: 15, color: Palette.text2)),
        ],
      );
}

/// What the replay dialog asked for; [map] null: the default mapping.
typedef ReplayChoice = ({bool loop, double speed, List<ReplayMapping>? map});

/// "2×", "0.5×".
String speedLabel(double speed) =>
    '${speed == speed.roundToDouble() ? speed.toInt() : speed}×';

/// Loop, speed and the mapping of a replay. Pops a [ReplayChoice].
class ReplayDialog extends StatefulWidget {
  const ReplayDialog(
      {super.key,
      required this.file,
      required this.ports,
      required this.interfaces,
      required this.options});

  final LogFile file;
  final List<String> ports; // the replay ports of the mode
  final List<String> interfaces; // that a recording may carry
  final ReplayOptions options;

  @override
  State<ReplayDialog> createState() => _ReplayDialogState();
}

class _ReplayDialogState extends State<ReplayDialog> {
  bool _loop = false;
  late double _speed = widget.options.defaultSpeed;
  bool _defaultMap = true;
  // For each replay port, the recorded interface sent on it; null: none.
  late final List<String?> _from = [
    for (var i = 0; i < widget.ports.length; i++)
      i < widget.interfaces.length ? widget.interfaces[i] : null,
  ];

  List<ReplayMapping>? get _map => _defaultMap
      ? null
      : [
          for (var i = 0; i < widget.ports.length; i++)
            if (_from[i] != null)
              ReplayMapping(from: _from[i]!, to: widget.ports[i]),
        ];

  @override
  Widget build(BuildContext context) {
    final map = _map;
    final canStart = map == null || map.isNotEmpty;
    return AlertDialog(
      title: Text('Replay ${widget.file.stem}'),
      content: SingleChildScrollView(
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            Container(
              padding: const EdgeInsets.all(12),
              decoration: BoxDecoration(
                  color: Palette.alarm.withValues(alpha: 0.1),
                  borderRadius: BorderRadius.circular(12)),
              child: const Row(children: [
                Icon(Icons.warning_amber_rounded, color: Palette.alarm),
                SizedBox(width: 10),
                Expanded(
                  child: Text(
                      'Replay is a bench tool: it transmits the recording onto '
                      'the bus. Never use it on a vehicle bus.',
                      style: TextStyle(fontSize: 15, color: Palette.alarm)),
                ),
              ]),
            ),
            const SizedBox(height: 8),
            SwitchListTile(
              contentPadding: EdgeInsets.zero,
              title: const Text('Loop'),
              subtitle: const Text('Start over at the end of the file'),
              value: _loop,
              onChanged: (v) => setState(() => _loop = v),
            ),
            const Text('Speed',
                style: TextStyle(fontSize: 16, color: Palette.text2)),
            const SizedBox(height: 6),
            Wrap(spacing: 8, runSpacing: 8, children: [
              for (final speed in widget.options.speeds)
                ChoiceChip(
                  label: Text(speedLabel(speed)),
                  selected: speed == _speed,
                  onSelected: (_) => setState(() => _speed = speed),
                ),
            ]),
            const SizedBox(height: 8),
            SwitchListTile(
              contentPadding: EdgeInsets.zero,
              title: const Text('Default mapping'),
              subtitle: Text('The recorded interfaces, in their order, onto '
                  '${widget.ports.join(', ')}'),
              value: _defaultMap,
              onChanged: (v) => setState(() => _defaultMap = v),
            ),
            if (!_defaultMap)
              for (var i = 0; i < widget.ports.length; i++)
                Padding(
                  padding: const EdgeInsets.only(top: 8),
                  child: DropdownButtonFormField<String?>(
                    initialValue: _from[i],
                    isExpanded: true,
                    decoration: InputDecoration(
                        labelText:
                            'Onto ${widget.ports[i]}: frames recorded on'),
                    items: [
                      const DropdownMenuItem<String?>(
                          value: null, child: Text('nothing')),
                      for (final name in widget.interfaces)
                        DropdownMenuItem<String?>(
                            value: name, child: Text(name)),
                    ],
                    onChanged: (name) => setState(() => _from[i] = name),
                  ),
                ),
            if (!canStart)
              const Padding(
                padding: EdgeInsets.only(top: 8),
                child: Text('Map at least one interface',
                    style: TextStyle(color: Palette.alarm)),
              ),
          ],
        ),
      ),
      actions: [
        TextButton(
            onPressed: () => Navigator.pop(context),
            child: const Text('Cancel')),
        FilledButton(
          onPressed: canStart
              ? () => Navigator.pop<ReplayChoice>(
                  context, (loop: _loop, speed: _speed, map: map))
              : null,
          child: const Text('Start replay'),
        ),
      ],
    );
  }
}

/// The replay of the mode: its progress and a stop.
class ReplayPanel extends StatelessWidget {
  const ReplayPanel({super.key, required this.replay, required this.onStop});

  final ReplayStatus replay;
  final VoidCallback onStop;

  @override
  Widget build(BuildContext context) {
    final r = replay;
    final color = switch (r.state) {
      'playing' => Palette.blue,
      'failed' => Palette.alarm,
      _ => Palette.text2,
    };
    return Panel(
      title: 'Replay',
      trailing: Text(r.state,
          style: TextStyle(
              fontSize: 17, fontWeight: FontWeight.w600, color: color)),
      children: [
        Text(r.file,
            style: const TextStyle(fontSize: 17, fontWeight: FontWeight.w600)),
        Text(
            '${speedLabel(r.speed)}${r.loop ? ' · loop' : ''}'
            '${r.map.isEmpty ? '' : ' · ${r.map.map((m) => '${m.from} → ${m.to}').join(', ')}'}',
            style: const TextStyle(fontSize: 15, color: Palette.text3)),
        const SizedBox(height: 10),
        MeterBar(
          label: r.loop ? 'Pass ${r.loops + 1}' : 'Progress',
          fraction: r.progress,
          text: '${(r.progress * 100).toStringAsFixed(0)} %',
        ),
        Text(
            'Loops done ${r.loops} · sent ${count(r.framesSent)} · '
            'failed ${count(r.framesFailed)} · skipped ${count(r.framesSkipped)}',
            style: const TextStyle(fontSize: 15, color: Palette.text2)),
        if (r.error != null)
          Text(r.error!, style: const TextStyle(color: Palette.alarm)),
        const SizedBox(height: 12),
        FilledButton.icon(
          style: FilledButton.styleFrom(backgroundColor: Palette.alarm),
          icon: const Icon(Icons.stop_rounded),
          label: const Text('Stop replay'),
          onPressed: r.playing ? onStop : null,
        ),
      ],
    );
  }
}

/// The live stream of frames: PGN, SPN, SA columns, newest on top.
class LiveStreamPanel extends StatelessWidget {
  const LiveStreamPanel(
      {super.key,
      required this.stream,
      required this.db,
      this.stopped = false,
      this.off = false});

  final LiveStream stream;
  final J1939Database db;
  final bool stopped; // reading stopped: the logger sends no frames
  final bool off; // the mode records nothing: no frames come

  @override
  Widget build(BuildContext context) => ListenableBuilder(
        listenable: stream,
        builder: (context, _) {
          final rows = stream.rows;
          return Panel(
            title: 'Live stream',
            trailing: Row(mainAxisSize: MainAxisSize.min, children: [
              IconButton(
                  tooltip: stream.paused ? 'Resume' : 'Pause',
                  iconSize: 28,
                  icon: Icon(stream.paused
                      ? Icons.play_arrow_rounded
                      : Icons.pause_rounded),
                  onPressed: stream.togglePause),
              IconButton(
                  tooltip: 'Clear',
                  iconSize: 28,
                  icon: const Icon(Icons.clear_all),
                  onPressed: stream.clear),
            ]),
            children: [
              Text(
                '${stream.received} received · ${stream.recognized} recognized'
                '${stream.dropped > 0 ? ' · ${stream.dropped} skipped (too fast to show)' : ''}',
                style: const TextStyle(fontSize: 15, color: Palette.text3),
              ),
              if (off)
                const Text('Recording off in this mode: no frames',
                    style: TextStyle(fontSize: 15, color: Palette.warning))
              else if (stopped && rows.isNotEmpty)
                const Text('Reading stopped: no new frames',
                    style: TextStyle(fontSize: 15, color: Palette.warning)),
              if (stream.error != null)
                Text(stream.error!,
                    style: const TextStyle(fontSize: 15, color: Palette.alarm)),
              const SizedBox(height: 8),
              const _StreamRow(pgn: 'PGN', spn: 'SPN', sa: 'SA', header: true),
              const Divider(height: 1, color: Palette.line),
              SizedBox(
                height: 360,
                child: rows.isEmpty
                    ? Center(
                        child: Text(
                            off
                                ? 'Recording off in this mode'
                                : stopped
                                    ? 'Reading stopped — press Start to see frames'
                                    : 'Waiting for frames…',
                            style: const TextStyle(color: Palette.text3)))
                    : ListView.builder(
                        itemCount: rows.length,
                        itemBuilder: (context, i) => _frameRow(rows[i]),
                      ),
              ),
            ],
          );
        },
      );

  Widget _frameRow(CanFrame f) {
    final def = db.pgn(f.pgn);
    final spns = db.decode(f.pgn, f.data);
    return _StreamRow(
      pgn: f.extended
          ? '${f.pgn}${def == null ? '' : '\n${def.name}'}'
          : f.idHex,
      spn: spns.isEmpty
          ? f.dataHex
          : spns.map((v) => '${v.def.spn} ${v.def.name}: ${v.text}').join('\n'),
      sa: f.extended
          ? '0x${f.sourceAddress.toRadixString(16).toUpperCase().padLeft(2, '0')}'
          : '—',
      recognized: def != null,
    );
  }
}

class _StreamRow extends StatelessWidget {
  const _StreamRow(
      {required this.pgn,
      required this.spn,
      required this.sa,
      this.header = false,
      this.recognized = true});

  final String pgn;
  final String spn;
  final String sa;
  final bool header;
  final bool recognized;

  @override
  Widget build(BuildContext context) {
    final style = TextStyle(
      fontSize: header ? 15 : 15,
      fontWeight: header ? FontWeight.w700 : FontWeight.w400,
      color: header
          ? Palette.blue
          : recognized
              ? Palette.text
              : Palette.text3,
      fontFeatures: const [FontFeature.tabularFigures()],
    );
    return Padding(
      padding: const EdgeInsets.symmetric(vertical: 5),
      child: Row(crossAxisAlignment: CrossAxisAlignment.start, children: [
        SizedBox(width: 78, child: Text(pgn, style: style)),
        Expanded(child: Text(spn, style: style)),
        SizedBox(
            width: 50,
            child: Text(sa, style: style, textAlign: TextAlign.right)),
      ]),
    );
  }
}

/// The records of a raw file, read from the logger page by page.
class FileViewer extends StatefulWidget {
  const FileViewer(
      {super.key,
      required this.file,
      required this.api,
      required this.dumps,
      required this.db});

  final LogFile file;
  final LoggerApi api;
  final DumpService dumps;
  final J1939Database db;

  @override
  State<FileViewer> createState() => _FileViewerState();
}

class _FileViewerState extends State<FileViewer> {
  static const _pageBytes = 128 * 1024;

  final _records = <Object>[];
  int _next = 0;
  bool _end = false;
  bool _loading = false;
  String? _error;

  @override
  void initState() {
    super.initState();
    _more();
  }

  Future<void> _more() async {
    if (_loading || _end) return;
    setState(() => _loading = true);
    try {
      final page =
          await widget.dumps.page(widget.api, widget.file, _next, _pageBytes);
      setState(() {
        _records.addAll(page.records);
        _next = page.next;
        _end = page.end;
        _error = null;
      });
    } on ApiException catch (e) {
      setState(() => _error = e.message);
    } catch (_) {
      setState(() => _error = 'The logger did not answer');
    } finally {
      if (mounted) setState(() => _loading = false);
    }
  }

  @override
  Widget build(BuildContext context) => Scaffold(
        appBar: AppBar(
          title: Text(widget.file.stem, style: const TextStyle(fontSize: 20)),
        ),
        body: NotificationListener<ScrollNotification>(
          onNotification: (n) {
            if (n.metrics.pixels > n.metrics.maxScrollExtent - 600) _more();
            return false;
          },
          child: ListView.separated(
            padding: const EdgeInsets.all(12),
            itemCount: _records.length + 1,
            separatorBuilder: (_, __) =>
                const Divider(height: 1, color: Palette.paleFill),
            itemBuilder: (context, i) {
              if (i == _records.length) {
                return Padding(
                  padding: const EdgeInsets.all(20),
                  child: Center(
                    child: _error != null
                        ? Text(_error!,
                            style: const TextStyle(color: Palette.alarm))
                        : _end
                            ? Text('${_records.length} records — end of file',
                                style: const TextStyle(color: Palette.text3))
                            : const CircularProgressIndicator(),
                  ),
                );
              }
              return _record(_records[i]);
            },
          ),
        ),
      );

  Widget _record(Object r) {
    if (r is Marker) {
      return Padding(
        padding: const EdgeInsets.symmetric(vertical: 6),
        child: Text(
            '${clockTime(DateTime.fromMicrosecondsSinceEpoch(r.timeUs))}  ● ${r.text}',
            style: const TextStyle(
                fontSize: 15,
                color: Palette.blue,
                fontStyle: FontStyle.italic)),
      );
    }
    final f = r as CanFrame;
    final def = widget.db.pgn(f.pgn);
    final spns = widget.db.decode(f.pgn, f.data);
    return Padding(
      padding: const EdgeInsets.symmetric(vertical: 6),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Text(
          '${clockTime(f.time)}.${(f.timeUs % 1000000 ~/ 1000).toString().padLeft(3, '0')}  '
          '${f.idHex}  ${f.extended ? 'PGN ${f.pgn}${def == null ? '' : ' ${def.name}'}  SA 0x${f.sourceAddress.toRadixString(16).toUpperCase().padLeft(2, '0')}' : ''}',
          style: const TextStyle(
              fontSize: 15,
              fontWeight: FontWeight.w600,
              fontFeatures: [FontFeature.tabularFigures()]),
        ),
        Text(f.dataHex,
            style: const TextStyle(
                fontSize: 15,
                color: Palette.text2,
                fontFeatures: [FontFeature.tabularFigures()])),
        for (final v in spns)
          Text('${v.def.spn} ${v.def.name}: ${v.text}',
              style: const TextStyle(fontSize: 15, color: Palette.text2)),
      ]),
    );
  }
}
