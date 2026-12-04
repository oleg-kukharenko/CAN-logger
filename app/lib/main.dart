import 'package:material_ui/material_ui.dart';
import 'package:flutter/services.dart';

import 'api/logger_api.dart';
import 'api/status.dart';
import 'app_defaults.dart';
import 'bench_commands.dart';
import 'export/dump_service.dart';
import 'format.dart';
import 'j1939/database.dart';
import 'link.dart';
import 'live_stream.dart';
import 'pages/dashboard_page.dart';
import 'pages/files_page.dart';
import 'pages/service_page.dart';
import 'ui/logo.dart';
import 'ui/theme.dart';
import 'ui/widgets.dart';
import 'user_settings.dart';

const appVersion = '0.2.0';

Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  SystemChrome.setSystemUIOverlayStyle(const SystemUiOverlayStyle(
    statusBarColor: Colors.transparent,
    statusBarIconBrightness: Brightness.dark,
    systemNavigationBarColor: Palette.tile,
    systemNavigationBarIconBrightness: Brightness.dark,
  ));
  final defaults = await AppDefaults.load(rootBundle);
  final db =
      J1939Database.parse(await rootBundle.loadString(J1939Database.assetPath));
  final bench = await BenchCommands.load(rootBundle);
  final settings =
      await UserSettings.load(defaultAddress: defaults.accessPointAddress);
  final link = LinkController(
    addresses: () => defaults.addresses(settings.loggerAddress),
    connect: (host) => LoggerApi(
      host: host,
      port: defaults.port,
      token: settings.token,
      timeout: defaults.requestTimeout,
    ),
    pollPeriod: defaults.pollPeriod,
    staleAfter: defaults.staleAfter,
    lostAfter: defaults.lostAfter,
    rediscoverPeriod: defaults.rediscoverPeriod,
  )..start();
  runApp(OculusApp(
    link: link,
    settings: settings,
    db: db,
    bench: bench,
    stream: LiveStream(db: db, period: defaults.streamPeriod),
    defaults: defaults,
  ));
}

class OculusApp extends StatelessWidget {
  const OculusApp(
      {super.key,
      required this.link,
      required this.settings,
      required this.db,
      required this.bench,
      required this.stream,
      required this.defaults});

  final LinkController link;
  final UserSettings settings;
  final J1939Database db;
  final BenchCommands bench;
  final LiveStream stream;
  final AppDefaults defaults;

  @override
  Widget build(BuildContext context) => MaterialApp(
        title: 'OCULUS',
        debugShowCheckedModeBanner: false,
        theme: oculusTheme(),
        home: HomeScreen(
            link: link,
            settings: settings,
            db: db,
            bench: bench,
            stream: stream,
            defaults: defaults),
      );
}

class HomeScreen extends StatefulWidget {
  const HomeScreen(
      {super.key,
      required this.link,
      required this.settings,
      required this.db,
      required this.bench,
      required this.stream,
      required this.defaults});

  final LinkController link;
  final UserSettings settings;
  final J1939Database db;
  final BenchCommands bench;
  final LiveStream stream;
  final AppDefaults defaults;

  @override
  State<HomeScreen> createState() => _HomeScreenState();
}

class _HomeScreenState extends State<HomeScreen> {
  static const _pages = [
    (icon: Icons.speed, label: 'Dashboard'),
    (icon: Icons.folder_open, label: 'Files & stream'),
    (icon: Icons.build_outlined, label: 'Service'),
  ];

  int _index = 0;
  late final _dumps = DumpService(db: widget.db);
  bool _working = false;

  LoggerApi? get _api => widget.link.api;

  Future<void> _toggleRecording() async {
    final api = _api;
    final status = widget.link.status;
    if (api == null || status == null) return _notConnected();
    try {
      final state = await api.record(start: status.state == 'stopped');
      if (mounted) {
        showMessage(context,
            state == 'stopped' ? 'Reading stopped' : 'Reading started');
      }
    } on ApiException catch (e) {
      if (mounted) showMessage(context, e.message, error: true);
    } catch (_) {
      if (mounted) {
        showMessage(context, 'The logger did not answer', error: true);
      }
    }
  }

  void _notConnected() =>
      showMessage(context, 'Not connected to the logger', error: true);

  /// The header's Save and Send: choose a drive, then the format.
  Future<void> _dump({required bool share}) async {
    final api = _api;
    if (api == null) return _notConnected();
    List<LogFile> files;
    try {
      files = (await api.files()).where((f) => !f.open).toList();
    } catch (_) {
      if (mounted) {
        showMessage(context, 'The logger did not answer', error: true);
      }
      return;
    }
    if (!mounted) return;
    if (files.isEmpty) {
      showMessage(context, 'No closed files on the logger yet');
      return;
    }
    final file = await showDialog<LogFile>(
      context: context,
      builder: (context) => SimpleDialog(
        title: Text(share ? 'Send which drive?' : 'Save which drive?'),
        children: [
          for (final f in files)
            SimpleDialogOption(
              padding: const EdgeInsets.symmetric(horizontal: 24, vertical: 12),
              onPressed: () => Navigator.pop(context, f),
              child: Text(
                  '${dateTime(DateTime.fromMillisecondsSinceEpoch(f.startMs))} · ${bytes(f.size)}',
                  style: const TextStyle(fontSize: 18)),
            ),
        ],
      ),
    );
    if (file == null || !mounted) return;
    final format =
        await askFormat(context, share ? 'Send as' : 'Save to Downloads as');
    if (format == null || !mounted) return;
    setState(() => _working = true);
    try {
      if (share) {
        await _dumps.share(api, file, format);
      } else {
        final stats = await _dumps.save(api, file, format);
        if (mounted) {
          showMessage(context,
              'Saved ${DumpService.dumpName(file, format)} · ${stats.frames} frames');
        }
      }
    } catch (e) {
      if (mounted) {
        showMessage(context, '${share ? 'Sending' : 'Saving'} failed: $e',
            error: true);
      }
    } finally {
      if (mounted) setState(() => _working = false);
    }
  }

  void _info() =>
      showDialog<void>(context: context, builder: (_) => const _GuideDialog());

  Widget _body() => switch (_index) {
        0 => DashboardPage(
            link: widget.link,
            requestDestination: () => widget.settings.requestDestination),
        1 => FilesPage(
            link: widget.link,
            dumps: _dumps,
            stream: widget.stream,
            db: widget.db,
            replay: widget.defaults.replay),
        _ => ServicePage(
            link: widget.link,
            settings: widget.settings,
            bench: widget.bench,
            accessPointAddress: widget.defaults.accessPointAddress,
            appVersion: appVersion),
      };

  @override
  Widget build(BuildContext context) => Scaffold(
        appBar: AppBar(
          toolbarHeight: 72,
          titleSpacing: 16,
          // The name gives way to the buttons on a narrow screen or with large text.
          title: const Row(children: [
            OculusLogo(size: 40),
            SizedBox(width: 10),
            Flexible(
              child: FittedBox(
                fit: BoxFit.scaleDown,
                alignment: Alignment.centerLeft,
                child: Text('OCULUS',
                    style: TextStyle(
                        fontSize: 28,
                        fontWeight: FontWeight.w800,
                        letterSpacing: 2.2,
                        color: Palette.brand)),
              ),
            ),
          ]),
          actions: [
            ListenableBuilder(
              listenable: widget.link,
              builder: (context, _) {
                final status = widget.link.status;
                final stopped = status?.state == 'stopped';
                // A mode without recording ports has nothing to start.
                if (status != null && status.off) {
                  return const IconButton(
                    tooltip: 'Recording off in this mode',
                    iconSize: 32,
                    icon: Icon(Icons.stop_circle),
                    onPressed: null,
                  );
                }
                return IconButton(
                  tooltip: stopped ? 'Start reading' : 'Stop reading',
                  iconSize: 32,
                  color: stopped ? Palette.blue : Palette.alarm,
                  icon: Icon(
                      stopped ? Icons.play_circle_fill : Icons.stop_circle),
                  onPressed: _toggleRecording,
                );
              },
            ),
            IconButton(
                tooltip: 'Save dump (CSV / JSON)',
                iconSize: 30,
                icon: _working
                    ? const SizedBox.square(
                        dimension: 24,
                        child: CircularProgressIndicator(strokeWidth: 2.5))
                    : const Icon(Icons.download_rounded),
                onPressed: _working ? null : () => _dump(share: false)),
            IconButton(
                tooltip: 'Send',
                iconSize: 30,
                icon: const Icon(Icons.share_rounded),
                onPressed: _working ? null : () => _dump(share: true)),
            IconButton(
                tooltip: 'Info',
                iconSize: 30,
                icon: const Icon(Icons.info_outline_rounded),
                onPressed: _info),
            const SizedBox(width: 4),
          ],
          bottom: const PreferredSize(
            preferredSize: Size.fromHeight(1),
            child: Divider(height: 1, color: Palette.line),
          ),
        ),
        body: _body(),
        bottomNavigationBar: NavigationBar(
          height: 76,
          selectedIndex: _index,
          onDestinationSelected: (index) => setState(() => _index = index),
          destinations: [
            for (final p in _pages)
              NavigationDestination(icon: Icon(p.icon), label: p.label),
          ],
        ),
      );
}

class _GuideDialog extends StatelessWidget {
  const _GuideDialog();

  static const _sections = [
    (
      'Connect',
      'OCULUS finds the logger by itself: the logger address set on the Service page, '
          "then the logger's own access point. Enter the logger token once on the Service page."
    ),
    (
      'Dashboard',
      'The coloured dot is the health of the system: blue — recording, amber — attention, '
          'terracotta — a fault. One card per recorded bus: its traffic, its state, and its '
          'bitrate (fixed, or Auto). Stop / start reading packets (both the recording and the '
          'frames to the phone), and request the VIN and engine hours from the ECU. In a mode '
          'without recording the dashboard shows what runs instead (generators, replay).'
    ),
    (
      'Files & stream',
      'Raw files of past drives stay on the logger. View reads them page by page; Save writes '
          'a CSV or JSON dump to Downloads; Send shares the dump to Telegram, WhatsApp, mail…; '
          'Delete erases the raw file on the logger and its dumps on the phone. Replay plays a '
          'recording back onto the bus ports of a mode with replay (a bench tool: never on a '
          'vehicle bus). The live stream shows frames as they come: PGN, decoded SPNs, source '
          'address.'
    ),
    (
      'Service',
      'Self-test runs a check of the logger and reports each part. Here also the logger mode '
          '(what records, requests, generates or replays on which port), the commands to the '
          'generators (while they run), the token, the logger address and where requests go.'
    ),
    (
      'Header',
      'Start / stop reading, save a dump, send a dump, and this guide — from any page.'
    ),
  ];

  @override
  Widget build(BuildContext context) => AlertDialog(
        title: const Row(children: [
          OculusLogo(size: 36),
          SizedBox(width: 12),
          Flexible(child: Text('Quick guide')),
        ]),
        content: SingleChildScrollView(
          child:
              Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
            for (final (title, text) in _sections) ...[
              Text(title, style: Theme.of(context).textTheme.titleMedium),
              const SizedBox(height: 4),
              Text(text, style: const TextStyle(fontSize: 17, height: 1.4)),
              const SizedBox(height: 14),
            ],
          ]),
        ),
        actions: [
          TextButton(
            onPressed: () {
              Navigator.pop(context);
              showLicensePage(
                  context: context,
                  applicationName: 'OCULUS',
                  applicationVersion: appVersion);
            },
            child: const Text('Licenses'),
          ),
          FilledButton(
              onPressed: () => Navigator.pop(context),
              child: const Text('Close')),
        ],
      );
}
