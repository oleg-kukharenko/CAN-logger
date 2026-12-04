import 'package:canlog_app/app_defaults.dart';
import 'package:canlog_app/bench_commands.dart';
import 'package:canlog_app/j1939/database.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';

/// The files main() loads at start, through the asset bundle exactly as on
/// the phone: an asset missing from pubspec.yaml stops the app before its
/// first frame (it happened, 30.11).
void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  test('every asset main() reads is in the bundle and valid', () async {
    expect(
        () async => AppDefaults.parse(
            await rootBundle.loadString(AppDefaults.assetPath)),
        returnsNormally);
    final db = J1939Database.parse(
        await rootBundle.loadString(J1939Database.assetPath));
    expect(db.pgn(65253)?.name, 'HOURS');
    final bench = BenchCommands.parse(
        await rootBundle.loadString(BenchCommands.assetPath));
    expect(bench.groups.map((g) => g.title), contains('Engine'));
  });

  test('bench commands: unknown keys and targets are refused', () {
    const ok = 'journal: 5\ngroups:\n  - title: A\n    commands:\n'
        '      - {label: L, target: bus, cmd: bus cut}\n';
    expect(
        BenchCommands.parse(ok).groups.single.commands.single.cmd, 'bus cut');
    expect(() => BenchCommands.parse(ok.replaceFirst('bus,', 'gen,')),
        throwsFormatException);
    expect(() => BenchCommands.parse('$ok  - title: B\n    commands: []\n'),
        throwsFormatException);
    expect(() => BenchCommands.parse('${ok}extra: 1\n'), throwsFormatException);
  });
}
