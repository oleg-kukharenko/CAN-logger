/// How the device modes and what runs in them are put into words. The port
/// and bus names always come from the logger.
library;

import 'api/status.dart';

/// One line from the roles of a mode, e.g. "records P, Q · requests via R ·
/// generators on buses A, B · replay on S".
String describeMode(ModeInfo m) => [
      m.records ? 'records ${m.record.join(', ')}' : 'no recording',
      if (m.request != null) 'requests via ${m.request}',
      if (m.generators.isNotEmpty)
        'generator${m.generators.length == 1 ? '' : 's'} on '
            'bus${m.generators.length == 1 ? '' : 'es'} ${m.generators.join(', ')}',
      if (m.replay.isNotEmpty) 'replay on ${m.replay.join(', ')}',
    ].join(' · ');

/// What runs in a mode that records nothing, e.g. "Recording off —
/// generators running on buses A, B".
String offSummary(LoggerStatus s) {
  final generators = s.generators.map((g) => g.bus).toList();
  final replay = s.currentMode?.replay ?? const <String>[];
  final running = [
    if (generators.isNotEmpty)
      'generator${generators.length == 1 ? '' : 's'} running on '
          'bus${generators.length == 1 ? '' : 'es'} ${generators.join(', ')}',
    if (replay.isNotEmpty) 'replay ports ${replay.join(', ')}',
  ];
  return running.isEmpty
      ? 'Recording off'
      : 'Recording off — ${running.join('; ')}';
}

/// The interface names a recording of this logger may carry: the recording
/// ports of every mode and the ports seen in the status. For the replay
/// mapping (`GET /files` does not tell the interfaces of a file).
List<String> recordedInterfaces(LoggerStatus s) {
  final names = <String>{
    ...?s.currentMode?.record,
    for (final b in s.buses) b.interface,
    for (final m in s.modes) ...m.record,
    for (final m in s.replay?.map ?? const <ReplayMapping>[]) m.from,
  };
  return names.toList();
}
