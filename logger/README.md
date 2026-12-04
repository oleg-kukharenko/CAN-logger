# canlog-recorder

The logger daemon (C++20). One process per device: it brings the CAN ports of its mode up, records,
sends J1939 requests, starts and watches the bench generators, replays recordings and serves the
HTTP API of the app. Settings: `config/canlog.yaml` (schema: `libs/config/include/canlog/config.hpp`).

```sh
canlog-recorder --config FILE [--check-config]
```

## Device modes

A mode (`device.modes` in `canlog.yaml`) gives each port one role. The mode at start is `device.mode`;
`POST /mode` switches until the logger restarts. The process stays up in every mode: it is the control
plane, so the app can always switch back.

| Role | What the logger does with the port |
| --- | --- |
| `record` | listen-only; a receiver and a bitrate detection of its own per port. Frames of all recording ports go into one file in time order, each line naming its port (`candump -l` format). A bus whose bitrate is not found yet holds up nothing else; its frames are not written until it is found. |
| `requests` | J1939 requests (engine hours, VIN, distance) on demand; the port is up only for a request, on the bitrate found on its `record` port |
| `generators` | `bus-gen` and `ecu-sim` (see `emulator/README.md`) playing one bus of the scenario file, started as child processes and started again when they end |
| `replay` | plays a recording of this logger (`POST /replay`) with its original timing, faster or slower, once or in a loop |
| `ack` | up in normal mode only to acknowledge frames: a replayed bus needs a second active node |

The repository's modes: `logger-1` (record bus A, requests on A), `logger-2` (record buses A and B),
`generator-2` (generators on both buses, nothing recorded), `bench` (generator on bus B, logger on
bus A), `replay` (a recording onto bus B, logger on bus A), `replay-2` (a recording onto both buses).
Each mode is a recording session of its own: a switch ends the session (`stop reason=mode`).

Ports are brought up strictly one after another (two MCP2515s of one SPI bus brought up at once froze a
Raspberry Pi Zero 2 W). The logger needs `CAP_NET_ADMIN` (ports) and `CAP_SYS_TIME` (clock from the
phone) as file capabilities; the generators it starts do not inherit them.

**Generators and replay are bench tools. Never use them on a vehicle bus:** a recording of a vehicle
may hold control messages, and a generator answers as an ECU. Termination of the buses is up to the
wiring: every bus needs its two 120-ohm terminators.

## HTTP API

JSON, every request with the header `X-Token` (the token file of `http.token_file`).

| Method | What |
| --- | --- |
| `GET /status` | mode, modes, scenario(s), state, `buses` (one per recording port), `request_port`, `generators`, `replay`, file, disk, requests, events |
| `POST /mode` | `{"mode": NAME, "scenario": NAME}` (scenario optional) |
| `POST /bitrate` | `{"bitrate": "auto" \| N, "interface": PORT}` (interface optional: all recording ports) |
| `POST /record` | `{"action": "start" \| "stop"}` |
| `POST /request`, `GET /request/{id}` | J1939 requests |
| `POST /emulator` | `{"target": "bus" \| "ecu", "cmd": LINE, "bus": NAME}` (bus optional with one generator) |
| `POST /replay`, `POST /replay/stop` | `{"file": NAME, "loop": BOOL, "speed": X, "map": [{"from": IF, "to": PORT}]}` |
| `GET /frames` | the live stream, candump lines |
| `GET /files`, `GET /files/{name}`, `DELETE /files/{name}` | the log files |
| `POST /time`, `POST /selftest` | the phone's clock, the self-test |

## Build and test

Built with the whole project (`cmake --preset release`). Unit tests: `logger/tests/test_*.cpp`
(`ctest -LE vcan`). The tests labelled `vcan` run the whole program on virtual CAN interfaces made by
the CI gate `45-integration` (four `vcan` and a `vxcan` pair): two-bus recording, a silent bus next to a
busy one, generator mode, replay across the `vxcan` pair, the HTTP API. On a Pi: `deploy/install.sh`.
