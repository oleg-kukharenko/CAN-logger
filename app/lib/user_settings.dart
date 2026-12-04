import 'package:shared_preferences/shared_preferences.dart';

/// What the user sets on the Service page, kept on the phone. Starts from
/// the defaults of the application.
class UserSettings {
  UserSettings._(this._prefs, this._defaultAddress);

  static const _tokenKey = 'token';
  static const _addressKey = 'logger_address';
  static const _destinationKey = 'request_destination';

  /// J1939 addresses the requests may go to.
  static const engine = 0x00;
  static const everyone = 0xFF;

  final SharedPreferences _prefs;
  final String _defaultAddress;

  static Future<UserSettings> load({required String defaultAddress}) async =>
      UserSettings._(await SharedPreferences.getInstance(), defaultAddress);

  String get token => _prefs.getString(_tokenKey) ?? '';
  String get loggerAddress => _prefs.getString(_addressKey) ?? _defaultAddress;
  int get requestDestination => _prefs.getInt(_destinationKey) ?? engine;

  Future<void> setToken(String token) =>
      _prefs.setString(_tokenKey, token.trim());
  Future<void> setLoggerAddress(String address) =>
      _prefs.setString(_addressKey, address.trim());
  Future<void> setRequestDestination(int address) =>
      _prefs.setInt(_destinationKey, address);
}
