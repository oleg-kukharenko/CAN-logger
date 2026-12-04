import 'package:flutter/services.dart';
import 'package:yaml/yaml.dart';

/// One button of the bench panel: a line for a FIFO of the emulator.
class BenchCommand {
  const BenchCommand(
      {required this.label, required this.target, required this.cmd});

  final String label;
  final String target; // "bus" (bus-gen) or "ecu" (ecu-sim)
  final String cmd;
}

class BenchGroup {
  const BenchGroup({required this.title, required this.commands});

  final String title;
  final List<BenchCommand> commands;
}

/// The commands of the bench panel, from
/// `assets/bench_commands.yaml`. Accepted only as a whole: a missing or
/// unknown key, a wrong type or an empty list is a [FormatException].
class BenchCommands {
  const BenchCommands({required this.journal, required this.groups});

  static const assetPath = 'assets/bench_commands.yaml';
  static const targets = {'bus', 'ecu'};

  final int journal; // lines of the journal of sent commands
  final List<BenchGroup> groups;

  static Future<BenchCommands> load(AssetBundle bundle) async =>
      parse(await bundle.loadString(assetPath));

  static BenchCommands parse(String text) {
    final root = _map(loadYaml(text), 'file');
    _only(root, {'journal', 'groups'}, 'file');
    final journal = root['journal'];
    if (journal is! int || journal < 1) {
      throw const FormatException('journal: expected a positive integer');
    }
    final groups = <BenchGroup>[];
    for (final (i, g) in _list(root['groups'], 'groups').indexed) {
      final path = 'groups[$i]';
      final group = _map(g, path);
      _only(group, {'title', 'commands'}, path);
      final commands = <BenchCommand>[];
      for (final (j, c) in _list(group['commands'], '$path.commands').indexed) {
        final at = '$path.commands[$j]';
        final command = _map(c, at);
        _only(command, {'label', 'target', 'cmd'}, at);
        final target = _text(command['target'], '$at.target');
        if (!targets.contains(target)) {
          throw FormatException('$at.target: expected one of $targets');
        }
        commands.add(BenchCommand(
            label: _text(command['label'], '$at.label'),
            target: target,
            cmd: _text(command['cmd'], '$at.cmd')));
      }
      groups.add(BenchGroup(
          title: _text(group['title'], '$path.title'), commands: commands));
    }
    return BenchCommands(journal: journal, groups: groups);
  }

  static YamlMap _map(Object? node, String path) {
    if (node is YamlMap) return node;
    throw FormatException('$path: expected a section of keys');
  }

  static List<Object?> _list(Object? node, String path) {
    if (node is YamlList && node.isNotEmpty) return node;
    throw FormatException('$path: expected a non-empty list');
  }

  static String _text(Object? node, String path) {
    if (node is String && node.trim().isNotEmpty) return node;
    throw FormatException('$path: expected a text');
  }

  static void _only(YamlMap map, Set<String> keys, String path) {
    for (final key in keys) {
      if (!map.containsKey(key)) throw FormatException('$path.$key: missing');
    }
    for (final key in map.keys) {
      if (!keys.contains(key)) {
        throw FormatException('$path.$key: unknown key');
      }
    }
  }
}
