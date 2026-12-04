import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import 'theme.dart';

/// The OCULUS mark: an oscilloscope / cardiogram trace in a circle — flat at
/// both edges, one spike up and one spike down in the middle. Pale blue.
class OculusLogo extends StatelessWidget {
  const OculusLogo({super.key, this.size = 40});

  final double size;

  @override
  Widget build(BuildContext context) => SizedBox.square(
      dimension: size, child: CustomPaint(painter: OculusLogoPainter()));
}

class OculusLogoPainter extends CustomPainter {
  OculusLogoPainter(
      {this.fill = Palette.paleFill, this.ink = Palette.paleBlue});

  final Color fill;
  final Color ink;

  @override
  void paint(Canvas canvas, Size size) {
    final r = math.min(size.width, size.height) / 2;
    final c = Offset(size.width / 2, size.height / 2);
    final stroke = r * 0.11;
    canvas.drawCircle(c, r, Paint()..color = fill);
    canvas.drawCircle(
        c,
        r - stroke / 2,
        Paint()
          ..color = ink
          ..style = PaintingStyle.stroke
          ..strokeWidth = stroke * 0.8);
    // The trace, in units of the radius from the centre: flat, a sharp spike
    // up, a deeper one down, back to flat — like a QRS complex.
    const points = [
      Offset(-0.78, 0.0),
      Offset(-0.26, 0.0),
      Offset(-0.12, -0.56),
      Offset(0.04, 0.48),
      Offset(0.17, 0.0),
      Offset(0.78, 0.0),
    ];
    final path = Path()
      ..moveTo(c.dx + points.first.dx * r, c.dy + points.first.dy * r);
    for (final p in points.skip(1)) {
      path.lineTo(c.dx + p.dx * r, c.dy + p.dy * r);
    }
    canvas.drawPath(
        path,
        Paint()
          ..color = Palette.blue.withValues(alpha: 0.55)
          ..style = PaintingStyle.stroke
          ..strokeWidth = stroke
          ..strokeCap = StrokeCap.round
          ..strokeJoin = StrokeJoin.round);
  }

  @override
  bool shouldRepaint(covariant OculusLogoPainter oldDelegate) =>
      oldDelegate.fill != fill || oldDelegate.ink != ink;
}
