/// The status of the logger, `GET /status`.
///
/// Read strictly: a missing field or one of a wrong type is a
/// [FormatException] naming it, never a silent zero — the logger and the
/// application must agree.
library;

/// One recording port of the mode (`buses[]`): its receiver and bitrate.
class BusStatus {
  const BusStatus({
    required this.interface,
    required this.state,
    required this.bitrate,
    required this.framesPerSecond,
    required this.lastFrameAgeMs,
    required this.controller,
    required this.rxOverruns,
    required this.bitrateMode,
    required this.bitrates,
    required this.framesReceived,
    required this.framesRecognized,
  });

  final String interface; // the name of the port, from the logger's settings
  // detecting, recording, bus_silent, bus_off, error_passive, port_down, stopped
  final String state;
  final int bitrate; // 0: not known yet
  final int framesPerSecond;
  final int? lastFrameAgeMs; // null before the first frame
  final String controller; // the CAN controller state, as the logger names it
  final int rxOverruns;
  final String bitrateMode; // "auto", or the fixed bitrate
  final List<int> bitrates; // that may be fixed: the logger's own list
  final int framesReceived; // since the logger started
  final int framesRecognized; // of those, PGNs of the logger's J1939 database

  factory BusStatus._read(_Object b) => BusStatus(
        interface: b.string('interface'),
        state: b.string('state'),
        bitrate: b.integer('bitrate'),
        framesPerSecond: b.integer('frames_per_s'),
        lastFrameAgeMs: b.nullableInteger('last_frame_age_ms'),
        controller: b.string('controller'),
        rxOverruns: b.integer('rx_overruns'),
        bitrateMode: b.string('bitrate_mode'),
        bitrates: b.integers('bitrates'),
        framesReceived: b.integer('frames_received'),
        framesRecognized: b.integer('frames_recognized'),
      );
}

/// A device mode the logger offers (`modes[]`): the roles of its ports.
class ModeInfo {
  const ModeInfo({
    required this.name,
    required this.record,
    required this.request,
    required this.generators,
    required this.replay,
  });

  final String name;
  final List<String> record; // listen-only recording ports
  final String? request; // the port requests go through; null: no requests
  final List<String> generators; // buses of the scenario that get generators
  final List<String> replay; // ports that play a recording back

  bool get records => record.isNotEmpty;

  factory ModeInfo._read(_Object m) => ModeInfo(
        name: m.string('name'),
        record: m.strings('record'),
        request: m.nullableString('request'),
        generators: m.strings('generators'),
        replay: m.strings('replay'),
      );
}

/// The port the logger sends its requests through (`request_port`).
class RequestPort {
  const RequestPort({required this.interface, required this.loggerTx});

  final String interface;
  final int loggerTx; // frames the logger has sent on it
}

/// One program of a generator: bus-gen or ecu-sim on its port.
class GeneratorProgram {
  const GeneratorProgram({
    required this.program,
    required this.interface,
    required this.running,
    required this.restarts,
  });

  final String program;
  final String interface;
  final bool running;
  final int restarts;
}

/// The generator of one bus of the scenario (`generators[]`).
class GeneratorStatus {
  const GeneratorStatus(
      {required this.bus, required this.bitrate, required this.programs});

  final String bus; // the name of the bus in the scenario file
  final int bitrate;
  final List<GeneratorProgram> programs;

  factory GeneratorStatus._read(_Object g) => GeneratorStatus(
        bus: g.string('bus'),
        bitrate: g.integer('bitrate'),
        programs: [
          for (final p in g.objects('programs'))
            GeneratorProgram(
              program: p.string('program'),
              interface: p.string('interface'),
              running: p.boolean('running'),
              restarts: p.integer('restarts'),
            ),
        ],
      );
}

/// One line of a replay mapping: frames recorded on [from] are sent on [to].
class ReplayMapping {
  const ReplayMapping({required this.from, required this.to});

  final String from;
  final String to;

  Map<String, Object?> toJson() => {'from': from, 'to': to};
}

/// The replay of a recording onto bus ports (`replay`).
class ReplayStatus {
  const ReplayStatus({
    required this.file,
    required this.loop,
    required this.speed,
    required this.map,
    required this.state,
    required this.error,
    required this.progress,
    required this.loops,
    required this.framesSent,
    required this.framesFailed,
    required this.framesSkipped,
  });

  final String file;
  final bool loop;
  final double speed;
  final List<ReplayMapping> map;
  final String state; // playing, ended, stopped, failed
  final String? error;
  final double progress; // of the file, 0..1, current pass
  final int loops; // passes completed
  final int framesSent;
  final int framesFailed;
  final int framesSkipped;

  bool get playing => state == 'playing';

  factory ReplayStatus._read(_Object r) => ReplayStatus(
        file: r.string('file'),
        loop: r.boolean('loop'),
        speed: r.number('speed'),
        map: [
          for (final m in r.objects('map'))
            ReplayMapping(from: m.string('from'), to: m.string('to')),
        ],
        state: r.string('state'),
        error: r.nullableString('error'),
        progress: r.number('progress'),
        loops: r.integer('loops'),
        framesSent: r.integer('frames_sent'),
        framesFailed: r.integer('frames_failed'),
        framesSkipped: r.integer('frames_skipped'),
      );
}

class FileStatus {
  const FileStatus(
      {required this.name, required this.size, required this.sinceMs});

  final String name;
  final int size;
  final int sinceMs;
}

/// The last outcome of one kind of request (hours, vin, distance).
class RequestOutcome {
  const RequestOutcome({
    required this.result,
    required this.value,
    required this.unit,
    required this.tMs,
  });

  final String
      result; // ok, nack, timeout, broken, busy, no_bitrate, bus_off, ...
  final Object? value; // a number, a text, or null
  final String? unit;
  final int tMs;
}

class LastRequest {
  const LastRequest(
      {required this.id, required this.what, required this.result});

  final int id;
  final String what;
  final String result;
}

/// One event of the logger: a marker of its log, with its time.
class LoggerEvent {
  const LoggerEvent({required this.tMs, required this.text});

  final int tMs;
  final String text; // a marker of the log, e.g. "bus_silent"
}

class LoggerStatus {
  const LoggerStatus({
    required this.mode,
    required this.modes,
    required this.switching,
    required this.scenario,
    required this.scenarios,
    required this.state,
    required this.uptimeS,
    required this.piMs,
    required this.clock,
    required this.buses,
    required this.requestPort,
    required this.generators,
    required this.replay,
    required this.file,
    required this.diskFree,
    required this.diskTotal,
    required this.diskLow,
    required this.requestsBusy,
    required this.requests,
    required this.lastRequest,
    required this.events,
  });

  final String mode; // the name of the current mode, one of [modes]
  final List<ModeInfo> modes; // every mode the logger offers
  final bool switching; // a mode switch is under way
  final String? scenario; // of the running generators; null when none run
  final List<String> scenarios; // scenario files available
  final String state; // recording, stopped, detecting, ..., off: no recording
  final int uptimeS;
  final int piMs;
  final String clock; // ntp, phone, rtc, unset
  final List<BusStatus> buses; // one per recording port; empty: none
  final RequestPort? requestPort; // null: the mode makes no requests
  final List<GeneratorStatus> generators; // empty: none run
  final ReplayStatus? replay; // null: none has run in this mode
  final FileStatus? file; // null while the recording is stopped
  final int diskFree;
  final int diskTotal;
  final bool diskLow;
  final bool requestsBusy;
  final Map<String, RequestOutcome> requests;
  final LastRequest? lastRequest;
  final List<LoggerEvent> events; // oldest first

  /// The descriptor of the current mode; null if the logger does not list it.
  ModeInfo? get currentMode => modes.where((m) => m.name == mode).firstOrNull;

  /// The mode records nothing.
  bool get off => state == 'off';

  factory LoggerStatus.fromJson(Object? json) {
    final s = _Object(json, 'status');
    final disk = s.object('disk');
    final requests = s.object('requests');
    final file = s.optionalObject('file');
    final requestPort = s.optionalObject('request_port');
    final replay = s.optionalObject('replay');
    final last = requests.optionalObject('last');
    final outcomes = <String, RequestOutcome>{};
    for (final kind in requests.keys) {
      if (kind == 'busy' || kind == 'last') continue;
      final r = requests.object(kind);
      outcomes[kind] = RequestOutcome(
        result: r.string('result'),
        value: r.any('value'),
        unit: r.optionalString('unit'),
        tMs: r.integer('t_ms'),
      );
    }
    return LoggerStatus(
      mode: s.string('mode'),
      modes: [for (final m in s.objects('modes')) ModeInfo._read(m)],
      switching: s.boolean('switching'),
      scenario: s.nullableString('scenario'),
      scenarios: s.strings('scenarios'),
      state: s.string('state'),
      uptimeS: s.integer('uptime_s'),
      piMs: s.integer('pi_ms'),
      clock: s.string('clock'),
      buses: [for (final b in s.objects('buses')) BusStatus._read(b)],
      requestPort: requestPort == null
          ? null
          : RequestPort(
              interface: requestPort.string('interface'),
              loggerTx: requestPort.integer('logger_tx')),
      generators: [
        for (final g in s.objects('generators')) GeneratorStatus._read(g)
      ],
      replay: replay == null ? null : ReplayStatus._read(replay),
      file: file == null
          ? null
          : FileStatus(
              name: file.string('name'),
              size: file.integer('size'),
              sinceMs: file.integer('since_ms')),
      diskFree: disk.integer('free'),
      diskTotal: disk.integer('total'),
      diskLow: disk.boolean('low'),
      requestsBusy: requests.boolean('busy'),
      requests: outcomes,
      lastRequest: last == null
          ? null
          : LastRequest(
              id: last.integer('id'),
              what: last.string('what'),
              result: last.string('result')),
      events: [
        for (final e in s.objects('events'))
          LoggerEvent(tMs: e.integer('t_ms'), text: e.string('text')),
      ],
    );
  }
}

/// The outcome of one request, `GET /request/{id}`.
class RequestResult {
  const RequestResult({
    required this.id,
    required this.what,
    required this.result,
    required this.value,
    required this.unit,
    required this.framesSent,
    required this.tMs,
  });

  final int id;
  final String what;
  final String result; // "pending" while it runs
  final Object? value;
  final String? unit;
  final int framesSent;
  final int tMs;

  factory RequestResult.fromJson(Object? json) {
    final r = _Object(json, 'request');
    return RequestResult(
      id: r.integer('id'),
      what: r.string('what'),
      result: r.string('result'),
      value: r.any('value'),
      unit: r.optionalString('unit'),
      framesSent: r.integer('frames_sent'),
      tMs: r.integer('t_ms'),
    );
  }
}

/// The answer to `POST /time`.
class TimeReport {
  const TimeReport(
      {required this.piMs, required this.offsetMs, required this.clock});

  final int piMs;
  final int offsetMs; // phone minus Pi
  final String clock;

  factory TimeReport.fromJson(Object? json) {
    final t = _Object(json, 'time');
    return TimeReport(
        piMs: t.integer('pi_ms'),
        offsetMs: t.integer('offset_ms'),
        clock: t.string('clock'));
  }
}

/// One JSON object; every read names the field in its error.
class _Object {
  _Object(Object? json, this._path) : _map = _asMap(json, _path);

  final Map<String, Object?> _map;
  final String _path;

  static Map<String, Object?> _asMap(Object? json, String path) {
    if (json is Map<String, Object?>) return json;
    throw FormatException('$path: expected an object');
  }

  Iterable<String> get keys => _map.keys;

  Object? _required(String key) {
    if (!_map.containsKey(key)) {
      throw FormatException('$_path.$key: missing');
    }
    return _map[key];
  }

  Never _wrong(String key, String what) =>
      throw FormatException('$_path.$key: expected $what');

  Object? any(String key) => _required(key);

  int integer(String key) {
    final v = _required(key);
    return v is int ? v : _wrong(key, 'an integer');
  }

  int? nullableInteger(String key) {
    final v = _required(key);
    return v == null || v is int
        ? v as int?
        : _wrong(key, 'an integer or null');
  }

  /// A JSON number, integer or not.
  double number(String key) {
    final v = _required(key);
    return v is num ? v.toDouble() : _wrong(key, 'a number');
  }

  bool boolean(String key) {
    final v = _required(key);
    return v is bool ? v : _wrong(key, 'true or false');
  }

  String string(String key) {
    final v = _required(key);
    return v is String ? v : _wrong(key, 'a text');
  }

  String? nullableString(String key) {
    final v = _required(key);
    return v == null || v is String
        ? v as String?
        : _wrong(key, 'a text or null');
  }

  /// A field that may be absent (unit: only for numbers).
  String? optionalString(String key) {
    if (!_map.containsKey(key)) return null;
    return string(key);
  }

  List<int> integers(String key) {
    final v = _required(key);
    return v is List && v.every((e) => e is int)
        ? v.cast<int>()
        : _wrong(key, 'a list of integers');
  }

  List<String> strings(String key) {
    final v = _required(key);
    return v is List && v.every((e) => e is String)
        ? v.cast<String>()
        : _wrong(key, 'a list of texts');
  }

  _Object object(String key) => _Object(_required(key), '$_path.$key');

  List<_Object> objects(String key) {
    final v = _required(key);
    if (v is! List) _wrong(key, 'a list');
    return [
      for (var i = 0; i < v.length; i++) _Object(v[i], '$_path.$key[$i]')
    ];
  }

  _Object? optionalObject(String key) {
    final v = _required(key);
    return v == null ? null : _Object(v, '$_path.$key');
  }
}

/// A raw file on the logger, `GET /files`.
class LogFile {
  const LogFile({
    required this.name,
    required this.size,
    required this.startMs,
    required this.endMs,
    required this.compressed,
    required this.sha256,
    required this.open,
  });

  final String name;
  final int size;
  final int startMs;
  final int endMs;
  final bool compressed;
  final String? sha256;
  final bool open; // being written

  /// The name without ".zst": what the dumps on the phone are named after.
  String get base =>
      name.endsWith('.zst') ? name.substring(0, name.length - 4) : name;
  String get stem {
    final dot = base.lastIndexOf('.');
    return dot < 0 ? base : base.substring(0, dot);
  }

  factory LogFile.fromJson(Object? json) {
    final f = _Object(json, 'file');
    return LogFile(
      name: f.string('name'),
      size: f.integer('size'),
      startMs: f.integer('start_ms'),
      endMs: f.integer('end_ms'),
      compressed: f.boolean('compressed'),
      sha256: f.nullableString('sha256'),
      open: f.boolean('open'),
    );
  }
}

/// `GET /frames`: the newest frames of the bus.
class FramesPage {
  const FramesPage(
      {required this.next, required this.dropped, required this.lines});

  final int next; // ask with after=next for the following ones
  final int
      dropped; // frames that left the logger's buffer before being asked for
  final List<String> lines; // candump -l lines

  factory FramesPage.fromJson(Object? json) {
    final p = _Object(json, 'frames');
    final lines = p.any('lines');
    if (lines is! List || lines.any((l) => l is! String)) {
      throw const FormatException('frames.lines: expected texts');
    }
    return FramesPage(
        next: p.integer('next'),
        dropped: p.integer('dropped'),
        lines: lines.cast<String>());
  }
}

/// One check of `POST /selftest`.
class SelfTestCheck {
  const SelfTestCheck(
      {required this.name, required this.ok, required this.detail});

  final String name;
  final bool ok;
  final String detail;

  factory SelfTestCheck.fromJson(Object? json) {
    final c = _Object(json, 'check');
    return SelfTestCheck(
        name: c.string('name'),
        ok: c.boolean('ok'),
        detail: c.string('detail'));
  }
}
