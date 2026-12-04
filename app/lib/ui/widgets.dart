import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import 'theme.dart';

/// A card of the screen: light grey, rounded, a blue title.
class Panel extends StatelessWidget {
  const Panel({super.key, this.title, this.trailing, required this.children});

  final String? title;
  final Widget? trailing;
  final List<Widget> children;

  @override
  Widget build(BuildContext context) => Container(
        margin: const EdgeInsets.only(bottom: 14),
        padding: const EdgeInsets.fromLTRB(20, 16, 20, 18),
        decoration: BoxDecoration(
            color: Palette.tile, borderRadius: BorderRadius.circular(20)),
        child:
            Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
          if (title != null)
            Padding(
              padding: const EdgeInsets.only(bottom: 12),
              child: Row(children: [
                Expanded(
                    child: Text(title!,
                        style: Theme.of(context).textTheme.titleMedium)),
                if (trailing != null) trailing!,
              ]),
            ),
          ...children,
        ]),
      );
}

/// A large number with its label under it.
class BigValue extends StatelessWidget {
  const BigValue(this.value, this.label, {super.key, this.color});

  final String value;
  final String label;
  final Color? color;

  @override
  // The number shrinks to its column rather than run into the next one.
  Widget build(BuildContext context) => Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          FittedBox(
            fit: BoxFit.scaleDown,
            alignment: Alignment.centerLeft,
            child: Text(value,
                maxLines: 1,
                style: TextStyle(
                    fontSize: 32,
                    fontWeight: FontWeight.w600,
                    color: color ?? Palette.text,
                    fontFeatures: const [FontFeature.tabularFigures()])),
          ),
          Text(label,
              style: const TextStyle(fontSize: 15, color: Palette.text3)),
        ],
      );
}

/// A labelled horizontal bar, 0..1.
class MeterBar extends StatelessWidget {
  const MeterBar(
      {super.key,
      required this.label,
      required this.fraction,
      required this.text,
      this.color});

  final String label;
  final double fraction;
  final String text;
  final Color? color;

  @override
  Widget build(BuildContext context) {
    final f = fraction.isNaN ? 0.0 : fraction.clamp(0.0, 1.0);
    return Padding(
      padding: const EdgeInsets.only(bottom: 12),
      child: Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
        // Label and value share the line and wrap rather than overflow.
        Row(crossAxisAlignment: CrossAxisAlignment.end, children: [
          Expanded(
              flex: 3,
              child: Text(label,
                  style: const TextStyle(fontSize: 16, color: Palette.text2))),
          const SizedBox(width: 8),
          Expanded(
            flex: 2,
            child: Text(text,
                textAlign: TextAlign.right,
                style: const TextStyle(
                    fontSize: 16,
                    fontWeight: FontWeight.w600,
                    fontFeatures: [FontFeature.tabularFigures()])),
          ),
        ]),
        const SizedBox(height: 6),
        ClipRRect(
          borderRadius: BorderRadius.circular(6),
          child: LinearProgressIndicator(
            value: f,
            minHeight: 12,
            backgroundColor: Palette.paleFill,
            color: color ?? Palette.blue,
          ),
        ),
      ]),
    );
  }
}

/// A line of values over time, newest at the right, filled under the line.
class Sparkline extends StatelessWidget {
  const Sparkline(
      {super.key,
      required this.values,
      this.height = 110,
      this.color = Palette.blue});

  final List<double> values;
  final double height;
  final Color color;

  @override
  Widget build(BuildContext context) => SizedBox(
      height: height,
      child: CustomPaint(
          painter: _SparklinePainter(values, color), size: Size.infinite));
}

class _SparklinePainter extends CustomPainter {
  _SparklinePainter(this.values, this.color);

  final List<double> values;
  final Color color;

  @override
  void paint(Canvas canvas, Size size) {
    final grid = Paint()
      ..color = Palette.line.withValues(alpha: 0.5)
      ..strokeWidth = 1;
    for (var i = 0; i <= 3; i++) {
      final y = size.height * i / 3;
      canvas.drawLine(Offset(0, y), Offset(size.width, y), grid);
    }
    if (values.length < 2) return;
    final top = math.max(values.reduce(math.max), 1.0) * 1.15;
    final dx = size.width / (values.length - 1);
    final line = Path();
    for (var i = 0; i < values.length; i++) {
      final p = Offset(i * dx, size.height * (1 - values[i] / top));
      i == 0 ? line.moveTo(p.dx, p.dy) : line.lineTo(p.dx, p.dy);
    }
    final area = Path.from(line)
      ..lineTo(size.width, size.height)
      ..lineTo(0, size.height)
      ..close();
    canvas.drawPath(area, Paint()..color = color.withValues(alpha: 0.14));
    canvas.drawPath(
        line,
        Paint()
          ..color = color
          ..style = PaintingStyle.stroke
          ..strokeWidth = 2.5
          ..strokeJoin = StrokeJoin.round);
  }

  @override
  bool shouldRepaint(covariant _SparklinePainter oldDelegate) => true;
}

/// Shows an error of a command at the bottom of the screen.
void showMessage(BuildContext context, String text, {bool error = false}) {
  ScaffoldMessenger.of(context).showSnackBar(SnackBar(
    content: Text(text),
    backgroundColor: error ? Palette.alarm : Palette.text2,
  ));
}
