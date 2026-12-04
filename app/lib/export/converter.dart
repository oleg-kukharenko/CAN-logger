import 'dart:async';
import 'dart:convert';
import 'dart:io';

import '../j1939/database.dart';
import '../j1939/frame.dart';

enum DumpFormat { csv, json }

extension DumpFormatName on DumpFormat {
  String get extension => this == DumpFormat.csv ? 'csv' : 'json';
  String get mime => this == DumpFormat.csv ? 'text/csv' : 'application/json';
  String get label => this == DumpFormat.csv ? 'CSV' : 'JSON';
}

class ConversionStats {
  int frames = 0;
  int recognized = 0; // the PGN is in the database
  int markers = 0;
  int skipped = 0; // lines that are neither
}

/// Turns the lines of a raw logger file into CSV or JSON, line by line: the
/// raw file is never held in memory.
class DumpConverter {
  DumpConverter(this.db, this.format);

  final J1939Database db;
  final DumpFormat format;
  final stats = ConversionStats();
  bool _first = true;

  static const csvHeader =
      'time_utc,time_us,type,interface,can_id,priority,pgn,pgn_name,source,destination,dlc,data,decoded';

  String get header => format == DumpFormat.csv ? '$csvHeader\n' : '[\n';
  String get footer => format == DumpFormat.csv ? '' : '\n]\n';

  /// The text of one input line in the output; empty for a skipped line.
  String convert(String line) {
    final item = parseLine(line);
    if (item is CanFrame) {
      stats.frames++;
      final def = db.pgn(item.pgn);
      if (def != null) stats.recognized++;
      return format == DumpFormat.csv
          ? _csvFrame(item, def)
          : _jsonFrame(item, def);
    }
    if (item is Marker) {
      stats.markers++;
      return format == DumpFormat.csv ? _csvMarker(item) : _jsonMarker(item);
    }
    if (line.trim().isNotEmpty) stats.skipped++;
    return '';
  }

  /// Converts a whole stream of lines into `out`.
  Future<ConversionStats> run(Stream<String> lines, IOSink out) async {
    out.write(header);
    await for (final line in lines) {
      final text = convert(line);
      if (text.isNotEmpty) out.write(text);
    }
    out.write(footer);
    await out.flush();
    return stats;
  }

  String _csvFrame(CanFrame f, PgnDef? def) {
    final decoded = db
        .decode(f.pgn, f.data)
        .map((v) => '${v.def.name}=${v.text}')
        .join('; ');
    return '${[
      f.time.toUtc().toIso8601String(),
      f.timeUs,
      'frame',
      f.interface,
      f.idHex,
      f.extended ? f.priority : '',
      f.extended ? f.pgn : '',
      def?.name ?? '',
      f.extended ? f.sourceAddress : '',
      f.extended ? f.destination : '',
      f.data.length,
      f.dataHex,
      _csvQuote(decoded),
    ].join(',')}\n';
  }

  String _csvMarker(Marker m) => '${[
        DateTime.fromMicrosecondsSinceEpoch(m.timeUs).toUtc().toIso8601String(),
        m.timeUs,
        'marker',
        '',
        '',
        '',
        '',
        '',
        '',
        '',
        '',
        '',
        _csvQuote(m.text),
      ].join(',')}\n';

  static String _csvQuote(String text) => text.contains(RegExp(r'[",\n]'))
      ? '"${text.replaceAll('"', '""')}"'
      : text;

  String _jsonFrame(CanFrame f, PgnDef? def) => _jsonItem({
        'time_us': f.timeUs,
        'type': 'frame',
        'interface': f.interface,
        'can_id': f.idHex,
        if (f.extended) 'priority': f.priority,
        if (f.extended) 'pgn': f.pgn,
        if (def != null) 'pgn_name': def.name,
        if (f.extended) 'source': f.sourceAddress,
        if (f.extended) 'destination': f.destination,
        'data': f.dataHex,
        'spns': [
          for (final v in db.decode(f.pgn, f.data))
            {
              'spn': v.def.spn,
              'name': v.def.name,
              'value': v.value,
              'unit': v.def.unit
            },
        ],
      });

  String _jsonMarker(Marker m) =>
      _jsonItem({'time_us': m.timeUs, 'type': 'marker', 'text': m.text});

  String _jsonItem(Map<String, Object?> item) {
    final text = (_first ? '  ' : ',\n  ') + jsonEncode(item);
    _first = false;
    return text;
  }
}
