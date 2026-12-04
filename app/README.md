# OCULUS

The Android companion app of the CAN logger (`canlog-recorder`). It talks to
the logger over its token-protected HTTP API (JSON, the token in `X-Token`)
and shows:

- **Dashboard**: the health of the system, one card per recording port
  (traffic, state, bitrate: Auto or fixed, per port), the generators or
  replay when the mode records nothing, the recording, VIN and engine-hours
  requests, the logger's events.
- **Files & stream**: the raw files on the logger (view, save as CSV/JSON
  to Downloads, send, delete, replay onto the bus in a mode with replay
  ports), the replay progress, and the live frame stream.
- **Service**: self-test, the device mode (from the modes the logger lists)
  and the generator scenario, commands to the running generators, the token,
  the logger address, where requests go.

The interface names, modes and scenarios all come from the logger
(`GET /status`); the app hard-codes none of them.

## Build

Use the project's pinned Flutter SDK (`ci/ci.yaml`, `flutter.bin_dir` and
`flutter.version`):

```sh
cd app
~/flutter-canlog/bin/flutter pub get --enforce-lockfile
~/flutter-canlog/bin/flutter build apk --debug
```

## Test

The same commands as the CI gates `ci/gates/10-format.sh` and
`ci/gates/70-app.sh`:

```sh
cd app
~/flutter-canlog/bin/dart format --output=none --set-exit-if-changed lib test
~/flutter-canlog/bin/flutter analyze --fatal-infos
~/flutter-canlog/bin/flutter test --reporter expanded
```

The widget tests run the whole app against a stand-in logger, a real HTTP
server on 127.0.0.1 (`test/support/fake_logger.dart`).

## Defaults

Every tunable value is in `assets/`, read strictly (all keys required,
unknown keys rejected):

- `assets/defaults.yaml`: the logger's access-point address (also the
  initial logger address of the settings), the HTTP port, poll periods,
  link timeouts, the replay speeds offered;
- `assets/bench_commands.yaml`: the buttons of the generator command panel;
- `assets/j1939.yaml`: the J1939 database, a copy of `config/j1939.yaml`.

What the user changes (logger address, token, request destination) is kept
on the phone. The app tries the address of the settings first, then the
logger's own access point.
