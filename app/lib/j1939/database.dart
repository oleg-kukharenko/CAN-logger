import 'package:yaml/yaml.dart';

/// One SPN: `byte`..`byte+bytes-1` (1-based, little-endian), raw * scale + offset.
class SpnDef {
  const SpnDef({
    required this.spn,
    required this.name,
    required this.byte,
    required this.bytes,
    required this.scale,
    required this.offset,
    required this.unit,
  });

  final int spn;
  final String name;
  final int byte;
  final int bytes;
  final double scale;
  final double offset;
  final String unit;
}

class PgnDef {
  const PgnDef(
      {required this.pgn,
      required this.name,
      required this.title,
      required this.spns});

  final int pgn;
  final String name;
  final String title;
  final List<SpnDef> spns;
}

/// A decoded SPN of one frame.
class SpnValue {
  const SpnValue(this.def, this.value);

  final SpnDef def;
  final double? value; // null: not available (J1939-71) or beyond the frame

  String get text {
    final v = value;
    if (v == null) return 'n/a';
    final digits = def.scale >= 1 && def.offset == def.offset.roundToDouble()
        ? 0
        : (def.scale >= 0.1 ? 1 : (def.scale >= 0.01 ? 2 : 3));
    return '${v.toStringAsFixed(digits)}${def.unit.isEmpty ? '' : ' ${def.unit}'}';
  }
}

/// The J1939 database of the application (assets/j1939.yaml).
class J1939Database {
  J1939Database(this._pgns);

  static const assetPath = 'assets/j1939.yaml';

  final Map<int, PgnDef> _pgns;

  factory J1939Database.parse(String text) {
    final root = loadYaml(text);
    if (root is! YamlMap || root['pgns'] is! YamlList) {
      throw const FormatException('j1939: expected a list "pgns"');
    }
    final pgns = <int, PgnDef>{};
    for (final p in root['pgns'] as YamlList) {
      if (p is! YamlMap) {
        throw const FormatException('j1939: a PGN is not a map');
      }
      final pgn = _int(p, 'pgn');
      if (pgns.containsKey(pgn)) {
        throw FormatException('j1939: PGN $pgn appears twice');
      }
      final spns = <SpnDef>[];
      for (final s in (p['spns'] as YamlList? ?? YamlList())) {
        if (s is! YamlMap) {
          throw FormatException('j1939: PGN $pgn: an SPN is not a map');
        }
        final def = SpnDef(
          spn: _int(s, 'spn'),
          name: _string(s, 'name'),
          byte: _int(s, 'byte'),
          bytes: _int(s, 'bytes'),
          scale: _num(s, 'scale'),
          offset: _num(s, 'offset'),
          unit: s['unit'] is String ? s['unit'] as String : '',
        );
        if (def.byte < 1 ||
            def.bytes < 1 ||
            def.bytes > 4 ||
            def.byte + def.bytes - 1 > 8) {
          throw FormatException(
              'j1939: SPN ${def.spn}: bytes outside the frame');
        }
        spns.add(def);
      }
      pgns[pgn] = PgnDef(
          pgn: pgn,
          name: _string(p, 'name'),
          title: _string(p, 'title'),
          spns: spns);
    }
    return J1939Database(pgns);
  }

  static int _int(YamlMap m, String key) {
    final v = m[key];
    if (v is! int) throw FormatException('j1939: "$key" must be an integer');
    return v;
  }

  static double _num(YamlMap m, String key) {
    final v = m[key];
    if (v is! num) throw FormatException('j1939: "$key" must be a number');
    return v.toDouble();
  }

  static String _string(YamlMap m, String key) {
    final v = m[key];
    if (v is! String) throw FormatException('j1939: "$key" must be a text');
    return v;
  }

  PgnDef? pgn(int pgn) => _pgns[pgn];

  /// The SPNs of a frame of this PGN, decoded; empty for an unknown PGN.
  List<SpnValue> decode(int pgn, List<int> data) {
    final def = _pgns[pgn];
    if (def == null) return const [];
    return [
      for (final s in def.spns) SpnValue(s, _value(s, data)),
    ];
  }

  static double? _value(SpnDef s, List<int> data) {
    if (s.byte - 1 + s.bytes > data.length) return null;
    var raw = 0;
    for (var i = 0; i < s.bytes; i++) {
      raw |= data[s.byte - 1 + i] << (8 * i);
    }
    // J1939-71: the top byte above 0xFA means "error" or "not available".
    final top = (raw >> (8 * (s.bytes - 1))) & 0xFF;
    if (top > 0xFA) return null;
    return raw * s.scale + s.offset;
  }
}
