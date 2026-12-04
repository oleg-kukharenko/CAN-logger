# Test report: generator driving an external CAN device

Purpose: check that the device, as a bench traffic generator, drives another project's CAN
receiver correctly: the receiver sees the traffic without errors and gets answers to its own
requests from the ECU simulator.

- **Date:** 2026-12-04.
- **Generator:** this device in the bench set-up (generator and ECU simulator on bus B, logger
  on bus A) at 250 kbit/s (commit `c247ae9`).
- **Device under test:** the OBD-II/J1939 bus adapter of
  [fleetpulse](https://github.com/oleg-kukharenko/fleetpulse): ESP32-S3 with its built-in CAN
  controller (TWAI) and an SN65HVD230 transceiver, protocol set to J1939. It has its own 120 Ω
  terminator on board.
- **How:** the adapter's console over USB for 15 s (`tools/console.sh` of that project); it
  prints its CAN counters once a second, the decoded vehicle values and sample frames.

## Result: passed

| Check | Result |
| --- | --- |
| Frames received by the adapter | 197–199 frames/s, about the generator's rate |
| Bus errors / receive error counter / lost frames | 0 / 0 / 0 |
| Broadcast messages decoded | engine speed 1200 rpm (EEC1), wheel speed 60.0 km/h (CCVS), fuel rate 17.5 L/h, tachograph (TCO1) |
| Answers to the adapter's own requests | engine hours 18 734.3 h, total fuel used, distance 813 094.4 km, DM1 with 3 codes |

Sample of the frames the adapter printed:

```text
0CF00400  pgn  61444 sa 00  [8] FF FF FF 80 25 FF FF FF
18FEF100  pgn  65265 sa 00  [8] FF 00 3C FF FF FF FF FF
18FF00F0  pgn  65280 sa F0  [8] 68 47 3C 00 FF FF FF FF
0CFE6CEE  pgn  65132 sa EE  [8] 02 FD FF FF FF FF 00 3C
```

The values match the emulator settings (`config/emulator.yaml`): 1200 rpm, 60 km/h, the engine
hours and distance the ECU simulator reports. The test frame `18FF00F0` carries a counter in
bytes 1–4; it advances without gaps in the sample.

Termination: 60 Ω between CAN-H and CAN-L, measured with the power off in this set-up
(two terminators on the bus).

Not checked here: bitrate 500 kbit/s.
