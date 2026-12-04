import 'dart:io';

import 'package:canlog_app/api/logger_api.dart';
import 'package:canlog_app/app_defaults.dart';
import 'package:canlog_app/bench_commands.dart';
import 'package:canlog_app/j1939/database.dart';
import 'package:canlog_app/link.dart';
import 'package:canlog_app/live_stream.dart';
import 'package:canlog_app/main.dart';
import 'package:canlog_app/user_settings.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'fake_logger.dart';

/// The whole application on a phone-sized screen, talking to a stand-in
/// logger on 127.0.0.1.
class AppHarness {
  AppHarness._(this.tester, this.logger, this.link, this.stream);

  final WidgetTester tester;
  final FakeLogger logger;
  final LinkController link;
  final LiveStream stream;

  /// Starts the fake logger with [status], connects and shows the app.
  static Future<AppHarness> start(WidgetTester tester,
      {Map<String, Object?>? status, List<Object?>? files}) async {
    // Widget tests answer every HTTP request with 400; these talk to a
    // real (stand-in) logger.
    HttpOverrides.global = null;
    tester.view.physicalSize = const Size(1080, 2400);
    tester.view.devicePixelRatio = 2.6;
    addTearDown(tester.view.reset);
    // The phone's Downloads (a platform channel): empty.
    tester.binding.defaultBinaryMessenger.setMockMethodCallHandler(
        const MethodChannel('oculus/downloads'),
        (call) async => call.method == 'list' ? <String>[] : null);
    SharedPreferences.setMockInitialValues(
        {'flutter.token': 'secret', 'token': 'secret'});
    final logger = (await tester.runAsync(FakeLogger.start))!;
    if (status != null) logger.status = status;
    if (files != null) logger.files = files;
    final defaults =
        AppDefaults.parse(File(AppDefaults.assetPath).readAsStringSync());
    final settings = (await tester.runAsync(
        () => UserSettings.load(defaultAddress: defaults.accessPointAddress)))!;
    final db =
        J1939Database.parse(File('assets/j1939.yaml').readAsStringSync());
    final link = LinkController(
      addresses: () => ['logger'],
      connect: (_) => LoggerApi(
          host: '127.0.0.1',
          port: logger.port,
          token: 'secret',
          // Long: the fake clock of the test runs ahead of the real one
          // while frames are pumped.
          timeout: const Duration(minutes: 5)),
      pollPeriod: const Duration(seconds: 1),
      staleAfter: const Duration(seconds: 3),
      lostAfter: const Duration(seconds: 10),
      rediscoverPeriod: const Duration(seconds: 5),
    );
    await tester.runAsync(link.tick);
    final stream = LiveStream(db: db, period: const Duration(seconds: 1));
    final bench =
        BenchCommands.parse(File(BenchCommands.assetPath).readAsStringSync());
    await tester.pumpWidget(OculusApp(
        link: link,
        settings: settings,
        db: db,
        bench: bench,
        stream: stream,
        defaults: defaults));
    return AppHarness._(tester, logger, link, stream);
  }

  /// Polls the logger once more and shows the new status.
  Future<void> poll() async {
    await tester.runAsync(link.tick);
    await tester.pump();
  }

  /// Taps [finder] and lets the HTTP requests it makes reach the logger and
  /// their answers come back. A request may start in the test's fake zone
  /// (after a dialog closes, say): its socket answers come on the real event
  /// loop and its continuations on the next pump, hence the turns.
  Future<void> tapAndWait(Finder finder) async {
    await tester.ensureVisible(finder);
    await tester.pumpAndSettle();
    await tester.tap(finder);
    await settle();
  }

  /// Taps [finder] after scrolling it into view (in a dialog, say); no
  /// request waited for.
  Future<void> tapVisible(Finder finder) async {
    await tester.ensureVisible(finder);
    await tester.pumpAndSettle();
    await tester.tap(finder);
    await tester.pumpAndSettle();
  }

  /// Turns of real time and frames, for HTTP requests under way.
  Future<void> settle() async {
    for (var i = 0; i < 6; i++) {
      await tester.pump();
      await tester.runAsync(
          () => Future<void>.delayed(const Duration(milliseconds: 50)));
    }
    await tester.pumpAndSettle();
  }

  /// Scrolls the page (the outer list; text fields have scrollables too)
  /// until [finder] shows.
  Future<void> scrollTo(Finder finder, {double delta = 300}) =>
      tester.scrollUntilVisible(finder, delta,
          scrollable: find.byType(Scrollable).first);

  Future<void> page(String label) async {
    await tester.tap(find.widgetWithText(NavigationDestination, label));
    await tester.pumpAndSettle();
  }

  /// The requests the logger got, without the polls.
  List<String> get commands =>
      logger.requests.where((r) => !r.startsWith('GET /status')).toList();

  Future<void> stop() async {
    // The pages first: the Files page stops the live stream it runs.
    await tester.pumpWidget(const SizedBox.shrink());
    link.dispose();
    stream.dispose();
    await tester.runAsync(logger.stop);
  }
}
