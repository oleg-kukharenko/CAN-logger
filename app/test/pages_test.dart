import 'package:canlog_app/api/status.dart';
import 'package:canlog_app/modes.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';

import 'support/app_harness.dart';
import 'support/fake_logger.dart';

const _file = '20261204T101500Z_12_1.dump.zst';

Map<String, Object?> _fileJson() => {
      'name': _file,
      'size': 1048576,
      'start_ms': 1796378100000,
      'end_ms': 1796378400000,
      'compressed': true,
      'sha256': null,
      'open': false,
    };

/// A status in mode "replay": records one port, replays on another.
Map<String, Object?> _replayModeStatus() => statusJson()
  ..['mode'] = 'replay'
  ..['generators'] = <Object?>[]
  ..['scenario'] = null;

void main() {
  group('mode descriptions', () {
    final status = LoggerStatus.fromJson(statusJson());

    test('one line from the roles of each mode', () {
      expect(status.modes.map(describeMode), [
        'records hat0 · requests via modb',
        'records hat0, hat1 · requests via modb',
        'no recording · generators on buses A, B',
        'records hat0 · requests via modb · generator on bus B',
        'records hat0 · requests via modb · replay on hat1',
        'no recording · replay on hat0, hat1',
      ]);
    });

    test('a mode without recording says what runs', () {
      expect(offSummary(LoggerStatus.fromJson(generatorStatusJson())),
          'Recording off — generators running on buses A, B');
      final replay2 = statusJson()
        ..['mode'] = 'replay-2'
        ..['state'] = 'off'
        ..['buses'] = <Object?>[]
        ..['generators'] = <Object?>[];
      expect(offSummary(LoggerStatus.fromJson(replay2)),
          'Recording off — replay ports hat0, hat1');
    });

    test('the interfaces a recording may carry: every recording port', () {
      expect(recordedInterfaces(status), ['hat0', 'hat1']);
    });
  });

  testWidgets('Service: the modes of the logger, and a switch', (tester) async {
    final app = await AppHarness.start(tester);
    await app.page('Service');
    await app.scrollTo(find.text('Change mode'));
    expect(find.text('Logger mode'), findsOneWidget);
    expect(find.text('records hat0 · requests via modb · generator on bus B'),
        findsOneWidget);
    expect(find.text('Scenario emulator'), findsOneWidget);

    await tester.tap(find.text('Change mode'));
    await tester.pumpAndSettle();
    for (final name in [
      'logger-1',
      'logger-2',
      'generator-2',
      'bench (now)',
      'replay',
      'replay-2'
    ]) {
      expect(find.text(name), findsOneWidget);
    }
    expect(find.text('records hat0, hat1 · requests via modb'), findsOneWidget);
    // A mode without generators: no scenario to choose.
    await tester.tap(find.text('logger-2'));
    await tester.pumpAndSettle();
    expect(find.text('Generator scenario'), findsNothing);
    await app.tapAndWait(find.text('Switch'));
    expect(app.commands, contains('POST /mode {"mode":"logger-2"}'));

    // The logger switches in the background: the page says so.
    await app.poll();
    await app.scrollTo(find.text('Switching…'));
    expect(find.text('Switching…'), findsOneWidget);
    await app.page('Dashboard');
    expect(find.text('Switching mode…'), findsOneWidget);
    await app.stop();
  });

  testWidgets('Service: a scenario is chosen for a mode with generators',
      (tester) async {
    final app = await AppHarness.start(tester);
    await app.page('Service');
    await app.scrollTo(find.text('Change mode'));
    await tester.tap(find.text('Change mode'));
    await tester.pumpAndSettle();
    await tester.tap(find.text('generator-2'));
    await tester.pumpAndSettle();
    expect(find.text('Generator scenario'), findsOneWidget);
    await app.tapVisible(find.text('emulator').last);
    await app.tapVisible(find.text('other').last);
    await app.tapAndWait(find.text('Switch'));
    expect(app.commands,
        contains('POST /mode {"mode":"generator-2","scenario":"other"}'));
    await app.stop();
  });

  testWidgets('Service: with one scenario only, none is asked', (tester) async {
    final app = await AppHarness.start(tester,
        status: statusJson()..['scenarios'] = ['emulator']);
    await app.page('Service');
    await app.scrollTo(find.text('Change mode'));
    await tester.tap(find.text('Change mode'));
    await tester.pumpAndSettle();
    await tester.tap(find.text('generator-2'));
    await tester.pumpAndSettle();
    expect(find.text('Generator scenario'), findsNothing);
    await app.tapAndWait(find.text('Switch'));
    expect(app.commands, contains('POST /mode {"mode":"generator-2"}'));
    await app.stop();
  });

  testWidgets('Dashboard: one card per recording port, bitrate per port',
      (tester) async {
    final app = await AppHarness.start(tester,
        status: statusJson()
          ..['mode'] = 'logger-2'
          ..['generators'] = <Object?>[]
          ..['buses'] = [
            busJson('hat0', framesPerSecond: 612),
            busJson('hat1', framesPerSecond: 77, state: 'bus_silent'),
          ]);
    await app.scrollTo(find.text('Bus hat0'));
    expect(find.text('612'), findsOneWidget);
    await app.scrollTo(find.text('Bus hat1'));
    expect(find.text('77'), findsOneWidget);
    expect(find.text('bus silent'), findsOneWidget);
    expect(find.text('Bitrate of hat1'), findsOneWidget);
    // No generators in this mode: no generator panel.
    expect(find.text('Generators'), findsNothing);

    final fixed = find.descendant(
        of: find.byKey(const ValueKey('bus hat1')),
        matching: find.text('500 kbit/s'));
    await app.scrollTo(fixed);
    await app.tapAndWait(fixed);
    expect(app.commands,
        contains('POST /bitrate {"bitrate":500000,"interface":"hat1"}'));
    await app.stop();
  });

  testWidgets('Dashboard: generator mode, recording off', (tester) async {
    final app = await AppHarness.start(tester, status: generatorStatusJson());
    expect(find.text('Recording off'), findsOneWidget);
    expect(find.textContaining('Not running: bus-gen on hat0'), findsOneWidget);
    expect(find.text('Recording off — generators running on buses A, B'),
        findsOneWidget);
    expect(find.text('bus-gen on hat0 · not running'), findsOneWidget);
    expect(find.text('ecu-sim on moda · running · restarts 2'), findsOneWidget);
    // Nothing to record, nothing to request.
    expect(find.text('Bus traffic'), findsNothing);
    expect(find.textContaining('Bus hat'), findsNothing);
    expect(find.text('Logger control'), findsNothing);
    expect(find.text('Requests to the ECU'), findsNothing);
    expect(find.byTooltip('Recording off in this mode'), findsOneWidget);
    await app
        .scrollTo(find.text('Recording off: this mode has no recording ports'));

    await app.page('Service');
    expect(find.text('Recording off — generators running on buses A, B'),
        findsOneWidget);
    await app.stop();
  });

  testWidgets('Service: with two generators the command names the bus',
      (tester) async {
    final app = await AppHarness.start(tester, status: generatorStatusJson());
    await app.page('Service');
    await app.scrollTo(find.text('Generator commands'));
    expect(find.text('Send to the generator of bus'), findsOneWidget);
    await app.tapAndWait(find.text('Bus B'));
    final mute = find.widgetWithText(OutlinedButton, 'Silent');
    await app.scrollTo(mute);
    await app.tapAndWait(mute);
    final stop = find.widgetWithText(OutlinedButton, 'Stop');
    await app.scrollTo(stop, delta: -300);
    await app.tapAndWait(find.text('Bus A'));
    await app.tapAndWait(stop);
    expect(app.commands.where((c) => c.startsWith('POST /emulator')), [
      'POST /emulator {"target":"ecu","cmd":"mute","bus":"B"}',
      'POST /emulator {"target":"bus","cmd":"engine off","bus":"A"}',
    ]);
    expect(find.textContaining('bus B: mute'), findsOneWidget);
    await app.stop();
  });

  testWidgets('Service: no generator, no generator commands', (tester) async {
    final app = await AppHarness.start(tester,
        status: statusJson()
          ..['mode'] = 'logger-1'
          ..['generators'] = <Object?>[]);
    await app.page('Service');
    await app.scrollTo(find.text('Logger token'));
    expect(find.text('Generator commands'), findsNothing);
    await app.stop();
  });

  testWidgets('Files: replay with the default mapping, progress, stop',
      (tester) async {
    final app = await AppHarness.start(tester,
        status: _replayModeStatus(), files: [_fileJson()]);
    await app.page('Files & stream');
    await app.settle();

    await tester.tap(find.byTooltip('Replay'));
    await tester.pumpAndSettle();
    expect(
        find.textContaining('Never use it on a vehicle bus'), findsOneWidget);
    expect(find.text('Loop'), findsOneWidget);
    for (final speed in ['0.5×', '1×', '2×', '4×']) {
      expect(find.text(speed), findsOneWidget);
    }
    await tester.tap(find.text('Loop'));
    await tester.tap(find.text('2×'));
    await tester.pumpAndSettle();
    await app.tapAndWait(find.text('Start replay'));
    expect(app.commands,
        contains('POST /replay {"file":"$_file","loop":true,"speed":2.0}'));

    // The logger plays it: the page shows the progress, and stops it.
    app.logger.status['replay'] = replayJson();
    await app.poll();
    await app.scrollTo(find.text('Stop replay'));
    expect(find.text('playing'), findsOneWidget);
    expect(find.text('42 %'), findsOneWidget);
    expect(find.text('Loops done 3 · sent 1234 · failed 5 · skipped 6'),
        findsOneWidget);
    expect(find.textContaining('hat0 → hat1'), findsOneWidget);
    await app.tapAndWait(find.text('Stop replay'));
    expect(app.commands, contains('POST /replay/stop {}'));
    await app.poll();
    expect(find.text('stopped'), findsOneWidget);
    await app.stop();
  });

  testWidgets('Files: replay with a chosen mapping', (tester) async {
    final app = await AppHarness.start(tester,
        status: _replayModeStatus(), files: [_fileJson()]);
    await app.page('Files & stream');
    await app.settle();
    await tester.tap(find.byTooltip('Replay'));
    await tester.pumpAndSettle();
    await tester.tap(find.text('Default mapping'));
    await tester.pumpAndSettle();
    expect(find.text('Onto hat1: frames recorded on'), findsOneWidget);
    // By order: the first recorded interface goes to the only replay port.
    await app.tapVisible(find.text('hat0').last);
    await app.tapVisible(find.text('hat1').last);
    await app.tapAndWait(find.text('Start replay'));
    expect(
        app.commands,
        contains('POST /replay {"file":"$_file","loop":false,"speed":1.0,'
            '"map":[{"from":"hat1","to":"hat1"}]}'));
    await app.stop();
  });

  testWidgets('Files: without replay ports the page names the modes to use',
      (tester) async {
    final app = await AppHarness.start(tester, files: [_fileJson()]);
    await app.page('Files & stream');
    await app.settle();
    await tester.tap(find.byTooltip('Replay'));
    await tester.pumpAndSettle();
    expect(find.text('No replay in this mode'), findsOneWidget);
    expect(find.textContaining('replay-2: no recording · replay on hat0, hat1'),
        findsOneWidget);
    await tester.tap(find.text('Close'));
    await tester.pumpAndSettle();
    expect(app.commands.where((c) => c.startsWith('POST /replay')), isEmpty);
    await app.stop();
  });

  testWidgets('Info: the licenses are reachable', (tester) async {
    final app = await AppHarness.start(tester);
    await tester.tap(find.byTooltip('Info'));
    await tester.pumpAndSettle();
    await tester.tap(find.text('Licenses'));
    await tester.pumpAndSettle();
    expect(find.byType(LicensePage), findsOneWidget);
    expect(find.text('OCULUS'), findsWidgets);
    await app.stop();
  });
}
