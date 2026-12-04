import 'package:material_ui/material_ui.dart';
import 'package:flutter_test/flutter_test.dart';

import 'support/app_harness.dart';

void main() {
  testWidgets(
      'OCULUS: the header, three pages in English, the dashboard shows the logger',
      (tester) async {
    final app = await AppHarness.start(tester);
    final logger = app.logger;

    expect(find.text('OCULUS'), findsOneWidget);
    for (final tooltip in [
      'Stop reading',
      'Save dump (CSV / JSON)',
      'Send',
      'Info'
    ]) {
      expect(find.byTooltip(tooltip), findsOneWidget);
    }
    for (final label in ['Dashboard', 'Files & stream', 'Service']) {
      expect(find.widgetWithText(NavigationDestination, label), findsOneWidget);
    }
    expect(find.text('Healthy · recording'), findsOneWidget);
    await tester.scrollUntilVisible(find.text('612'), 300);
    expect(find.text('Bus hat0'), findsOneWidget);
    await tester.scrollUntilVisible(find.text('Auto'), 300);
    expect(find.text('Auto'), findsOneWidget);
    await tester.scrollUntilVisible(find.text('12345.65 h'), 300);
    expect(find.text('TESTVIN0123456789'), findsOneWidget);

    await tester.tap(find.byTooltip('Info'));
    await tester.pumpAndSettle();
    expect(find.text('Quick guide'), findsOneWidget);
    await tester.tap(find.text('Close'));
    await tester.pumpAndSettle();

    await app.page('Service');
    expect(find.text('Run self-test'), findsOneWidget);
    expect(find.text('Change mode'), findsOneWidget);

    // The generator panel (mode "bench": one generator, on bus B): a command
    // goes to the logger with its bus, and into the journal.
    await tester.scrollUntilVisible(find.text('Generator commands'), 300);
    await tester.scrollUntilVisible(
        find.widgetWithText(OutlinedButton, 'Cut'), 300);
    await app.tapAndWait(find.widgetWithText(OutlinedButton, 'Cut'));
    expect(logger.requests,
        contains('POST /emulator {"target":"bus","cmd":"bus cut","bus":"B"}'));
    expect(find.textContaining('bus cut'), findsOneWidget);
    await tester.scrollUntilVisible(find.text('Logger token'), 300);
    expect(find.text('Logger token'), findsOneWidget);
    expect(find.text('Logger address'), findsOneWidget);
    expect(find.textContaining('192.168.50.1'), findsWidgets);

    // No Russian anywhere on the screens.
    final russian = RegExp('[\u0400-\u04FF]');
    for (final widget in tester.widgetList<Text>(find.byType(Text))) {
      expect(russian.hasMatch(widget.data ?? ''), isFalse, reason: widget.data);
    }

    await app.stop();
  });
}
