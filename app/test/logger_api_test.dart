import 'package:canlog_app/api/logger_api.dart';
import 'package:canlog_app/api/status.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/fake_logger.dart';

void main() {
  late FakeLogger logger;
  late LoggerApi api;

  setUp(() async {
    logger = await FakeLogger.start();
    api = LoggerApi(
        host: '127.0.0.1',
        port: logger.port,
        token: 'secret',
        timeout: const Duration(seconds: 2));
  });

  tearDown(() async {
    api.close();
    await logger.stop();
  });

  test('status: every field', () async {
    final s = await api.status();
    expect(s.mode, 'bench');
    expect(s.switching, isFalse);
    expect(s.scenario, 'emulator');
    expect(s.scenarios, ['emulator', 'other']);
    expect(s.state, 'recording');
    expect(s.off, isFalse);
    expect(s.clock, 'ntp');
    expect(s.buses, hasLength(1));
    final bus = s.buses.single;
    expect(bus.interface, 'hat0');
    expect(bus.state, 'recording');
    expect(bus.bitrate, 250000);
    expect(bus.bitrates, [250000, 500000]);
    expect(bus.lastFrameAgeMs, 4);
    expect(bus.controller, 'error_active');
    expect(s.requestPort!.interface, 'modb');
    expect(s.requestPort!.loggerTx, 38);
    expect(s.generators.single.bus, 'B');
    expect(s.generators.single.programs.map((p) => p.program),
        ['bus-gen', 'ecu-sim']);
    expect(s.generators.single.programs.last.restarts, 2);
    expect(s.replay, isNull);
    expect(s.file!.name, '20261127T153000_0012_001.log');
    expect(s.diskFree, 23100000000);
    expect(s.requests['hours']!.value, 12345.65);
    expect(s.requests['hours']!.unit, 'h');
    expect(s.requests['vin']!.value, 'TESTVIN0123456789');
    expect(s.requests['vin']!.unit, isNull);
    expect(s.lastRequest!.what, 'vin');
    expect(s.events.map((e) => e.text),
        ['bitrate bps=250000', 'request_result id=18 what=vin result=ok']);
    expect(s.events.first.tMs, 1795899000000);
  });

  test('status: the modes and their roles', () async {
    final s = await api.status();
    expect(s.modes.map((m) => m.name),
        ['logger-1', 'logger-2', 'generator-2', 'bench', 'replay', 'replay-2']);
    expect(s.currentMode!.name, 'bench');
    expect(s.currentMode!.record, ['hat0']);
    expect(s.currentMode!.request, 'modb');
    expect(s.currentMode!.generators, ['B']);
    final generator = s.modes[2];
    expect(generator.records, isFalse);
    expect(generator.request, isNull);
    expect(s.modes.last.replay, ['hat0', 'hat1']);
  });

  test('status in a mode without recording, with a replay', () async {
    logger.status = generatorStatusJson()..['replay'] = replayJson();
    final s = await api.status();
    expect(s.off, isTrue);
    expect(s.buses, isEmpty);
    expect(s.requestPort, isNull);
    expect(s.generators.map((g) => g.bus), ['A', 'B']);
    expect(s.generators.first.programs.first.running, isFalse);
    final r = s.replay!;
    expect(r.file, '20261204T101500Z_12_1.dump.zst');
    expect(r.loop, isTrue);
    expect(r.speed, 2.0);
    expect(r.map.single.from, 'hat0');
    expect(r.map.single.to, 'hat1');
    expect(r.playing, isTrue);
    expect(r.error, isNull);
    expect(r.progress, 0.42);
    expect(r.loops, 3);
    expect(r.framesSent, 1234);
    expect(r.framesFailed, 5);
    expect(r.framesSkipped, 6);
  });

  test('status before anything is known: nulls are accepted', () async {
    logger.status = statusJson()
      ..['scenario'] = null
      ..['file'] = null;
    ((logger.status['buses'] as List).single as Map)['last_frame_age_ms'] =
        null;
    (logger.status['requests'] as Map)
      ..remove('hours')
      ..remove('vin')
      ..['last'] = null;
    final s = await api.status();
    expect(s.scenario, isNull);
    expect(s.file, isNull);
    expect(s.buses.single.lastFrameAgeMs, isNull);
    expect(s.requests, isEmpty);
    expect(s.lastRequest, isNull);
  });

  test('a status of another shape is an error naming the field', () async {
    ((logger.status['buses'] as List).single as Map)['bitrate'] = '250000';
    await expectLater(
        api.status(),
        throwsA(isA<FormatException>().having(
            (e) => e.message, 'message', contains('status.buses[0].bitrate'))));
    logger.status = statusJson()..remove('switching');
    await expectLater(
        api.status(),
        throwsA(isA<FormatException>().having(
            (e) => e.message, 'message', contains('status.switching'))));
    // The old singular bus object is not the status any more.
    logger.status = statusJson()..remove('buses');
    await expectLater(
        api.status(),
        throwsA(isA<FormatException>()
            .having((e) => e.message, 'message', contains('status.buses'))));
  });

  test('the token goes in X-Token; a wrong one is an ApiException', () async {
    final stranger = LoggerApi(
        host: '127.0.0.1',
        port: logger.port,
        token: 'wrong',
        timeout: const Duration(seconds: 2));
    await expectLater(
        stranger.status(),
        throwsA(isA<ApiException>()
            .having((e) => e.code, 'code', 'unauthorized')
            .having((e) => e.httpStatus, 'status', 401)));
    stranger.close();
  });

  test('time, request, its result, record', () async {
    final phone = DateTime.fromMillisecondsSinceEpoch(1795900001500);
    final time = await api.sendTime(phone);
    expect(time.offsetMs, 1500);
    expect(time.clock, 'ntp');
    expect(await api.request('hours', destination: 0), 17);
    expect(await api.request('vin'), 17);
    final RequestResult result = await api.requestResult(17);
    expect(result.value, 12345.65);
    expect(result.framesSent, 1);
    expect(await api.record(start: false), 'stopped');
    expect(await api.record(start: true), 'recording');
    expect(logger.requests, [
      'POST /time {"phone_ms":1795900001500}',
      'POST /request {"what":"hours","dst":0}',
      'POST /request {"what":"vin"}',
      'GET /request/17',
      'POST /record {"action":"stop"}',
      'POST /record {"action":"start"}',
    ]);
  });

  test('mode, bitrate, emulator, replay: the bodies of the contract', () async {
    expect(await api.setMode('logger-2'), isTrue);
    expect(await api.setMode('generator-2', scenario: 'other'), isTrue);
    await api.setBitrate('auto');
    await api.setBitrate('500000', interface: 'hat1');
    await api.emulator('bus', 'engine off');
    await api.emulator('ecu', 'mute', bus: 'B');
    await api.startReplay('f.dump.zst');
    await api.startReplay('f.dump.zst',
        loop: true,
        speed: 0.5,
        map: const [ReplayMapping(from: 'hat0', to: 'hat1')]);
    await api.stopReplay();
    expect(logger.requests, [
      'POST /mode {"mode":"logger-2"}',
      'POST /mode {"mode":"generator-2","scenario":"other"}',
      'POST /bitrate {"bitrate":"auto"}',
      'POST /bitrate {"bitrate":500000,"interface":"hat1"}',
      'POST /emulator {"target":"bus","cmd":"engine off"}',
      'POST /emulator {"target":"ecu","cmd":"mute","bus":"B"}',
      'POST /replay {"file":"f.dump.zst"}',
      'POST /replay {"file":"f.dump.zst","loop":true,"speed":0.5,'
          '"map":[{"from":"hat0","to":"hat1"}]}',
      'POST /replay/stop {}',
    ]);
    expect(() => api.setBitrate('fast'), throwsArgumentError);
  });

  test('the new refusals keep their codes', () async {
    logger.errorFor = {
      '/emulator': {
        'status': 409,
        'error': 'no_generator',
        'message': 'no generator runs on bus C'
      },
      '/request': {
        'status': 409,
        'error': 'no_request_port',
        'message': 'this mode makes no requests'
      },
      '/replay': {
        'status': 409,
        'error': 'no_replay_port',
        'message': 'this mode has no replay ports'
      },
    };
    Matcher code(String c) =>
        throwsA(isA<ApiException>().having((e) => e.code, 'code', c));
    await expectLater(
        api.emulator('bus', 'bus cut', bus: 'C'), code('no_generator'));
    await expectLater(api.request('vin'), code('no_request_port'));
    await expectLater(api.startReplay('f'), code('no_replay_port'));
  });

  test('an error answer keeps its code and message', () async {
    logger.errorFor = {
      '/request': {
        'status': 409,
        'error': 'busy',
        'message': 'another request is running'
      }
    };
    await expectLater(
        api.request('hours'),
        throwsA(isA<ApiException>()
            .having((e) => e.code, 'code', 'busy')
            .having(
                (e) => e.message, 'message', 'another request is running')));
  });

  test('a logger that is not there: a timeout or a network error', () async {
    await logger.stop();
    await expectLater(api.status(), throwsA(anything));
  });
}
