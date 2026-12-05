# Test report: device modes on the bench

Requirement: every device mode of `config/canlog.yaml` (`logger-1`, `logger-2`, `generator-2`,
`bench`) can be selected through the HTTP API while the logger runs as a service; the ports of the
mode come up, recording ports find their bitrate, generators run, the recorder reports recording off
in generator mode; at the end the bench is back in `bench`.

- **Date:** 2026-12-05. **Device:** Raspberry Pi Zero 2 W, logger service `canlog-recorder.service`,
  the code of commit `b33e47e` (first public version) installed with `deploy/install.sh --system --restart`.
- **How:** `tests/bench/modes.sh` (settings: `tests/bench/bench.yaml`), then port counters
  (`/sys/class/net/*/statistics`) and `candump -L moda` (read only) for the traffic of the generators.

## Bus topology during the test

Checked, not assumed:

- **Bus B** (`hat1`, `moda`) also carries an external bus adapter of another project (ESP32-S3 based)
  with its own 120 Ω terminator. With the power off the owner measured **60 Ω** on the bus: two
  terminators. The adapter periodically sends J1939 requests `18EA00F9` (PGNs 65253, 65260, 65259,
  65242, 65227, about every 1.26 s; seen when no ECU answers), from source address 0xF9 — the same
  address the logger uses for its own requests (`requests.source_address`).
- **Bus A** (`hat0`, `modb`) was **not joined to bus B** during the test: `hat0` received 2 frames
  in hours, and when generators ran on bus A both of its nodes went error-passive with no frame
  acknowledged (`tx_packets` stayed 0) — bus A had no second working node and no termination. The
  cable between the buses that the bench normally has was not in place.

So this test verifies the mode mechanism on real hardware; recording of generator traffic and
requests could not be verified across buses here (see "Not verified").

## Result: the mechanism passed in every mode

| Mode | State | Recording ports (bitrate, frames/s, state) | Generators | Request port | Request (hours) |
| --- | --- | --- | --- | --- | --- |
| logger-1 | detecting | hat0 0 0/s detecting | - | modb | no_bitrate |
| logger-2 | detecting | hat0 0 0/s detecting, hat1 0 0/s detecting | - | modb | no_bitrate |
| generator-2 | off | - | A: bus-gen@hat0 running (restarts 0) ecu-sim@modb running (restarts 0), B: bus-gen@hat1 running (restarts 0) ecu-sim@moda running (restarts 0) | - | - |
| bench | detecting | hat0 0 0/s detecting | B: bus-gen@hat1 running (restarts 0) ecu-sim@moda running (restarts 0) | modb | no_bitrate |

- Every switch was done within a few seconds; the ports of the old mode went down and those of the new
  one came up one after another (no freeze of the Pi, which happened before when two MCP2515s of one
  SPI bus were brought up at once).
- `logger-1`, `logger-2`, `bench`: the recording ports (`hat0`; `hat0` and `hat1`) came up listen-only
  and kept trying 250 and 500 kbit/s, each on its own; with no traffic on them (above) none was found,
  so requests were refused with `no_bitrate`, as designed. In `logger-2` `hat1` is a recording port
  and bus B carried only the adapter's sparse requests: too few valid frames per detection window.
- `generator-2`: `"state": "off"`, no recording ports, no request port, four programs running.
  Bus B, 10 s: `hat1` sent 1627 frames, `moda` 370 (about **200 frames/s**), both error-active;
  `candump` on `moda` over 5 s: `18FF00F0` 499, `0CF00400` 250, `0CFE6CEE` 98, `18FEF100` 50,
  `18FEF200` 50, DM1 via BAM (`1CECFF00`/`1CEBFF00`) and the 1 s messages — the scenario's rates.
  Bus A: generators running, no frame acknowledged (no partner, above).
- `generator-2` with the owner's scenario file (`"scenario"` in `POST /mode`): switched, the status
  named it, bus B played its bus `B` (same identifiers and rates as above).
- `bench`: generator on bus B as before the change (bus B identical to `generator-2` above), logger on
  `hat0`, request port `modb`. The bench was left in `bench` with the scenario `emulator`.

## Not verified on this bench (wiring), covered elsewhere

- Bitrate found and frames recorded on two ports at once, a silent bus next to a busy one, time order
  of two buses in one file: integration tests on virtual buses (`logger/tests/test_recorder_bus.cpp`,
  "two buses: one file, frames of both in time order, statistics per bus"), passed in CI.
- Requests answered by the ECU simulator across the bus cable: last verified on the bench on 2026-11-29
  with the same request code (before the modes); the vcan integration tests (`test_requester_bus.cpp`)
  passed in CI. Repeated with the cable back: see the re-run below.

## Re-run with the buses joined (2026-12-05)

The loop cable between bus A and bus B was put back (one bus of four nodes, the external adapter
removed) and `tests/bench/modes.sh` was run again on the code of commit `ce77ce6`:

| Mode | State | Recording ports (bitrate, frames/s, state) | Generators | Request port | Request (hours) |
| --- | --- | --- | --- | --- | --- |
| logger-1 | detecting | hat0 0 0/s detecting | - | modb | no_bitrate |
| logger-2 | detecting | hat0 0 0/s detecting, hat1 0 0/s detecting | - | modb | no_bitrate |
| generator-2 | off | - | A: bus-gen@hat0 running (restarts 0) ecu-sim@modb running (restarts 0), B: bus-gen@hat1 running (restarts 0) ecu-sim@moda running (restarts 0) | - | - |
| bench | recording | hat0 250000 199/s recording | B: bus-gen@hat1 running (restarts 0) ecu-sim@moda running (restarts 0) | modb | ok 18734.35 h |

- `bench`: the generator on bus B reaches the logger on bus A through the cable: bitrate found,
  199 frames/s recorded, and the engine-hours request on `modb` is answered by the ECU simulator
  (18734.35 h). This closes the open point of the first run.
- `logger-1`, `logger-2`: no generator runs in these modes, so the joined bus is silent; detection keeps
  trying and requests are refused with `no_bitrate`, as designed.
- The script's request column printed the request id instead of the answer in the first run (a quoting
  error in `tests/bench/modes.sh`); fixed, the table above shows the answers.
- Still not verified on the hardware: two electrically separate buses recorded at once (the bench has
  one cable that joins them); covered by the vcan integration tests.
