import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:path_provider/path_provider.dart';
import 'package:share_plus/share_plus.dart';

import '../api/logger_api.dart';
import '../api/status.dart';
import '../j1939/database.dart';
import '../j1939/frame.dart';
import '../platform/downloads.dart';
import 'converter.dart';

/// What the Files page does with a raw file of the logger. The raw file stays
/// on the logger; on the phone there are only its CSV/JSON dumps in
/// Downloads, named after it ("20261129T101500_0003_001.csv").
class DumpService {
  DumpService({required this.db, this.downloads = const Downloads()});

  final J1939Database db;
  final Downloads downloads;

  static String dumpName(LogFile file, DumpFormat format) =>
      '${file.stem}.${format.extension}';

  Future<File> _cached(String name) async =>
      File('${(await getTemporaryDirectory()).path}/$name');

  /// Converts the file on the way from the logger and puts the dump into
  /// Downloads. Returns the statistics of the conversion.
  Future<ConversionStats> save(
      LoggerApi api, LogFile file, DumpFormat format) async {
    final name = dumpName(file, format);
    final cache = await _cached(name);
    final sink = cache.openWrite();
    try {
      final bytes = await api.readFile(file.name);
      final lines =
          bytes.transform(utf8.decoder).transform(const LineSplitter());
      final stats = await DumpConverter(db, format).run(lines, sink);
      await sink.close();
      await downloads.save(cache.path, name, format.mime);
      return stats;
    } catch (_) {
      await sink.close();
      if (await cache.exists()) await cache.delete();
      rethrow;
    }
  }

  /// Opens the system share sheet (Telegram, WhatsApp, mail…) with the dump;
  /// makes it first when there is none yet.
  Future<void> share(LoggerApi api, LogFile file, DumpFormat format) async {
    final cache = await _cached(dumpName(file, format));
    if (!await cache.exists()) await save(api, file, format);
    await SharePlus.instance.share(ShareParams(
      files: [XFile(cache.path, mimeType: format.mime)],
      subject: 'OCULUS CAN dump ${file.stem}',
    ));
  }

  /// Removes the raw file on the logger and its dumps on the phone.
  Future<void> delete(LoggerApi api, LogFile file) async {
    await api.deleteFile(file.name);
    final names = [for (final f in DumpFormat.values) dumpName(file, f)];
    await downloads.delete(names);
    for (final n in names) {
      final cache = await _cached(n);
      if (await cache.exists()) await cache.delete();
    }
  }

  /// The dumps of this file already in Downloads.
  Future<Set<DumpFormat>> saved(LogFile file) async {
    final present = await downloads.list();
    return {
      for (final f in DumpFormat.values)
        if (present.contains(dumpName(file, f))) f
    };
  }

  /// One page of records of the raw file, read from `offset` (bytes): the
  /// records and the offset of the next page; nothing is stored on the phone.
  Future<({List<Object> records, int next, bool end})> page(
      LoggerApi api, LogFile file, int offset, int length) async {
    final bytes =
        await api.readFile(file.name, start: offset, end: offset + length - 1);
    final data = <int>[];
    await for (final chunk in bytes) {
      data.addAll(chunk);
    }
    final end = data.length < length;
    // Up to the last complete line; the rest starts the next page.
    final lastNewline = end ? data.length : data.lastIndexOf(0x0A) + 1;
    final text =
        utf8.decode(data.sublist(0, lastNewline), allowMalformed: true);
    final records = <Object>[];
    for (final line in const LineSplitter().convert(text)) {
      final item = parseLine(line);
      if (item != null) records.add(item);
    }
    return (records: records, next: offset + lastNewline, end: end);
  }
}
