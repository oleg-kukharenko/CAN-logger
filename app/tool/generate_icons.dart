// Renders the launcher icon of OCULUS from the same painter as the logo in
// the header (lib/ui/logo.dart), so the two never differ.
//
//   flutter test tool/generate_icons.dart
//
// Writes android/app/src/main/res/mipmap-*/ic_launcher.png; commit them.
import 'dart:io';
import 'dart:ui' as ui;

import 'package:canlog_app/ui/logo.dart';
import 'package:canlog_app/ui/theme.dart';
import 'package:material_ui/material_ui.dart';
import 'package:flutter_test/flutter_test.dart';

const _sizes = {
  'mdpi': 48,
  'hdpi': 72,
  'xhdpi': 96,
  'xxhdpi': 144,
  'xxxhdpi': 192
};

void main() {
  test('render the launcher icons', () async {
    for (final entry in _sizes.entries) {
      final size = entry.value.toDouble();
      final recorder = ui.PictureRecorder();
      final canvas = Canvas(recorder);
      // A white disc under the mark: it reads on any wallpaper.
      canvas.drawCircle(Offset(size / 2, size / 2), size / 2,
          Paint()..color = Palette.background);
      final inset = size * 0.04;
      canvas.translate(inset, inset);
      OculusLogoPainter()
          .paint(canvas, Size(size - 2 * inset, size - 2 * inset));
      final image =
          await recorder.endRecording().toImage(entry.value, entry.value);
      final png = await image.toByteData(format: ui.ImageByteFormat.png);
      final file =
          File('android/app/src/main/res/mipmap-${entry.key}/ic_launcher.png');
      await file.writeAsBytes(png!.buffer.asUint8List());
    }
  });
}
