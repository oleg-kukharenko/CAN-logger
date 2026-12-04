import 'package:canlog_app/api/logger_api.dart';
import 'package:canlog_app/link.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/fake_logger.dart';

void main() {
  late FakeLogger logger;
  late DateTime now;
  late List<String> connected;

  setUp(() async {
    logger = await FakeLogger.start();
    now = DateTime(2026, 11, 29, 12);
    connected = [];
  });

  tearDown(() => logger.stop());

  // Hosts are names: "user" (the address of the settings) refuses at once,
  // "logger" (the access point) is the fake.
  LinkController make({String token = 'secret'}) => LinkController(
        addresses: () => ['user', 'logger'],
        connect: (host) {
          connected.add(host);
          return LoggerApi(
              host: '127.0.0.1',
              port: host == 'logger' ? logger.port : 1,
              token: token,
              timeout: const Duration(milliseconds: 500));
        },
        pollPeriod: const Duration(seconds: 1),
        staleAfter: const Duration(seconds: 3),
        lostAfter: const Duration(seconds: 10),
        rediscoverPeriod: const Duration(seconds: 5),
        now: () => now,
      );

  test('the first address that answers is the logger; the time is sent',
      () async {
    final link = make();
    await link.tick();
    expect(link.state, LinkState.online);
    expect(connected, ['user', 'logger']);
    expect(link.status!.state, 'recording');
    expect(link.time!.offsetMs, 1500);
    expect(
        logger.requests.where((r) => r.startsWith('POST /time')), hasLength(1));
    link.dispose();
  });

  test('no answer: stale after 3 s, lost after 10 s, then searched again',
      () async {
    final link = make();
    await link.tick();
    await logger.stop();
    now = now.add(const Duration(seconds: 2));
    await link.tick();
    expect(link.state, LinkState.online);
    now = now.add(const Duration(seconds: 2));
    await link.tick();
    expect(link.state, LinkState.stale);
    expect(link.status, isNotNull); // the old data stays, marked stale
    now = now.add(const Duration(seconds: 7));
    await link.tick();
    expect(link.state, LinkState.lost);
    connected.clear();
    await link.tick();
    // The remembered address is tried first.
    expect(connected.first, 'logger');
    link.dispose();
  });

  test('the rate history is kept per recording port', () async {
    logger.status = statusJson()
      ..['buses'] = [
        busJson('hat0', framesPerSecond: 10),
        busJson('hat1', framesPerSecond: 20)
      ];
    final link = make();
    await link.tick();
    await link.tick();
    expect(link.rateHistory('hat0'), [10, 10]);
    expect(link.rateHistory('hat1'), [20, 20]);
    // Another mode: the ports it does not record are forgotten.
    logger.status = generatorStatusJson();
    await link.tick();
    expect(link.rateHistory('hat0'), isEmpty);
    expect(link.rateHistory('hat1'), isEmpty);
    link.dispose();
  });

  test('a wrong token: unauthorized, not "searching"', () async {
    final link = make(token: 'wrong');
    await link.tick();
    expect(link.state, LinkState.unauthorized);
    expect(link.error, contains('wrong token'));
    link.dispose();
  });

  test('searching is not repeated faster than rediscover_period', () async {
    await logger.stop();
    final link = make();
    await link.tick();
    expect(connected, ['user', 'logger']);
    now = now.add(const Duration(seconds: 2));
    await link.tick();
    expect(connected, hasLength(2));
    now = now.add(const Duration(seconds: 4));
    await link.tick();
    expect(connected, hasLength(4));
    link.dispose();
  });
}
