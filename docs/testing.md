# Testing

What is checked automatically, what was checked on the bench, and what was not checked.

## Automated: `ci/run.sh`

One command runs every gate; a change is finished only when all of them pass. GitHub Actions runs
the same script without the Pi gate (`.github/workflows/ci.yml`).

| Gate | What it checks |
| --- | --- |
| `10-format` | `clang-format` for the project's C++, `dart format` for the app |
| `20-lint` | `shellcheck`, `yamllint`, syntax of the Python helpers |
| `30-build-test` | build of everything with `-Wall -Wextra -Werror`, unit tests |
| `40-sanitize` | the same tests under AddressSanitizer and UndefinedBehaviorSanitizer |
| `45-integration` | logger and emulator against virtual CAN buses (`vcan`) on the host |
| `50-static` | `clang-tidy` and `cppcheck` |
| `60-config` | the shipped settings are accepted, broken ones are rejected; no tunable values in the program sources |
| `65-deploy` | systemd unit templates are completely filled from the settings |
| `70-app` | `flutter analyze --fatal-infos`, `flutter test`, debug APK build |
| `80-pi` | copies the sources to the Raspberry Pi, builds and runs the unit tests there (armv7l); running services and CAN ports are not touched |

`ci/run.sh --no-pi` skips the Pi gate and reports INCOMPLETE (exit code 3).

### What the tests cover

- **Settings:** every key of every file, wrong types, values out of range, unknown and repeated
  keys; cross-checks between files in gate `60-config` (the app's copy of the J1939 database
  equals `config/j1939.yaml`; the VIN pace of the app's bench commands equals the emulator's
  answer packet gap).
- **Logger units:** candump line format, file naming and rotation, recovery markers after a
  power loss, archive policy (compression, digests, removal for space), requests on a virtual bus
  (answers, NACK, refusal without a bitrate, next PGN of a kind), bitrate detector (always
  listen-only, silent bus), HTTP API (authentication, every endpoint, error
  answers), clock keeping, recording on/off across restarts.
- **Libraries in C:** bitrate plausibility rules, J1939 request, BAM and RTS/CTS reception, NACK,
  timeouts.
- **Emulator:** settings, generated payloads, ISO-TP segmentation and flow control, OBD-II
  answers.
- **Integration (virtual CAN):** the emulator's traffic and ECU answers as the logger sees them;
  requests end to end; recording of two buses with different traffic and of a silent bus next to
  a busy one; generator mode run by the logger; replay across a `vxcan` pair; the HTTP API.
- **App:** settings defaults, API client against a fake logger, CSV/JSON export, assets (load,
  unknown keys refused), main screens.

Counts at the time of publication: 199 C++ test cases (doctest), 15 C tests, 48 app tests.

## Bench

The bench is the device itself: a loop cable joins the CAN 1 and CAN 2 connectors, so buses A
and B form one bus with four nodes; both terminators are on bus B, at the two ends of that bus
([photo](img/prototype-bench-loop.jpg)), the generator (`bus-gen` + `ecu-sim`) runs on one side and the logger on the other. The
generator is the project's own emulator; it sends J1939 traffic at 250 or 500 kbit/s and answers
requests as an engine ECU.

| Test | Result | Report |
| --- | --- | --- |
| I2: bitrate detection, 250 and 500 kbit/s, 10 runs each | 20 of 20 correct, no frame recorded before detection, no frame sent by the recording port | [tests/I2-bitrate.md](tests/I2-bitrate.md) |
| Operating modes: logger on one and two buses, generator on two buses, bench | every mode switched through the API, ports up one after another, generators running (bus B ~200 frames/s, error-active); recording and requests not checked: the loop cable was not in place (bus A without a partner) | [tests/modes.md](tests/modes.md) |
| Replay of a recording onto bus B, captured on bus B and compared | 2552 of 2552 frames, same identifiers and data in order, 0 failed; duration 12.935 / 12.939 s; gap deviation median 0.65 ms, p95 1.4 ms, max 6.8 ms | [tests/replay.md](tests/replay.md) |
| Generator driving an external CAN device (ESP32-S3 bus adapter of another project) | 197–199 frames/s received, 0 errors, requests answered | [tests/external-adapter.md](tests/external-adapter.md) |
| Requests: engine hours, VIN (RTS/CTS, 3 packets), distance | answered and decoded | app self-test, bench |
| Long recording at about 200 frames/s | no frames lost by the writer | app dashboard on the bench (observed, not a formal test) |

Bench scripts live in `tests/bench/`; they read their settings from `tests/bench/bench.yaml`.

## Not tested

- Recording on vehicles: the device is verified on the bench only.
- Two electrically separate buses on the hardware (on the bench the two sides are joined; two
  separate buses were tested on virtual CAN).
- Bitrates other than 250 and 500 kbit/s; CAN FD (not supported by the MCP2515).
- Long-term power-loss behaviour beyond the unit tests of the recovery markers.
- The LTE variant (exists only in the enclosure model).
