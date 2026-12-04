import 'dart:convert';
import 'dart:io';

import 'package:canlog_app/export/converter.dart';
import 'package:canlog_app/j1939/database.dart';
import 'package:canlog_app/j1939/frame.dart';
import 'package:flutter_test/flutter_test.dart';

void main() {
  final db = J1939Database.parse(File('assets/j1939.yaml').readAsStringSync());
  const lines = [
    '# (1795900000.000000) canlog file session=3 part=1 interface=hat0 version=0.1.0',
    '(1795900000.000123) hat0 18FEE500#81C40300FFFFFFFF',
    '(1795900000.020000) hat0 0CF00400#FF7D7D401FFFFFFF',
    '(1795900000.030000) hat0 18FF00F0#0100000000000000',
    '(1795900000.040000) hat0 18EA00F9#E5FE00',
    'garbage',
  ];

  test('the J1939 database of the logger and of the app is the same file', () {
    expect(File('assets/j1939.yaml').readAsStringSync(),
        File('../config/j1939.yaml').readAsStringSync());
  });

  test('frames: PGN (PDU1 without the destination), SA, decoded SPNs', () {
    final hours = parseLine(lines[1])! as CanFrame;
    expect(hours.pgn, 65253);
    expect(hours.sourceAddress, 0);
    expect(db.decode(hours.pgn, hours.data).first.text, '12345.65 h');
    final eec1 = parseLine(lines[2])! as CanFrame;
    expect(eec1.pgn, 61444);
    final speed =
        db.decode(eec1.pgn, eec1.data).firstWhere((v) => v.def.spn == 190);
    expect(speed.value, closeTo(1000, 0.01)); // 0x1F40 * 0.125
    final request = parseLine(lines[4])! as CanFrame;
    expect(request.pgn, 59904);
    expect(request.destination, 0);
    expect(request.sourceAddress, 0xF9);
    expect(parseLine(lines[0]), isA<Marker>());
    expect(parseLine('garbage'), isNull);
  });

  test('CSV: a header, one row a line, markers kept, garbage counted', () {
    final c = DumpConverter(db, DumpFormat.csv);
    final out = c.header + lines.map(c.convert).join() + c.footer;
    final rows = const LineSplitter().convert(out);
    expect(rows.first, DumpConverter.csvHeader);
    expect(rows, hasLength(6));
    expect(rows[2], contains(',65253,HOURS,0,255,8,81 C4 03 00 FF FF FF FF,'));
    expect(rows[2], contains('Engine total hours=12345.65 h'));
    expect(c.stats.frames, 4);
    expect(c.stats.recognized, 3);
    expect(c.stats.markers, 1);
    expect(c.stats.skipped, 1);
  });

  test('JSON: a valid array of frames and markers', () {
    final c = DumpConverter(db, DumpFormat.json);
    final out = c.header + lines.map(c.convert).join() + c.footer;
    final items = jsonDecode(out) as List;
    expect(items, hasLength(5));
    expect(items[0]['type'], 'marker');
    expect(items[1]['pgn_name'], 'HOURS');
    expect((items[1]['spns'] as List).first['value'], closeTo(12345.65, 1e-9));
    expect(items[3].containsKey('pgn_name'), isFalse);
  });
}
