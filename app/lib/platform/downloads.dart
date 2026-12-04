import 'package:flutter/services.dart';

/// The phone's Downloads folder (MediaStore, android/…/MainActivity.kt): the
/// app sees and removes only the files it made.
class Downloads {
  const Downloads();

  static const _channel = MethodChannel('oculus/downloads');

  /// Copies a file of the app into Downloads under `name`, replacing one of
  /// the same name.
  Future<void> save(String path, String name, String mime) =>
      _channel.invokeMethod('save', {'path': path, 'name': name, 'mime': mime});

  Future<Set<String>> list() async =>
      ((await _channel.invokeListMethod<String>('list')) ?? const []).toSet();

  Future<int> delete(List<String> names) async =>
      (await _channel.invokeMethod<int>('delete', {'names': names})) ?? 0;
}
