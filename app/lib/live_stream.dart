import 'dart:async';

import 'package:flutter/foundation.dart';

import 'api/logger_api.dart';
import 'j1939/database.dart';
import 'j1939/frame.dart';

/// The live stream of frames (`GET /frames`), polled while a view shows it.
class LiveStream extends ChangeNotifier {
  LiveStream(
      {required this.db,
      required this.period,
      this.keep = 200,
      this.pageSize = 100});

  final J1939Database db;
  final Duration period;
  final int keep; // rows on the screen
  final int pageSize;

  LoggerApi? _api;
  Timer? _timer;
  int _next = 0;
  bool _busy = false;
  bool _paused = false;
  String? _error;
  final _rows = <CanFrame>[];
  int received = 0;
  int recognized = 0;
  int dropped = 0;

  List<CanFrame> get rows => List.unmodifiable(_rows);
  bool get paused => _paused;
  bool get running => _timer != null;
  String? get error => _error;

  void attach(LoggerApi? api) {
    if (!identical(api, _api)) {
      _api = api;
      _next = 0;
    }
  }

  void start() {
    _timer ??= Timer.periodic(period, (_) => _poll());
    notifyListeners();
  }

  void stop() {
    _timer?.cancel();
    _timer = null;
    notifyListeners();
  }

  void togglePause() {
    _paused = !_paused;
    notifyListeners();
  }

  void clear() {
    _rows.clear();
    received = recognized = dropped = 0;
    notifyListeners();
  }

  Future<void> _poll() async {
    final api = _api;
    if (api == null || _busy || _paused) return;
    _busy = true;
    try {
      final page = await api.frames(_next, pageSize);
      _next = page.next;
      dropped += page.dropped;
      for (final line in page.lines) {
        final item = parseLine(line);
        if (item is! CanFrame) continue;
        received++;
        if (db.pgn(item.pgn) != null) recognized++;
        _rows.insert(0, item);
      }
      if (_rows.length > keep) _rows.removeRange(keep, _rows.length);
      _error = null;
    } on ApiException catch (e) {
      _error = e.message;
    } catch (_) {
      _error = 'No answer from the logger';
    } finally {
      _busy = false;
      // A poll under way when the stream was disposed tells no one.
      if (!_disposed) notifyListeners();
    }
  }

  bool _disposed = false;

  @override
  void dispose() {
    _disposed = true;
    _timer?.cancel();
    super.dispose();
  }
}
