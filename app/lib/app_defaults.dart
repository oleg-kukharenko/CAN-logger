import 'dart:io' show InternetAddress;

import 'package:flutter/services.dart';
import 'package:yaml/yaml.dart';

/// Defaults of the application, read from `assets/defaults.yaml`.
///
/// The file is accepted only as a whole: a missing key, an unknown key,
/// a wrong type or a value out of range is a [FormatException] naming the key.
class AppDefaults {
  const AppDefaults({
    required this.accessPointAddress,
    required this.port,
    required this.pollPeriod,
    required this.requestTimeout,
    required this.streamPeriod,
    required this.staleAfter,
    required this.lostAfter,
    required this.rediscoverPeriod,
    required this.replay,
  });

  static const assetPath = 'assets/defaults.yaml';

  /// The logger's own access point: the initial logger address of the
  /// settings, and the address tried after the user's one.
  final String accessPointAddress;
  final int port;
  final Duration pollPeriod;
  final Duration requestTimeout;
  final Duration streamPeriod;
  final Duration staleAfter;
  final Duration lostAfter;
  final Duration rediscoverPeriod;
  final ReplayOptions replay;

  /// The addresses tried in turn: the user's one, then the access point.
  List<String> addresses(String userAddress) =>
      {userAddress, accessPointAddress}.toList();

  static Future<AppDefaults> load(AssetBundle bundle) async =>
      parse(await bundle.loadString(assetPath));

  static AppDefaults parse(String text) {
    final root = _Section(loadYaml(text), '');
    final discovery = root.section('discovery');
    final polling = root.section('polling');
    final link = root.section('link');
    final replay = root.section('replay');
    final speeds = replay.positiveNumbers('speeds');
    final defaultSpeed = replay.positiveNumber('default_speed');
    final defaults = AppDefaults(
      accessPointAddress: discovery.address('access_point_address'),
      port: discovery.integer('port', 1, 65535),
      pollPeriod: polling.milliseconds('period_ms'),
      requestTimeout: polling.milliseconds('request_timeout_ms'),
      streamPeriod: polling.milliseconds('stream_period_ms'),
      staleAfter: link.milliseconds('stale_after_ms'),
      lostAfter: link.milliseconds('lost_after_ms'),
      rediscoverPeriod: link.milliseconds('rediscover_period_ms'),
      replay: ReplayOptions(speeds: speeds, defaultSpeed: defaultSpeed),
    );
    for (final section in [discovery, polling, link, replay, root]) {
      section.finish();
    }
    if (speeds.toSet().length != speeds.length) {
      throw const FormatException('replay.speeds: a speed repeats');
    }
    if (!speeds.contains(defaultSpeed)) {
      throw const FormatException(
          'replay.default_speed: must be one of replay.speeds');
    }
    if (defaults.lostAfter <= defaults.staleAfter) {
      throw const FormatException(
          'link.lost_after_ms: must be greater than link.stale_after_ms');
    }
    return defaults;
  }
}

/// What the replay dialog offers.
class ReplayOptions {
  const ReplayOptions({required this.speeds, required this.defaultSpeed});

  final List<double> speeds; // 2.0 = twice as fast
  final double defaultSpeed; // one of [speeds]
}

/// One mapping of the file; [finish] rejects the keys nobody asked for.
class _Section {
  _Section(Object? node, this._path) : _map = _asMap(node, _path);

  static const _maxMilliseconds = 24 * 60 * 60 * 1000;

  final YamlMap _map;
  final String _path;
  final _used = <String>{};

  static YamlMap _asMap(Object? node, String path) {
    if (node is YamlMap) return node;
    throw FormatException(
        '${path.isEmpty ? 'file' : path}: expected a section of keys');
  }

  String _full(String key) => _path.isEmpty ? key : '$_path.$key';

  Object? _required(String key) {
    _used.add(key);
    if (!_map.containsKey(key)) {
      throw FormatException('${_full(key)}: missing');
    }
    return _map[key];
  }

  _Section section(String key) => _Section(_required(key), _full(key));

  int integer(String key, int min, int max) {
    final value = _required(key);
    if (value is! int) {
      throw FormatException('${_full(key)}: expected an integer');
    }
    if (value < min || value > max) {
      throw FormatException('${_full(key)}: $value is outside $min…$max');
    }
    return value;
  }

  Duration milliseconds(String key) =>
      Duration(milliseconds: integer(key, 1, _maxMilliseconds));

  double positiveNumber(String key) => _positive(_required(key), _full(key));

  List<double> positiveNumbers(String key) {
    final value = _required(key);
    if (value is! YamlList || value.isEmpty) {
      throw FormatException('${_full(key)}: expected a non-empty list');
    }
    return [
      for (var i = 0; i < value.length; i++)
        _positive(value[i], '${_full(key)}[$i]'),
    ];
  }

  static double _positive(Object? value, String path) {
    if (value is! num || value <= 0) {
      throw FormatException('$path: expected a positive number');
    }
    return value.toDouble();
  }

  String address(String key) {
    final value = _required(key);
    if (value is! String || InternetAddress.tryParse(value) == null) {
      throw FormatException('${_full(key)}: "$value" is not an IP address');
    }
    return value;
  }

  void finish() {
    for (final key in _map.keys) {
      if (!_used.contains(key)) {
        throw FormatException('${_full('$key')}: unknown key');
      }
    }
  }
}
