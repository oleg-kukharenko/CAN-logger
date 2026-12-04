import 'dart:convert';
import 'dart:io';

/// A stand-in logger: a real HTTP server on 127.0.0.1 that answers as the
/// logger does (the shapes of its HTTP API), with a token.
class FakeLogger {
  FakeLogger._(this._server, this.token) : port = _server.port;

  final HttpServer _server;
  final int port; // kept: a stopped server no longer tells it
  final String token;
  final requests = <String>[]; // "METHOD /path body"
  Map<String, Object?> status = statusJson();
  int? nextRequestId = 17;
  List<Object?> files = [];
  List<String> frames = [];
  String fileText = ''; // what GET /files/NAME serves
  Map<String, Object?>?
      errorFor; // {path: {"status": 409, "error": ..., "message": ...}}

  static Future<FakeLogger> start({String token = 'secret'}) async {
    final server = await HttpServer.bind(InternetAddress.loopbackIPv4, 0);
    final fake = FakeLogger._(server, token);
    server.listen(fake._answer);
    return fake;
  }

  Future<void> stop() => _server.close(force: true);

  Future<void> _answer(HttpRequest request) async {
    final body = await utf8.decoder.bind(request).join();
    final path = request.uri.path;
    requests.add('${request.method} $path $body'.trim());
    final response = request.response..headers.contentType = ContentType.json;
    if (request.headers.value('X-Token') != token) {
      return _send(
          response, 401, {'error': 'unauthorized', 'message': 'wrong token'});
    }
    final failure = errorFor?[path];
    if (failure is Map<String, Object?>) {
      return _send(response, failure['status'] as int,
          {'error': failure['error'], 'message': failure['message']});
    }
    if (request.method == 'GET' && path.startsWith('/files/')) {
      final bytes = utf8.encode(fileText);
      final range = request.headers.value('Range');
      var start = 0;
      var end = bytes.length - 1;
      if (range != null) {
        final m = RegExp(r'bytes=(\d+)-(\d*)').firstMatch(range)!;
        start = int.parse(m.group(1)!);
        if (m.group(2)!.isNotEmpty) end = int.parse(m.group(2)!);
        if (end >= bytes.length) end = bytes.length - 1;
        response.statusCode = 206;
      }
      response.headers.contentType = ContentType.binary;
      response.add(start > end ? <int>[] : bytes.sublist(start, end + 1));
      await response.close();
      return;
    }
    switch ('${request.method} $path') {
      case 'GET /status':
        return _send(response, 200, status);
      case 'POST /time':
        final phone = (jsonDecode(body) as Map)['phone_ms'] as int;
        return _send(response, 200,
            {'pi_ms': phone - 1500, 'offset_ms': 1500, 'clock': 'ntp'});
      case 'POST /request':
        return _send(response, 200, {'id': nextRequestId});
      case 'POST /record':
        final start = (jsonDecode(body) as Map)['action'] == 'start';
        return _send(response, 200, {'state': start ? 'recording' : 'stopped'});
      case 'GET /files':
        return _send(response, 200, files);
      case 'GET /frames':
        return _send(response, 200, {'next': 2, 'dropped': 0, 'lines': frames});
      case 'POST /emulator':
        return _send(response, 200, {'ok': true});
      case 'POST /mode':
        // The switch runs in the background: the status says so.
        final mode = (jsonDecode(body) as Map)['mode'];
        final already = mode == status['mode'];
        if (!already) status['switching'] = true;
        return _send(response, 200, {'switching': !already});
      case 'POST /replay':
        return _send(response, 200, {'ok': true});
      case 'POST /replay/stop':
        final replay = status['replay'];
        if (replay is Map && replay['state'] == 'playing') {
          replay['state'] = 'stopped';
        }
        return _send(response, 200, {'ok': true});
      case 'POST /bitrate':
        return _send(response, 200,
            {'bitrate_mode': (jsonDecode(body) as Map)['bitrate']});
      case 'POST /selftest':
        return _send(response, 200, {
          'checks': [
            {'name': 'Disk', 'ok': true, 'detail': 'write ok'},
            {
              'name': 'Request to the ECU',
              'ok': false,
              'detail': 'hours: timeout'
            },
          ]
        });
      case 'GET /request/17':
        return _send(response, 200, {
          'id': 17,
          'what': 'hours',
          'dst': 0,
          'result': 'ok',
          'value': 12345.65,
          'unit': 'h',
          'frames_sent': 1,
          't_ms': 1795900000123,
        });
    }
    return _send(
        response, 404, {'error': 'not_found', 'message': 'no such API method'});
  }

  Future<void> _send(HttpResponse response, int code, Object? json) async {
    response.statusCode = code;
    response.write(jsonEncode(json));
    await response.close();
  }
}

/// The modes of the logger's settings (config/canlog.yaml), as
/// `GET /status` lists them.
List<Object?> modesJson() => [
      _mode('logger-1', record: ['hat0'], request: 'modb'),
      _mode('logger-2', record: ['hat0', 'hat1'], request: 'modb'),
      _mode('generator-2', generators: ['A', 'B']),
      _mode('bench', record: ['hat0'], request: 'modb', generators: ['B']),
      _mode('replay', record: ['hat0'], request: 'modb', replay: ['hat1']),
      _mode('replay-2', replay: ['hat0', 'hat1']),
    ];

Map<String, Object?> _mode(String name,
        {List<String> record = const [],
        String? request,
        List<String> generators = const [],
        List<String> replay = const []}) =>
    {
      'name': name,
      'record': record,
      'request': request,
      'generators': generators,
      'replay': replay,
    };

/// One recording port in `buses`.
Map<String, Object?> busJson(String interface,
        {int framesPerSecond = 612,
        String state = 'recording',
        int bitrate = 250000}) =>
    {
      'interface': interface,
      'state': state,
      'bitrate': bitrate,
      'bitrate_mode': 'auto',
      'bitrates': [250000, 500000],
      'frames_received': 123456,
      'frames_recognized': 120000,
      'frames_per_s': framesPerSecond,
      'last_frame_age_ms': 4,
      'controller': 'error_active',
      'rx_overruns': 0,
    };

/// One generator in `generators`.
Map<String, Object?> generatorJson(String bus, String busGen, String ecuSim,
        {bool running = true}) =>
    {
      'bus': bus,
      'bitrate': 250000,
      'programs': [
        {
          'program': 'bus-gen',
          'interface': busGen,
          'running': running,
          'restarts': 0
        },
        {
          'program': 'ecu-sim',
          'interface': ecuSim,
          'running': true,
          'restarts': 2
        },
      ],
    };

/// A replay in `replay`.
Map<String, Object?> replayJson({String state = 'playing'}) => {
      'file': '20261204T101500Z_12_1.dump.zst',
      'loop': true,
      'speed': 2, // an integer in JSON is a speed too
      'map': [
        {'from': 'hat0', 'to': 'hat1'}
      ],
      'state': state,
      'error': null,
      'progress': 0.42,
      'loops': 3,
      'frames_sent': 1234,
      'frames_failed': 5,
      'frames_skipped': 6,
    };

/// The status in mode "generator-2": nothing recorded, two generators.
Map<String, Object?> generatorStatusJson() => statusJson()
  ..['mode'] = 'generator-2'
  ..['state'] = 'off'
  ..['buses'] = <Object?>[]
  ..['request_port'] = null
  ..['file'] = null
  ..['generators'] = [
    generatorJson('A', 'hat0', 'modb', running: false),
    generatorJson('B', 'hat1', 'moda'),
  ];

/// A status as the logger gives it, in mode "bench" (one recording port,
/// requests, a generator on bus B).
Map<String, Object?> statusJson() => {
      'mode': 'bench',
      'modes': modesJson(),
      'switching': false,
      'scenario': 'emulator',
      'scenarios': ['emulator', 'other'],
      'state': 'recording',
      'uptime_s': 5321,
      'pi_ms': 1795900000000,
      'clock': 'ntp',
      'buses': [busJson('hat0')],
      'request_port': <String, Object?>{'interface': 'modb', 'logger_tx': 38},
      'generators': [generatorJson('B', 'hat1', 'moda')],
      'replay': null,
      'file': <String, Object?>{
        'name': '20261127T153000_0012_001.log',
        'size': 48213504,
        'since_ms': 1795899000000,
      },
      'disk': <String, Object?>{
        'free': 23100000000,
        'total': 31000000000,
        'low': false
      },
      'requests': <String, Object?>{
        'busy': false,
        'hours': <String, Object?>{
          'value': 12345.65,
          't_ms': 1795900000123,
          'result': 'ok',
          'unit': 'h',
        },
        'vin': <String, Object?>{
          'value': 'TESTVIN0123456789',
          't_ms': 1795900000500,
          'result': 'ok',
        },
        'last': <String, Object?>{'id': 18, 'what': 'vin', 'result': 'ok'},
      },
      'events': <Object?>[
        <String, Object?>{'t_ms': 1795899000000, 'text': 'bitrate bps=250000'},
        <String, Object?>{
          't_ms': 1795900000500,
          'text': 'request_result id=18 what=vin result=ok'
        },
      ],
    };
