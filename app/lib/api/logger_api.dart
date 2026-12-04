import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'status.dart';

/// An error the logger answered: `{"error": CODE, "message": TEXT}`.
/// The message is the logger's own text.
class ApiException implements Exception {
  const ApiException(this.httpStatus, this.code, this.message);

  final int httpStatus;
  // unauthorized, bad_request, not_found, busy, no_bitrate, no_generator,
  // no_request_port, no_replay_port, emulator_down, ...
  final String code;
  final String message;

  @override
  String toString() => 'ApiException($httpStatus, $code): $message';
}

/// The HTTP API of one logger: JSON, the token in `X-Token`.
///
/// A network failure or a timeout is an [IOException] or a
/// [TimeoutException]; an error answer of the logger is an [ApiException].
class LoggerApi {
  LoggerApi({
    required this.host,
    required this.port,
    required this.token,
    required this.timeout,
  }) : _client = HttpClient()..connectionTimeout = timeout;

  final String host;
  final int port;
  final String token;
  final Duration timeout;
  final HttpClient _client;

  void close() => _client.close(force: true);

  Future<LoggerStatus> status() async =>
      LoggerStatus.fromJson(await _call('GET', '/status'));

  Future<TimeReport> sendTime(DateTime phoneTime) async =>
      TimeReport.fromJson(await _call(
          'POST', '/time', {'phone_ms': phoneTime.millisecondsSinceEpoch}));

  /// Returns the id of the request; its outcome comes from [requestResult].
  Future<int> request(String what, {int? destination}) async {
    final answer = await _call('POST', '/request',
        {'what': what, if (destination != null) 'dst': destination});
    final id = (answer is Map<String, Object?>) ? answer['id'] : null;
    if (id is! int) throw const FormatException('request: no id');
    return id;
  }

  Future<RequestResult> requestResult(int id) async =>
      RequestResult.fromJson(await _call('GET', '/request/$id'));

  /// Returns the state after the command: "recording" or "stopped".
  Future<String> record({required bool start}) async {
    final answer =
        await _call('POST', '/record', {'action': start ? 'start' : 'stop'});
    final state = (answer is Map<String, Object?>) ? answer['state'] : null;
    if (state is! String) throw const FormatException('record: no state');
    return state;
  }

  Future<List<LogFile>> files() async {
    final answer = await _call('GET', '/files');
    if (answer is! List) throw const FormatException('files: expected a list');
    return [for (final f in answer) LogFile.fromJson(f)];
  }

  Future<void> deleteFile(String name) => _call('DELETE', '/files/$name');

  /// The bytes of a raw file, from `start` (Range), decompressed by the
  /// logger when it is stored compressed. The caller cancels by not reading.
  Future<Stream<List<int>>> readFile(String name,
      {int start = 0, int? end}) async {
    final request = await _client
        .openUrl(
            'GET',
            Uri(
                scheme: 'http',
                host: host,
                port: port,
                path: '/files/$name',
                queryParameters: {'decompressed': '1'}))
        .timeout(timeout);
    request.headers.set('X-Token', token);
    if (start > 0 || end != null) {
      request.headers.set('Range', 'bytes=$start-${end ?? ''}');
    }
    final response = await request.close().timeout(timeout);
    if (response.statusCode != HttpStatus.ok &&
        response.statusCode != HttpStatus.partialContent) {
      final text = await response.transform(utf8.decoder).join();
      throw _error(response.statusCode, text);
    }
    return response;
  }

  /// Frames received after `after` (a sequence number), as candump lines.
  Future<FramesPage> frames(int after, int limit) async =>
      FramesPage.fromJson(await _call(
          'GET', '/frames', null, {'after': '$after', 'limit': '$limit'}));

  /// A line for a FIFO of a generator: "bus" (bus-gen) or "ecu" (ecu-sim)
  /// of the generator of [bus] (a bus of the scenario). Without [bus] the
  /// logger takes the only generator running. Refused (409 no_generator)
  /// when no generator runs on that bus.
  Future<void> emulator(String target, String cmd, {String? bus}) => _call(
      'POST',
      '/emulator',
      {'target': target, 'cmd': cmd, if (bus != null) 'bus': bus});

  /// Switches the device mode to one of `GET /status` "modes"; [scenario]
  /// picks the scenario file of its generators (default: the one in use).
  /// The switch runs in the background: true when it started, false when
  /// the logger is already in that mode. `GET /status` shows "switching".
  Future<bool> setMode(String mode, {String? scenario}) async {
    final answer = await _call('POST', '/mode',
        {'mode': mode, if (scenario != null) 'scenario': scenario});
    final switching =
        answer is Map<String, Object?> ? answer['switching'] : null;
    if (switching is! bool) throw const FormatException('mode: no switching');
    return switching;
  }

  /// [mode] is "auto" or a fixed bitrate in decimal; [interface] is one
  /// recording port, or every one when null.
  Future<void> setBitrate(String mode, {String? interface}) {
    final fixed = int.tryParse(mode);
    if (mode != 'auto' && fixed == null) {
      throw ArgumentError.value(mode, 'mode', 'expected "auto" or a bitrate');
    }
    return _call('POST', '/bitrate', {
      'bitrate': fixed ?? mode,
      if (interface != null) 'interface': interface,
    });
  }

  /// Plays a recording of the logger back onto the replay ports of the mode
  /// (409 no_replay_port when it has none). Without [map] the recorded
  /// interfaces go to the replay ports in order. A running replay is
  /// replaced.
  Future<void> startReplay(String file,
          {bool? loop, double? speed, List<ReplayMapping>? map}) =>
      _call('POST', '/replay', {
        'file': file,
        if (loop != null) 'loop': loop,
        if (speed != null) 'speed': speed,
        if (map != null) 'map': [for (final m in map) m.toJson()],
      });

  /// Stops the replay; also fine when none runs.
  Future<void> stopReplay() => _call('POST', '/replay/stop', const {});

  Future<List<SelfTestCheck>> selfTest() async {
    final answer = await _call('POST', '/selftest', const {});
    final checks = answer is Map<String, Object?> ? answer['checks'] : null;
    if (checks is! List) {
      throw const FormatException('selftest: expected checks');
    }
    return [for (final c in checks) SelfTestCheck.fromJson(c)];
  }

  Future<Object?> _call(String method, String path,
      [Map<String, Object?>? body, Map<String, String>? query]) async {
    final request = await _client
        .openUrl(
            method,
            Uri(
                scheme: 'http',
                host: host,
                port: port,
                path: path,
                queryParameters: query))
        .timeout(timeout);
    request.headers.set('X-Token', token);
    if (body != null) {
      request.headers.contentType = ContentType.json;
      request.write(jsonEncode(body));
    }
    final response = await request.close().timeout(timeout);
    final text = await response.transform(utf8.decoder).join().timeout(timeout);
    if (response.statusCode != HttpStatus.ok) {
      throw _error(response.statusCode, text);
    }
    try {
      return jsonDecode(text);
    } on FormatException {
      throw ApiException(response.statusCode, 'bad_answer',
          'The logger did not answer in JSON');
    }
  }

  static ApiException _error(int status, String text) {
    Object? json;
    try {
      json = jsonDecode(text);
    } on FormatException {
      json = null;
    }
    final error =
        json is Map<String, Object?> ? json : const <String, Object?>{};
    return ApiException(
        status,
        error['error'] is String ? error['error'] as String : 'http_$status',
        error['message'] is String
            ? error['message'] as String
            : 'HTTP $status');
  }
}
