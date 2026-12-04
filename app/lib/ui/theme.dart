import 'package:material_ui/material_ui.dart';

/// The palette of the application: white
/// background, blue for titles, actions and "all is well", pale blue fills
/// and lines, light grey tiles, terracotta only for alarms.
abstract final class Palette {
  static const background = Color(0xFFFFFFFF);
  static const paleFill = Color(0xFFDEEAF6);
  static const tile = Color(0xFFF4F5F7);
  static const line = Color(0xFF9CC2E5);
  static const blue = Color(0xFF2E74B5);
  static const paleBlue = Color(0xFF8FB8DE); // the logo
  static const alarm = Color(0xFFB5583C);
  static const warning = Color(0xFFC9932B);
  static const text = Color(0xFF111111);
  static const text2 = Color(0xFF4A4F57);
  static const text3 = Color(0xFF7A7F87);
  static const brand = Color(0xFF5F646C);
}

/// Large, readable type: the phone is read at arm's length on a test drive.
ThemeData oculusTheme() {
  const scheme = ColorScheme.light(
    primary: Palette.blue,
    onPrimary: Colors.white,
    secondary: Palette.alarm,
    onSecondary: Colors.white,
    // Tonal buttons and chips: the pale blue fill, never the alarm colour.
    secondaryContainer: Palette.paleFill,
    onSecondaryContainer: Palette.blue,
    surface: Palette.background,
    onSurface: Palette.text,
    onSurfaceVariant: Palette.text2,
    surfaceContainerHighest: Palette.tile,
    surfaceContainerLow: Palette.background,
    surfaceContainer: Palette.tile,
    surfaceContainerHigh: Palette.tile,
    outline: Palette.text2,
    outlineVariant: Palette.line,
    error: Palette.alarm,
    onError: Colors.white,
  );
  const body = TextStyle(fontSize: 18, height: 1.35, color: Palette.text);
  return ThemeData(
    colorScheme: scheme,
    useMaterial3: true,
    scaffoldBackgroundColor: Palette.background,
    appBarTheme: const AppBarTheme(
        backgroundColor: Palette.background,
        surfaceTintColor: Colors.transparent),
    textTheme: const TextTheme(
      bodyLarge: body,
      bodyMedium: body,
      bodySmall: TextStyle(fontSize: 15, color: Palette.text3),
      titleLarge: TextStyle(
          fontSize: 24, fontWeight: FontWeight.w600, color: Palette.text),
      titleMedium: TextStyle(
          fontSize: 20, fontWeight: FontWeight.w600, color: Palette.blue),
      labelLarge: TextStyle(fontSize: 18, fontWeight: FontWeight.w600),
    ),
    navigationBarTheme: NavigationBarThemeData(
      backgroundColor: Palette.tile,
      indicatorColor: Palette.paleFill,
      labelTextStyle: WidgetStateProperty.all(const TextStyle(
          fontSize: 16, fontWeight: FontWeight.w600, color: Palette.text2)),
      iconTheme: WidgetStateProperty.all(
          const IconThemeData(size: 28, color: Palette.blue)),
    ),
    filledButtonTheme: FilledButtonThemeData(
      style: FilledButton.styleFrom(
          minimumSize: const Size(64, 56),
          textStyle: const TextStyle(fontSize: 18, fontWeight: FontWeight.w600),
          shape:
              RoundedRectangleBorder(borderRadius: BorderRadius.circular(16))),
    ),
    outlinedButtonTheme: OutlinedButtonThemeData(
      style: OutlinedButton.styleFrom(
          minimumSize: const Size(64, 56),
          textStyle: const TextStyle(fontSize: 18, fontWeight: FontWeight.w600),
          side: const BorderSide(color: Palette.line, width: 1.5),
          shape:
              RoundedRectangleBorder(borderRadius: BorderRadius.circular(16))),
    ),
    snackBarTheme: const SnackBarThemeData(
        contentTextStyle: TextStyle(fontSize: 17, color: Colors.white),
        behavior: SnackBarBehavior.floating),
    inputDecorationTheme: const InputDecorationTheme(
      labelStyle: TextStyle(fontSize: 18),
      helperStyle: TextStyle(fontSize: 14, color: Palette.text3),
      border: OutlineInputBorder(
          borderRadius: BorderRadius.all(Radius.circular(14))),
    ),
  );
}
