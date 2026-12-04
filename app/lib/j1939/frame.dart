/// One line of a logger's raw file: a CAN frame or a marker of the logger.
///
///   (1764257400.123456) rec0 18FEE500#81C40300FFFFFFFF      a frame (candump -l)
///   # (1764257400.123456) canlog request id=1 kind=hours    a marker
library;

class CanFrame {
  const CanFrame({
    required this.timeUs,
    required this.interface,
    required this.id,
    required this.extended,
    required this.remote,
    required this.data,
  });

  final int timeUs; // microseconds since the epoch, the Pi's clock
  final String interface;
  final int id; // 29-bit or 11-bit, without flags
  final bool extended;
  final bool remote;
  final List<int> data;

  /// J1939: PGN, destination folded in for PDU1 (PF < 240).
  int get pgn {
    if (!extended) return -1;
    final pf = (id >> 16) & 0xFF;
    final dp = (id >> 24) & 0x3;
    final base = (dp << 16) | (pf << 8);
    return pf < 240 ? base : base | ((id >> 8) & 0xFF);
  }

  int get sourceAddress => extended ? id & 0xFF : -1;
  int get priority => extended ? (id >> 26) & 0x7 : -1;

  /// PDU1: the destination address; PDU2 is to everyone (0xFF).
  int get destination {
    if (!extended) return -1;
    final pf = (id >> 16) & 0xFF;
    return pf < 240 ? (id >> 8) & 0xFF : 0xFF;
  }

  String get idHex =>
      id.toRadixString(16).toUpperCase().padLeft(extended ? 8 : 3, '0');
  String get dataHex => remote
      ? 'R'
      : data
          .map((b) => b.toRadixString(16).toUpperCase().padLeft(2, '0'))
          .join(' ');
  DateTime get time => DateTime.fromMicrosecondsSinceEpoch(timeUs);
}

class Marker {
  const Marker({required this.timeUs, required this.text});
  final int timeUs;
  final String text;
}

/// Parses one line; null for an empty or malformed line.
Object? parseLine(String line) {
  final s = line.trim();
  if (s.isEmpty) return null;
  if (s.startsWith('#')) {
    final m = _marker.firstMatch(s);
    return m == null
        ? null
        : Marker(timeUs: _micros(m.group(1)!, m.group(2)!), text: m.group(3)!);
  }
  final m = _frame.firstMatch(s);
  if (m == null) return null;
  final idText = m.group(4)!;
  final payload = m.group(5)!;
  final remote = payload.startsWith('R');
  final bytes = <int>[];
  if (!remote) {
    for (var i = 0; i + 1 < payload.length; i += 2) {
      bytes.add(int.parse(payload.substring(i, i + 2), radix: 16));
    }
  }
  return CanFrame(
    timeUs: _micros(m.group(1)!, m.group(2)!),
    interface: m.group(3)!,
    id: int.parse(idText, radix: 16),
    extended: idText.length == 8,
    remote: remote,
    data: bytes,
  );
}

final _frame = RegExp(
    r'^\((\d+)\.(\d{6})\) (\S+) ([0-9A-Fa-f]{3}|[0-9A-Fa-f]{8})#(R\d*|[0-9A-Fa-f]*)$');
final _marker = RegExp(r'^# \((\d+)\.(\d{6})\) canlog (.*)$');

int _micros(String seconds, String micros) =>
    int.parse(seconds) * 1000000 + int.parse(micros);
