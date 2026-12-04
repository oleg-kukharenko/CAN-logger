import 'dart:io';

import 'package:canlog_app/app_defaults.dart';
import 'package:flutter_test/flutter_test.dart';

const _valid = '''
discovery:
  access_point_address: 192.0.2.1
  port: 8080
polling:
  period_ms: 1000
  request_timeout_ms: 2000
  stream_period_ms: 500
link:
  stale_after_ms: 3000
  lost_after_ms: 10000
  rediscover_period_ms: 5000
replay:
  speeds: [0.5, 1, 2]
  default_speed: 1
''';

String _replaced(String from, String to) {
  expect(_valid.contains(from), isTrue);
  return _valid.replaceFirst(from, to);
}

Matcher _rejects(String part) => throwsA(
    isA<FormatException>().having((e) => e.message, 'message', contains(part)));

void main() {
  test('a complete file is read', () {
    final d = AppDefaults.parse(_valid);
    expect(d.accessPointAddress, '192.0.2.1');
    expect(d.replay.speeds, [0.5, 1.0, 2.0]);
    expect(d.replay.defaultSpeed, 1.0);
    expect(d.requestTimeout, const Duration(seconds: 2));
    expect(d.port, 8080);
    expect(d.pollPeriod, const Duration(seconds: 1));
    expect(d.staleAfter, const Duration(seconds: 3));
    expect(d.lostAfter, const Duration(seconds: 10));
    expect(d.rediscoverPeriod, const Duration(seconds: 5));
  });

  test('the defaults file of the application is valid', () {
    final text = File(AppDefaults.assetPath).readAsStringSync();
    expect(() => AppDefaults.parse(text), returnsNormally);
  });

  test('a missing key is rejected', () {
    expect(() => AppDefaults.parse(_replaced('  port: 8080\n', '')),
        _rejects('discovery.port: missing'));
  });

  test('an unknown key is rejected', () {
    expect(
        () => AppDefaults.parse(
            _replaced('  port: 8080\n', '  port: 8080\n  prot: 1\n')),
        _rejects('discovery.prot: unknown key'));
    expect(() => AppDefaults.parse('${_valid}extra: 1\n'), _rejects('extra'));
  });

  test('a wrong type or range is rejected', () {
    expect(() => AppDefaults.parse(_replaced('port: 8080', 'port: "8080"')),
        _rejects('expected an integer'));
    expect(() => AppDefaults.parse(_replaced('port: 8080', 'port: 0')),
        _rejects('is outside'));
    expect(
        () => AppDefaults.parse(_replaced('period_ms: 1000', 'period_ms: 0')),
        _rejects('polling.period_ms'));
  });

  test('addresses are checked', () {
    expect(
        () => AppDefaults.parse(_replaced('192.0.2.1', 'logger.local')),
        _rejects('discovery.access_point_address: "logger.local" is not an '
            'IP address'));
  });

  test('discovery: the user address, then the access point, once each', () {
    final d = AppDefaults.parse(_valid);
    expect(d.addresses('192.0.2.7'), ['192.0.2.7', '192.0.2.1']);
    expect(d.addresses('192.0.2.1'), ['192.0.2.1']);
  });

  test('the defaults file holds the access point only, no other address', () {
    final text = File(AppDefaults.assetPath).readAsStringSync();
    expect(AppDefaults.parse(text).accessPointAddress, '192.168.50.1');
    final addresses = RegExp(r'\b\d{1,3}(\.\d{1,3}){3}\b')
        .allMatches(text)
        .map((m) => m.group(0))
        .toSet();
    expect(addresses, {'192.168.50.1'});
  });

  test('replay speeds are checked', () {
    expect(
        () => AppDefaults.parse(
            _replaced('default_speed: 1', 'default_speed: 3')),
        _rejects('replay.default_speed'));
    expect(() => AppDefaults.parse(_replaced('[0.5, 1, 2]', '[0.5, 1, 1]')),
        _rejects('repeats'));
    expect(() => AppDefaults.parse(_replaced('[0.5, 1, 2]', '[0, 1]')),
        _rejects('replay.speeds[0]: expected a positive number'));
    expect(() => AppDefaults.parse(_replaced('[0.5, 1, 2]', '[]')),
        _rejects('replay.speeds: expected a non-empty list'));
    expect(
        () => AppDefaults.parse(_replaced(
            '  default_speed: 1\n', '  default_speed: 1\n  max: 2\n')),
        _rejects('replay.max: unknown key'));
  });

  test('"lost" must come after "stale"', () {
    expect(
        () => AppDefaults.parse(
            _replaced('lost_after_ms: 10000', 'lost_after_ms: 3000')),
        _rejects('link.lost_after_ms'));
  });

  test('a file that is not a mapping is rejected', () {
    expect(() => AppDefaults.parse('just a string'),
        _rejects('expected a section'));
  });
}
