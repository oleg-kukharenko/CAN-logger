# J1939 bus emulator

Two small C programs that put the traffic of a vehicle's J1939 bus on a CAN interface, so that a
J1939 device (the logger itself, or any other device under test) can be tried without a vehicle:

- **`bus-gen`**: the vehicle message stream (engine speed, wheel-based speed, distance, static
  messages, a test frame with a counter) and the control commands that change it;
- **`ecu-sim`**: an engine ECU: answers requests (engine hours, distance, VIN, component and
  software identification, DM2), broadcasts DM1 and a few periodic messages, and acknowledges
  every frame on the bus (it runs in normal mode).

One `bus-gen` and one `ecu-sim` emulate one bus. A **scenario file** describes one or more buses;
the repository's scenario is `config/emulator.yaml` with two buses, `A` and `B`.

## Command line

```sh
bus-gen --config FILE --bus NAME --interface IF --control-fifo PATH
ecu-sim --config FILE --bus NAME --interface IF --control-fifo PATH
bus-gen --config FILE --check-config        # the same for ecu-sim
```

Options in any order, all four required to run. Both programs check the **whole** file first
(every bus): an error anywhere stops them. `--check-config` prints `FILE: settings accepted`.
The program creates its control FIFO at PATH itself, removes it on exit and stops cleanly on
SIGTERM (and SIGINT). Exit status: 0; 64 (`EX_USAGE`) for a wrong command line; 78 (`EX_CONFIG`)
for wrong settings or an unknown bus name (the message lists the buses of the file); 1 when the
interface or the FIFO cannot be opened.

**In the logger's device modes the logger starts and supervises the emulator itself** (it owns
the CAN ports: which bus runs on which ports, the bitrate and the scenario come from the logger's
`canlog.yaml`); there are no systemd units for the emulator. Its FIFOs and logs are in the
logger's run directory: `<bus>-bus-gen.ctl`, `<bus>-bus-gen.log`, `<bus>-ecu-sim.ctl`, ...

**Termination is up to the wiring.** Both generator nodes run in normal mode and acknowledge
frames, but a CAN bus still needs its two 120-ohm terminators: on a bus of generator ports only,
make sure the wiring provides them.

## Scenario file

```yaml
buses:                      # 1..8 buses; names unique (letters, digits, '-', '_')
  - name: B
    bus_gen:
      source_address, tick_ms, sequence_frame_id, marker_frame_id,
      periods_ms: {eec1, ccvs, vd, sequence},        # 0 = not sent
      engine: {rpm, speed_kmh, ramp_ms, odometer_km, silence_delay_ms},
      messages: [{name, id, period_ms, data}]        # static frames; may be []
    ecu_sim:
      address, tachograph_address, engine_hours, hours_step_s, vin, answer_packet_gap_ms,
      distance_km, component_id: {make, model, serial_number, unit_number}, software_id: [...],
      dm1: {period_ms, packet_gap_ms, lamp_status, lamp_flash, codes},   # period_ms 0 = no DM1
      dm2: {lamp_status, lamp_flash, codes},
      fuel: {total_l, idle_l, idle_hours},
      periods_ms: {tco1, td, lfe, slow}              # 0 = not sent
```

Every key is required and an unknown key is an error (the rules of `libs/config`). The comments
of `config/emulator.yaml` explain each key. In short:

- every `bus_gen` period (and `ramp_ms`) is a multiple of `tick_ms`;
- **0 = off**: `bus_gen.periods_ms.{eec1, ccvs, vd, sequence}`, `ecu_sim.dm1.period_ms` and
  `ecu_sim.periods_ms.{tco1, td, lfe, slow}` may be 0: that message is not sent at all (the FIFO
  commands do not bring it back). Requests are answered regardless;
- **static messages** (`messages`): `id` is a 29-bit identifier (`0x` hex), `period_ms` a
  multiple of `tick_ms` (not 0), `data` exactly 8 bytes; names unique within the bus. Sent
  unchanged at their period, they do not follow the engine model, but `bus cut`, `drop ID` and
  the silence after `engine off` apply to them like to the rest;
- the two programs of one bus must not send the same identifier (checked);
- `ecu-sim` takes the engine speed from EEC1 sent with its own `address`, and the wheel-based
  speed and distance from CCVS and VD sent with the `source_address` of the bus's `bus_gen`:
  frames of another bus on the same wire do not disturb it.

## The repository's buses

Both VINs are fictitious: valid format (17 characters, no I, O, Q), valid check digit in
position 9, and a manufacturer code starting with `0`, which no region is assigned. All other
values (serial numbers, counters, codes) are fictitious too.

**The two buses share no CAN identifier** (unit test `emu_config`), so both can run on one
wire, and a device under test can tell them apart.

### Bus B: the bench traffic

The bench mode and the logger's integration tests depend on it byte for byte
(`tests/support/emulator_values.hpp`).

`bus-gen`, from 0x00:

| Message | PGN | ID | Period |
| --- | --- | --- | --- |
| EEC1, engine speed 1200 rpm | 61444 | `0CF00400` | 20 ms |
| CCVS, wheel-based speed 60 km/h | 65265 | `18FEF100` | 100 ms |
| VD, distance (integral of speed, from 812,436 km) | 65248 | `18FEE000` | 1 s |
| test frame, 32-bit counter in bytes 1-4 | - | `18FF00F0` | 10 ms |
| marker frame, before every FIFO command | - | `18FF01F0` | - |

`ecu-sim` at 0x00 (tachograph 0xEE), on its own:

| Message | PGN | ID | Period |
| --- | --- | --- | --- |
| DM1, three codes via BAM (SPN 100/1, 110/0, 190/2, amber lamp) | 65226 | `1CECFF00` + `1CEBFF00` | 1 s |
| LFE | 65266 | `18FEF200` | 100 ms |
| LFC, IO, VDHR | 65257, 65244, 65217 | `18FEE900`, `18FEDC00`, `18FEC100` | 1 s |
| TCO1 (tachograph) | 65132 | `0CFE6CEE` | 50 ms |
| TD (tachograph) | 65254 | `18FEE6EE` | 1 s |

Answers to requests (PGN 59904):

| Requested | PGN | Answer |
| --- | --- | --- |
| engine hours | 65253 | single frame `18FEE500 9F B7 05 00 FF FF FF FF` = 18,734.35 h |
| distance VD | 65248 | the last VD seen on the bus, otherwise 812,436 km |
| distance VDHR | 65217 | the same in units of 5 m |
| VIN | 65260 | `0CNBENCH6TB418503*`, 18 bytes |
| component identification CI | 65259 | `CNLOG*BENCH-EMS 12.8*ES2026120200417*0001*`, 42 bytes |
| software identification SOFT | 65242 | `02` + `EMS 4.12.3*BOOT 1.07*`, 22 bytes |
| DM2, previously active codes | 65227 | `00 FF` + SPN 102 FMI 2 x3, SPN 175 FMI 0 x1, SPN 629 FMI 12 x2, 14 bytes |
| anything else | - | NACK (PGN 59392) to a directed request, silence to a broadcast one |

### Bus A: another standard set

`bus-gen`, source address 0x17 (instrument cluster), EEC1 of the model off:

| Message | PGN | ID | Period | Content |
| --- | --- | --- | --- | --- |
| CCVS, wheel-based speed | 65265 | `18FEF117` | 50 ms | 82 km/h (model) |
| VD, distance | 65248 | `18FEE017` | 1 s | from 1,203,517 km (model) |
| test frame | - | `18FF10F0` | 100 ms | counter |
| marker frame | - | `18FF11F0` | - | before every FIFO command |
| EEC1 (static, engine 0x01) | 61444 | `0CF00401` | 20 ms | 1500 rpm, torque 20 % |
| ETC1 (static, transmission 0x03) | 61442 | `0CF00203` | 50 ms | driveline engaged, output shaft 1450 rpm, input shaft 1500 rpm |
| EBC1 (static, brakes 0x0B) | 61441 | `18F0010B` | 100 ms | brake pedal released, ABS inactive |
| ET1 (static, engine 0x01) | 65262 | `18FEEE01` | 1 s | coolant 88 °C, fuel 45 °C, oil 95 °C, intercooler 40 °C |
| VEP1 (static, engine 0x01) | 65271 | `18FEF701` | 1 s | charging system 28.2 V, battery 27.6 V, key switch 27.4 V |
| AMB (static, 0x17) | 65269 | `18FEF517` | 1 s | 100 kPa, cab 21 °C, ambient 12.5 °C, air inlet 15 °C |
| DD (static, 0x17) | 65276 | `18FEFC17` | 1 s | fuel level 62 % |

`ecu-sim` at 0x01, no tachograph messages (TCO1 and TD off): DM1 with one code (SPN 1761 FMI 18,
amber lamp) in a single frame `18FECA01` once a second; LFE `18FEF201` 100 ms; LFC, IO, VDHR
`18FEE901`, `18FEDC01`, `18FEC101` 1 s. It answers the same requests as on bus B from 0x01, with
its own values: 9,412.8 h, VIN `0CNBENCA1TA120417`, CI `CNLOG*BENCH-EMS 10.6*ES2026120400023*0002*`,
SOFT `EMS 3.08.1*BOOT 1.02*`, DM2 SPN 97 FMI 3 x2, SPN 3251 FMI 0 x1.

Answers longer than 8 bytes (VIN, CI, SOFT, DM2, DM1 with several codes) go **by BAM to a
broadcast request and by RTS/CTS to a directed one**, packets `answer_packet_gap_ms` apart. One
BAM and one RTS/CTS session run at a time; further ones wait in a queue (up to 4).

## Control (FIFO, one command per line)

```sh
echo "engine off" > PATH-OF-THE-BUS-GEN-FIFO
```

- **`bus-gen`:**
  - `engine off [DELAY_MS]`: engine speed falls to 0 over `ramp_ms`, and after DELAY_MS (default
    `silence_delay_ms`; -1 means never) the bus goes silent;
  - `engine on`: the bus comes back, engine speed rises;
  - `bus cut` / `bus restore`: all frames stop at once / come back;
  - `drop ID` / `undrop ID`: stop / restore one identifier (hex);
  - `seq on` / `seq off`: the test frame with the counter.
- **`ecu-sim`:**
  - `mute` / `unmute`: do not answer / answer requests;
  - VIN: `vin break N` (cut off after packet N), `vin slow MS` (gap between packets), `vin abort`;
    these apply to the VIN answer only (`break` and `abort` to the next one);
  - DM1: `dm1 short` (the first code in a single frame), `dm1 long` (all codes), `dm1 break`,
    `dm1 off`, `dm1 on`;
  - engine hours: `hours run` (+0.05 h per `hours_step_s` of engine run time), `hours fixed`;
  - periodic messages: `std on` / `std off`.

Every command is logged; `bus-gen` puts a marker frame on the bus before each one, so a receiver
knows the exact time of the command. Log lines on stdout: `<epoch ms> <text>`.

## Build and tests

Built with the whole project (`cmake --preset release`, see `README.md` in the root): targets
`bus-gen`, `ecu-sim`.

- `tests/test_emu_config.cpp`: the repository's scenario is accepted value by value; mistakes are
  rejected with the key named (unknown key, duplicate bus or message name, wrong data length,
  period not a multiple of the tick, identifier sent twice); 0 = off is accepted; the two
  repository buses share no identifier.
- `tests/test_ecu_payloads.cpp`: the bytes of the VIN, CI, SOFT, DM1 and DM2 answers, the VIN
  check digits.
- `tests/test_emulator_bus.cpp` (needs a virtual CAN interface in `CANLOG_TEST_CAN_IF`): bus B on
  the bus (periods and contents, DM1, engine hours, VIN, CI, SOFT, DM2 via BAM and RTS/CTS, the
  session queue, NACK, `mute`, `vin break`, `bus cut`), bus A next to it (static messages at their
  periods, a 0 period sends nothing, `drop`, `bus cut`, the answers of its ECU), the command line
  and SIGTERM. Run by the CI gate `45-integration`.

`tests/support/emulator.hpp` starts one bus of a scenario for the integration tests (by default
bus B of the repository's scenario on `CANLOG_TEST_CAN_IF`).
