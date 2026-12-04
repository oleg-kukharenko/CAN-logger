import 'dart:async';

import 'package:flutter/foundation.dart';

import 'api/logger_api.dart';
import 'api/status.dart';

/// The state of the link with the logger.
enum LinkState {
  searching, // no logger found yet
  online, // the last status is fresh
  stale, // no answer for longer than stale_after: the data is old
  lost, // no answer for longer than lost_after: searching again
  unauthorized, // a logger answered, the token is wrong
}

/// Finds the logger, polls its status, and tells the time of the
/// phone at every new connection.
///
/// The addresses are tried in order (the address the user set, then the
/// logger's own access point); the first that answers `GET /status` with
/// the right token is the logger, and is tried first next time.
class LinkController extends ChangeNotifier {
  LinkController({
    required List<String> Function() addresses,
    required LoggerApi Function(String host) connect,
    required this.pollPeriod,
    required this.staleAfter,
    required this.lostAfter,
    required this.rediscoverPeriod,
    DateTime Function()? now,
  })  : _addresses = addresses,
        _connect = connect,
        _now = now ?? DateTime.now;

  final List<String> Function() _addresses;
  final LoggerApi Function(String host) _connect;
  final Duration pollPeriod;
  final Duration staleAfter;
  final Duration lostAfter;
  final Duration rediscoverPeriod;
  final DateTime Function() _now;

  LinkState _state = LinkState.searching;
  LoggerStatus? _status;
  LoggerApi? _api;
  String? _remembered; // the address that answered last
  DateTime? _lastAnswer;
  DateTime? _lastSearch;
  String? _error;
  TimeReport? _time;
  Timer? _timer;
  bool _busy = false;
  bool _disposed = false;

  LinkState get state => _state;
  LoggerStatus? get status => _status;
  LoggerApi? get api => _api;
  String? get host => _api?.host;
  String? get error => _error; // what went wrong last, for the screen
  TimeReport? get time => _time;

  /// Frames per second of one recording port, one value per answered poll,
  /// oldest first; empty for a port the logger has not reported.
  List<double> rateHistory(String interface) =>
      List.unmodifiable(_history[interface] ?? const <double>[]);
  static const historyLength = 120;
  final _history = <String, List<double>>{};

  void start() {
    _timer ??= Timer.periodic(pollPeriod, (_) => tick());
    tick();
  }

  /// The settings changed: search again.
  void restart() {
    _drop();
    _lastSearch = null;
    _state = LinkState.searching;
    _notify();
    tick();
  }

  /// One step: search or poll. Public for tests.
  Future<void> tick() async {
    if (_busy || _disposed) return;
    _busy = true;
    try {
      if (_api == null) {
        final last = _lastSearch;
        if (last != null && _now().difference(last) < rediscoverPeriod) return;
        _lastSearch = _now();
        await _search();
      } else {
        await _poll();
      }
    } finally {
      _busy = false;
    }
  }

  Future<void> _search() async {
    final addresses = [
      if (_remembered != null) _remembered!,
      ..._addresses().where((a) => a != _remembered),
    ];
    for (final address in addresses) {
      final api = _connect(address);
      try {
        final status = await api.status();
        _api = api;
        _remembered = address;
        _accept(status);
        await _sendTime();
        return;
      } on ApiException catch (e) {
        api.close();
        if (e.code == 'unauthorized') {
          _state = LinkState.unauthorized;
          _error = '$address: ${e.message}';
          _notify();
          return;
        }
        _error = '$address: ${e.message}';
      } catch (e) {
        api.close();
        _error = '$address: no answer';
      }
    }
    if (_state != LinkState.lost) _state = LinkState.searching;
    _notify();
  }

  Future<void> _poll() async {
    try {
      _accept(await _api!.status());
    } on ApiException catch (e) {
      _error = e.message;
      if (e.code == 'unauthorized') {
        _drop();
        _state = LinkState.unauthorized;
      }
      _age();
    } catch (_) {
      _error = 'no answer';
      _age();
    }
    _notify();
  }

  void _accept(LoggerStatus status) {
    _status = status;
    // Ports of another mode are forgotten: a history is of the current one.
    final ports = {for (final b in status.buses) b.interface};
    _history.removeWhere((port, _) => !ports.contains(port));
    for (final bus in status.buses) {
      final history = _history.putIfAbsent(bus.interface, () => <double>[]);
      history.add(bus.framesPerSecond.toDouble());
      if (history.length > historyLength) history.removeAt(0);
    }
    _lastAnswer = _now();
    _state = LinkState.online;
    _error = null;
    _notify();
  }

  // Without an answer: stale, then lost and searching again.
  void _age() {
    final last = _lastAnswer;
    if (last == null) return;
    final silent = _now().difference(last);
    if (silent > lostAfter) {
      _drop();
      _state = LinkState.lost;
    } else if (silent > staleAfter) {
      _state = LinkState.stale;
    }
  }

  Future<void> _sendTime() async {
    try {
      _time = await _api!.sendTime(_now());
    } catch (_) {
      // Not fatal: the next connection tries again.
    }
  }

  void _drop() {
    _api?.close();
    _api = null;
  }

  void _notify() {
    if (!_disposed) notifyListeners();
  }

  @override
  void dispose() {
    _disposed = true;
    _timer?.cancel();
    _drop();
    super.dispose();
  }
}
