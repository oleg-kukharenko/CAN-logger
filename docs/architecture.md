# Architecture

## Components

| Component | Language | Runs on | Role |
| --- | --- | --- | --- |
| `canlog-recorder` | C++20 | Pi | recording, bitrate detection, J1939 requests, HTTP API, operating modes |
| `bus-gen` | C | Pi | vehicle message stream for the generator modes |
| `ecu-sim` | C | Pi | engine ECU simulator: answers J1939 requests, acknowledges frames |
| OCULUS | Dart / Flutter | Android phone | operator app over the HTTP API |
| `libs/config` | C++ | Pi, host | strict YAML settings reader shared by all programs |
| `libs/j1939req` | C | Pi, host | J1939 request and transport protocol state machines, used by the logger |
| `libs/cancore` | C | host (tests) | the earlier bus core, kept with its tests as the reference for the logger's bitrate detector |

Every tunable value is in YAML (`config/`); the programs contain no port names, addresses,
periods or paths, and CI gate `60-config` checks that.

## Logger data path

```mermaid
flowchart LR
  P1["CAN port A (listen-only)"] --> R1["receiver A<br/>bitrate detection,<br/>error frames"]
  P2["CAN port B (listen-only,<br/>logger-2 mode)"] --> R2["receiver B<br/>bitrate detection"]
  R1 --> M["frame merger<br/>(time order)"]
  R2 --> M
  M --> Q["frame queue"]
  M --> RING["live ring<br/>(GET /frames)"]
  Q --> W["writer thread<br/>candump text, rotation,<br/>fdatasync"]
  W --> F[("log files")]
  F --> AR["archiver thread<br/>zstd, sha256,<br/>free-space policy"]
  HTTP["HTTP API threads"] --> RQ["requester<br/>request window on<br/>a separate port"]
  RQ --> Q
  HTTP --> RING
```

- **Receivers.** Each recorded port has a receiver of its own: a `CAN_RAW` socket with kernel
  timestamps (`SO_TIMESTAMPNS`) and error frames enabled, its own bitrate detection, silence
  watch and counters. One receiving thread polls all of them. Until the bitrate of its bus is
  known, a receiver only runs bitrate detection; its frames are not recorded. Each bus is
  detected on its own, so a silent bus does not hold up the other one.
- **Merger.** Each turn the thread reads every socket and releases, sorted by kernel timestamp,
  the frames received before the turn began; later ones wait a turn, since another port may still
  hold an earlier frame. Frames of both buses go into one file in time order, each line naming its
  port.
- **Bitrate detection.** The port is brought up in listen-only mode at the first candidate bitrate
  (250, then 500 kbit/s by default). The detector settles after `detect_frames` plausible J1939
  frames in a row, moves to the next candidate after a `detect_window_ms` window without a single
  plausible frame, and cycles through the candidates until one is found. Only 29-bit data frames with EDP = 0 and
  8 bytes (3 for a request) count; anything else is treated as a bus error. This rule came from a
  bench measurement: at a wrong bitrate the MCP2515 in listen-only mode delivers corrupted
  frames without error frames.
- **Writer.** A single thread owns the files. Frames and markers go out in queue order, one line
  each, in the `candump -l` format `(seconds.microseconds) interface ID#DATA`; the logger's own
  events are comment lines `# (time) canlog TEXT`, so `canplayer` replays the files
  unchanged (readers that do not skip comment lines need them removed first). A file is closed after `rotate_size_mb` or `rotate_period_s`; `fdatasync` runs every
  `sync_period_ms`. After a power loss the next session starts with a `resumed previous=FILE`
  marker.
- **Archiver.** In the idle scheduling and I/O classes it compresses closed files with zstd,
  writes a `.sha256` next to each, and removes the oldest compressed files when free space falls
  below `min_free_mb`; each removal is a marker in the log.
- **Losses.** Frames dropped by the socket or by the bounded queue (`queue_frames`, a slow disk)
  are written as `lost` markers. Overruns of the controller (its two receive buffers full) are
  counted by the kernel; the receiver checks that counter with the port, every `port_check_ms`,
  and writes the growth as `lost frames=N where=controller interface=PORT`; `GET /status` shows
  the total (`rx_overruns`). Error frames the driver delivers are recorded as frames.

## Requests

The request port is down except during a request window: it comes up able to transmit at the
bitrate found by the recording port of the same bus, `libj1939req` sends a Request
(PGN 59904) for a whitelisted PGN (for a kind with several PGNs, the next one only if the previous
one got no answer), receives the answer (single frame, BAM, or RTS/CTS with the
CTS and end-of-message frames it owes) and the port goes down again. Every frame is checked
once more before the socket: only a Request or a transport control frame from the logger's own
address can leave. Requests are refused while another one runs or within `min_interval_ms` of
the last one; every request and result is a marker in the log.

## Operating modes

The mode (`logger-1`, `logger-2`, `generator-2`, `bench`, `replay`, `replay-2`) is read from
`config/canlog.yaml` at start and can be changed through `POST /mode`. A mode is a list of ports
with one role each: `record`, `requests`, `generators`, `replay`, `ack` (a port up in normal mode
only to acknowledge frames, since a replayed bus needs a second active node). New modes are
written in YAML, without code. The logger stays running in every mode: it is the
control plane for the app. For a mode it:

1. stops what the previous mode ran (receivers, generator processes) and brings its ports down;
2. brings the ports of the new mode up **one at a time** (two MCP2515 on one SPI bus brought up
   together froze the Pi on the bench);
3. starts the receivers of the recorded buses and the `bus-gen` / `ecu-sim` processes of the
   generated buses with their settings from the scenario file (`config/emulator.yaml` by
   default); the processes are its children, restarted when they end and stopped with
   SIGTERM, then SIGKILL. They do not inherit the logger's capabilities.

Each mode is a recording session of its own: a switch ends the session with a marker
`stop reason=mode`.

## Replay

`POST /replay` plays a recording of this logger (plain or `.zst`) onto the replay ports of the
mode: each recorded interface is mapped to a port, frames go out at their recorded times scaled
by the speed factor (0.1–10), once or in a loop. Marker lines and recorded error frames are not
sent. Start, every loop pass and the end are markers in the log
(`replay_start`, `replay_loop`, `replay_end` / `replay_stop` / `replay_failed` with the counts of
frames sent, failed and skipped), so a replay session recorded on bus A of the bench can be
compared with its source frame by frame (`tests/bench/replay_compare.py`).

A runtime switch is not stored: when the logger restarts it starts in the mode from the file.

## HTTP API

Served by `cpp-httplib` on the port from `http.port`; every request needs
the header `X-Token: <token>` (the token is created on the device at installation). Main
endpoints:

| Method and path | Purpose |
| --- | --- |
| `GET /status` | health, mode, per-bus bitrate and counters, recording state, last events |
| `GET /frames?after=N` | live frames since sequence number N (the app polls it) |
| `POST /record` | start or stop recording |
| `POST /bitrate` | automatic detection or a fixed bitrate |
| `POST /request`, `GET /request/{id}` | start a request, read its result |
| `GET /files`, `GET /files/{name}`, `DELETE /files/{name}` | recordings |
| `POST /selftest` | ports, bitrate, traffic, disk, clock, a test request |
| `POST /mode` | switch the operating mode (and optionally the generator scenario) |
| `POST /emulator` | command to the generator (bench and generator modes) |
| `POST /replay`, `POST /replay/stop` | play a recording (file, loop, speed, interface map), stop it |
| `POST /time` | the phone's clock, for the log and for setting the Pi's clock |

## Security model

- A shared token in the `X-Token` header, generated on the device, never in the repository; compared in constant time for a token of the right length.
- Plain HTTP: intended for the device's own Wi-Fi or a trusted bench network.
- The logger runs as an unprivileged user with two file capabilities: `cap_net_admin` (bring CAN
  ports up and set their mode) and `cap_sys_time` (set the clock from the phone when neither NTP
  nor an RTC has set it).
- What the device may transmit on a vehicle: [safety.md](safety.md).

## Files on the device

| Path (from `deploy/deploy.yaml` and `config/canlog.yaml`) | Contents |
| --- | --- |
| `/data/canlog/bin` | programs |
| `/data/canlog/etc` | settings and the API token |
| `/data/canlog/logs` | recordings |
| `/data/canlog/state` | session counter, recording on/off |
| `/data/canlog/emulator` | generator FIFOs and logs |

Programs and data are kept apart; the repository holds no recordings and no secrets.

## Design decisions

- **Text log in the candump format** instead of a binary format: every CAN tool reads it, and
  zstd shrinks it about 7.6 times on bench traffic (1 915 588 to 250 458 bytes), which removes most of
  the size argument for a binary format.
- **Listen-only recording plus a separate request port** instead of one port that sometimes
  transmits: the recording controller can never disturb the vehicle, and the transmitting one is
  physically down most of the time.
- **Plausibility-based bitrate detection** instead of counting error frames: with the MCP2515 in
  listen-only mode a wrong bitrate gives no error frames, only garbage.
- **One YAML file per program, validated strictly** (unknown, missing or repeated keys are errors
  with file, line and key) instead of defaults in code: the device's behaviour is fully visible in
  its settings.
- **The logger as the supervisor of the generator processes** instead of separate system
  services per mode: the app can switch modes without root rights on the device.
