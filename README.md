# CAN logger and bench generator for Raspberry Pi

A two-bus CAN device on a Raspberry Pi Zero 2 W that works either as a J1939 data
logger or as a bench traffic generator with an ECU simulator, controlled from an Android app.

![CI](https://github.com/oleg-kukharenko/CAN-logger/actions/workflows/ci.yml/badge.svg)
![License](https://img.shields.io/badge/license-Apache--2.0-blue)

![Render of the enclosure model](docs/img/hardware-hero.jpg)

> **Status:** working prototype, verified on a bench: the device's two buses are joined by a
> cable, the generator drives one side and the logger records the other. It has not been
> qualified on vehicles. This repository is published as is, as a portfolio project; see
> [Support](#support).

## What it does

- **Logs one or two CAN buses** in listen-only mode to rotating, zstd-compressed files in the
  `candump` text format, with kernel timestamps and markers for bitrate, losses and bus errors.
- **Finds the bus bitrate by itself, per bus, without transmitting:** it tries 250 and 500 kbit/s
  and accepts a bitrate only after a run of plausible J1939 frames.
- **Asks the vehicle for a few values** (engine hours, VIN, distance) with J1939 requests
  (PGN 59904 only), answers in one frame, BAM or RTS/CTS.
- **Generates vehicle traffic on both buses** and answers J1939 requests like an engine ECU, to test other CAN devices on a desk; the traffic is described in YAML.
- **Replays its own recordings onto a bus** with the original timing, faster or slower, once or
  in a loop, with an interface mapping (bench only): a drive recorded once becomes repeatable
  test traffic for another device.
- **Runs in a mode chosen in YAML** (logger on one bus, logger on two buses, generator on two
  buses, bench: generator on one bus and logger on the other, or replay), and the mode can be
  switched from the phone.
- **Android app (Flutter):** device health, live traffic and bus load, start/stop, requests,
  recordings with J1939 decoding, CSV/JSON export, replay, self-test, mode switch.

## Results

| Metric | Value | How measured |
| --- | --- | --- |
| Bitrate detection, 250 kbit/s | 10 of 10 correct, 0.45–0.8 s | bench test I2, [docs/tests/I2-bitrate.md](docs/tests/I2-bitrate.md) |
| Bitrate detection, 500 kbit/s | 10 of 10 correct, 1.5–2.3 s | same test |
| Frames written before the bitrate is known | 0 | same test |
| Frames sent by the recording port | 0 | same test (`tx_packets` of the port) |
| Wrong-bitrate frames that look like J1939 | 5 of 3008 (right bitrate: 590 of 590) | bench, MCP2515 in listen-only mode |
| Bench traffic recorded | about 200 frames/s, 10 % bus load at 250 kbit/s | app dashboard on the bench (observed, not a formal test) |
| Requests answered on the bench | engine hours, VIN (RTS/CTS, 3 packets), distance | bench, ECU simulator |
| Replay of a recording (2552 frames) | 2552 of 2552 in order; gap deviation median 0.65 ms, p95 1.4 ms | bench, [docs/tests/replay.md](docs/tests/replay.md) |
| Mode switch through the API | every mode; ports up one after another, generators running | bench, [docs/tests/modes.md](docs/tests/modes.md) |
| External CAN device driven by the generator | 197–199 frames/s received, 0 errors, requests answered | bench, [docs/tests/external-adapter.md](docs/tests/external-adapter.md) |
| Automated tests | 199 C++ test cases, 15 C tests, 48 app tests | counted in the source tree |
| Battery life | over 4 h measured on a worn pack; about 10 h estimated | prototype, 4S 18650 pack |

## Architecture

```mermaid
flowchart LR
  subgraph Pi["Raspberry Pi Zero 2 W"]
    REC["canlog-recorder (C++)<br/>recording, bitrate detection,<br/>J1939 requests, replay,<br/>HTTP API, mode control"]
    GEN["bus-gen (C)<br/>traffic generator"]
    ECU["ecu-sim (C)<br/>ECU simulator"]
    FILES[("logs: candump text,<br/>zstd")]
    REC --> FILES
    REC -. starts and stops .-> GEN
    REC -. starts and stops .-> ECU
  end
  subgraph Buses["Two CAN buses, two controllers each (MCP2515)"]
    A["bus A: hat0 + modb"]
    B["bus B: hat1 + moda"]
  end
  REC <--> A
  REC <--> B
  GEN --> A
  GEN --> B
  ECU <--> A
  ECU <--> B
  APP["OCULUS app (Flutter, Android)"] <-- "HTTP + token over Wi-Fi" --> REC
```

- **Logger** (`logger/`, C++20): a receiving thread that polls every recorded port (each with its
  own bitrate detection) and merges their frames in time order, a bounded queue to a writer
  thread, rotation and compression, request windows on a separate controller, an HTTP API for the
  app. It is also the control plane: it brings the CAN ports up one after another and runs the
  generator programs of the selected mode. Details: [docs/architecture.md](docs/architecture.md).
- **Emulator** (`emulator/`, C): `bus-gen` sends the vehicle message stream, `ecu-sim` answers
  J1939 requests and acknowledges frames; both read the same YAML file.
  [emulator/README.md](emulator/README.md).
- **App** (`app/`, Flutter): talks to the HTTP API over the device's Wi-Fi.
  [app/README.md](app/README.md).
- **Hardware** (`hardware/`): OpenSCAD model of the enclosure and the internal layout, panel
  drilling templates, renders. [hardware/README.md](hardware/README.md), wiring in
  [docs/hardware.md](docs/hardware.md).

## Operating modes

| Mode | Bus A (`hat0` + `modb`) | Bus B (`hat1` + `moda`) | App |
| --- | --- | --- | --- |
| `logger-1` | recording (listen-only) + J1939 requests | not used | yes |
| `logger-2` | recording + J1939 requests | recording (listen-only) | yes |
| `generator-2` | generator + ECU simulator | generator + ECU simulator | optional |
| `bench` | recording + J1939 requests | generator + ECU simulator | yes |
| `replay` | recording + J1939 requests | replay of a recording (`moda` acknowledges) | yes |
| `replay-2` | replay (`modb` acknowledges) | replay (`moda` acknowledges) | optional |

The mode at power-on comes from `config/canlog.yaml`; the app switches it at run time (not kept
when the logger restarts). Ports, roles, bitrates and generator scenarios are all set in YAML,
so new modes need no code. The logger process stays up in every mode, so the app can always
switch back. Generator and replay modes are bench tools: never on a vehicle bus
([docs/safety.md](docs/safety.md)).

**Replay** plays a recording made by this logger (from the app's Files page or `POST /replay`):
original timing, speed 0.1–10×, once or in a loop, each recorded interface mapped to a port of
the mode. A sample recording of the bench traffic is in [examples/](examples/README.md).

### Self-contained bench: one bus with four nodes

A short cable joins the CAN 1 and CAN 2 connectors, so the two buses become one bus with four
nodes and correct termination (both terminators are on bus B). In `bench` mode the generator and
the ECU simulator drive it and the logger records it, with no vehicle and no other equipment.
This is how the logger and its link to the outside are debugged on a desk: the phone app over
Wi-Fi, or any other client of the HTTP API (a computer, a server-side collector) receives real,
known traffic. The same loop bench was used in an earlier project of the author to debug a BLE
link to a phone.

## App

OCULUS, the Android app, on the bench (generator on bus B, logger on bus A): live status and
traffic, requests answered by the ECU simulator, the live frame stream and a recording with J1939
decoding, the self-test, the mode switch and replay.

<img src="docs/screenshots/1-dashboard-health-traffic.png" alt="Dashboard: health, generators, traffic" width="200"> <img src="docs/screenshots/2-dashboard-control-requests.png" alt="Dashboard: recording control and requests" width="200"> <img src="docs/screenshots/3-files-live-stream.png" alt="Files and live stream" width="200"> <img src="docs/screenshots/4-drive-viewer-decoded.png" alt="Recording viewer with J1939 decoding" width="200">

<img src="docs/screenshots/5-service-self-test.png" alt="Self-test" width="200"> <img src="docs/screenshots/6-mode-switch.png" alt="Mode switch" width="200"> <img src="docs/screenshots/7-replay.png" alt="Replay of a recording" width="200">

The VIN is the emulator's fictional one.

## Repository layout

| Directory | What |
| --- | --- |
| `logger/` | `canlog-recorder`, the logger daemon (C++20) |
| `libs/config/` | strict YAML settings reader shared by the logger and the emulator |
| `libs/j1939req/` | J1939 request and transport-protocol state machines (C), used by the logger |
| `libs/cancore/` | the earlier bus core (C), kept with its tests as the reference for the logger's bitrate detector |
| `emulator/` | `bus-gen` and `ecu-sim` (C, with the shared C++ settings reader) |
| `app/` | OCULUS Android app (Flutter) |
| `config/` | settings: `canlog.yaml` (logger), `emulator.yaml` (generator scenarios), `j1939.yaml` (J1939 subset) |
| `deploy/` | installation on the Pi: `install.sh`, `deploy.yaml`, systemd unit templates |
| `ci/` | local CI: `run.sh` and its gates |
| `tests/` | integration test helpers and bench test scripts |
| `hardware/` | enclosure model, drilling templates, render scripts |
| `docs/` | architecture, hardware, safety, testing, FAQ, development notes, test reports |
| `third_party/` | vendored single-header libraries with pinned versions |
| `tools/` | helpers for scripts |

## Quick start (no hardware needed)

Build everything and run the unit tests in a clean container (about 5 minutes on a laptop):

```sh
git clone https://github.com/oleg-kukharenko/CAN-logger.git
cd CAN-logger
docker build -t canlog .
docker run --rm canlog          # 100% tests passed
```

On a Linux host the emulator and the logger run against virtual CAN buses; this is what the
integration tests do. See [docs/faq.md](docs/faq.md#can-i-try-it-without-a-raspberry-pi) for a
step-by-step session with `vcan`, `candump` and the HTTP API.

## Building

Host or Raspberry Pi OS (bookworm), the same commands:

```sh
sudo apt install cmake ninja-build g++ pkg-config \
     libyaml-cpp-dev libzstd-dev libsocketcan-dev
cmake --preset release && cmake --build build/release   # on the Pi add: -j 1
ctest --test-dir build/release -LE vcan                  # unit tests
```

Tested with CMake 3.25–3.28, GCC 12 (Pi) and 13 (Ubuntu 24.04). The app needs Flutter 3.50.1, JDK 17 and the Android SDK:
`cd app && flutter test && flutter build apk --debug`.

Installation on a Pi, the CAN overlays and the services: [docs/hardware.md](docs/hardware.md)
and `deploy/install.sh --help`.

## Hardware

- Raspberry Pi Zero 2 W; a 2-channel MCP2515 CAN HAT (16 MHz) on SPI0 and two MCP2515
  modules (8 MHz) on SPI1: two controllers on each bus.
- Off-the-shelf aluminium enclosure 160 × 122 × 72 mm, M12 connectors for the buses; harnesses
  to a SAE J1939 9-pin plug (bus 1) and a SAE J1962 OBD-II plug (bus 2).
- 9–36 V input through a DC/DC converter, or a 4S Li-ion pack with BMS.
- Parts cost about USD 120 at 2026 prices, about USD 140 with the LTE option
  ([bill of materials](docs/hardware.md#bill-of-materials)).

![Render of the internal layout](docs/img/hardware-open.jpg)

The renders come from the OpenSCAD model in [hardware/](hardware/README.md). The built prototype:

<img src="docs/img/prototype-bench-loop.jpg" alt="The prototype with the loop cable joining its two buses" width="420"> <img src="docs/img/prototype-inside.jpg" alt="Inside the prototype" width="300">

## Testing

- `ci/run.sh` runs 10 gates: formatting, linters, build with `-Werror`, unit tests, the same tests
  under ASan and UBSan, integration tests on virtual CAN buses, clang-tidy and cppcheck, settings
  checks, service templates, the app (analyze, tests, APK), and a build with tests on the Pi itself.
- GitHub Actions runs the same script without the Pi gate.
- Bench tests and their reports: [docs/testing.md](docs/testing.md).

## Limitations

- Verified on a bench with the project's own J1939 emulator, not qualified on vehicles. Two
  really separate buses were tested only on virtual CAN; on the bench the two sides are joined.
- Classic CAN only (MCP2515): no CAN FD. Bitrates 250 and 500 kbit/s are tried by default.
- The MCP2515 has only two receive buffers. Over 15 h of bench work (2.78 million frames, about
  200 frames/s, with builds on the Pi and mode switches) the recording controller counted 2246
  overruns (0.08 %); the counter did not grow at a steady 200 frames/s. Since then every overrun
  is a marker in the file (`lost frames=N where=controller`), so the conditions can be found.
- The HTTP API uses a token over plain HTTP: for a trusted network only.
- The LTE variant exists only in the enclosure model; the software does not use a modem.
- The J1939 database in `config/j1939.yaml` is a small public subset; decoding of
  manufacturer-specific messages is not included.
- Raspberry Pi Zero 2 W has 512 MB of RAM: building on it is slow (about 45 minutes from scratch).

## Possible extensions (not implemented)

- **DBC decoding:** decoding live frames, recordings and replayed traffic with the user's DBC file
  in the app and the logger, next to the built-in J1939 subset. The recording format and the
  decoder structure already allow it; today DBC files are used in external tools (cantools and
  similar) on the recorded files.
- **OBD-II ECU simulator:** answers to OBD-II requests (11-bit IDs, ISO-TP) on the car bus,
  so the generator can also stand in for a car.
- **LTE variant:** the enclosure model has the place and the panel cut-out for an LTE Cat-1
  module; no software support yet.

## Safety

The device connects to a vehicle network and can transmit. By default the recording controller
is listen-only; only J1939 requests (PGN 59904) are sent, from a separate controller that is up
only for the request window, at most one every 2 s. Generator mode is for the bench only. The
device has no bus terminators when connected to a vehicle and must not be used on an
unterminated bus. Read [docs/safety.md](docs/safety.md) before connecting it to anything.

## Related project

[fleetpulse](https://github.com/oleg-kukharenko/fleetpulse): driver-behaviour and vehicle
telemetry for small fleets (ESP32-S3 logger and OBD-II/J1939 adapter, Flutter app, Go backend).
Its bus adapter is tested on a bench with this device as the CAN traffic generator and ECU
simulator: [docs/tests/external-adapter.md](docs/tests/external-adapter.md).

Project page with build logs: [hackaday.io](https://hackaday.io/project/207571-two-bus-can-logger-and-bench-generator).

## FAQ and troubleshooting

[docs/faq.md](docs/faq.md). The most common points:

- **Which vehicles?** Classic-CAN J1939 buses at 250 or 500 kbit/s (trucks, buses); nothing
  make-specific is decoded. The bitrate detector accepts only J1939 frames: for an 11-bit bus
  (OBD-II on cars) set the bitrate by hand (`POST /bitrate`, or in the app); not tested on cars.
- **No frames recorded:** the bitrate was not found; check the wiring, the termination of the
  bus and the `bitrate` marker in the log.
- **Ports do not come up:** check the overlays in `/boot/firmware/config.txt` and that the
  interface names match `config/canlog.yaml`.
- **App cannot connect:** the phone must be on the same Wi-Fi as the device, with the token
  from `/data/canlog/etc/token` on the device.
- **Build runs out of memory on the Pi:** build with one job (`deploy.yaml`, `build.jobs: 1`).

## Support

This is a portfolio project published as is. It is not maintained for feature requests, and
issues and pull requests are not monitored. Questions about the code are not answered; see
[docs/faq.md](docs/faq.md).

Commercial inquiries (paid engineering work only):
[Upwork](https://www.upwork.com/freelancers/~01b961457b9b5559b1)

## License

Apache License 2.0 ([LICENSE](LICENSE), [NOTICE](NOTICE)) for the whole repository, including
`hardware/`. Third-party components: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
