# Test report I2: bus bitrate detection

Requirement: 250 and 500 kbit/s, 10 runs each; pass criterion: bitrate found correctly 10/10, no frame recorded before detection.

- **Date:** 2026-12-02. **Bench:** Pi Zero 2 W in the bench set-up (generator on bus B, logger on bus A); buses A and B connected by a cable.
- **Logger:** commit `9254343` (`hat0`, listen-only, Auto: 250 -> 500), settings: `config/canlog.yaml`.
- **Generator:** `hat1` (`bus-gen`) + `moda` (`ecu-sim`), at 250 kbit/s for runs 1–10 and at 500 kbit/s for runs 11–20.
- **How:** a bench script (since removed: it started the logger by hand, before the logger became a
  systemd service) restarted the logger 10 times at each bitrate. Columns:
  - "Time": from start to the bitrate being found;
  - "Frames before detection": frames in the new file before the `bitrate bps=` marker;
  - "Sent by recording port": increase of `tx_packets` on `hat0`.

## Result: passed, 20 of 20

| Bus bitrate | Run | Found | Time, ms | Frames before detection | Sent by recording port | File |
| --- | --- | --- | --- | --- | --- | --- |
| 250000 | 1 | 250000 | 784 | 0 | 0 | 20261202T073256_0054_001.dump |
| 250000 | 2 | 250000 | 459 | 0 | 0 | 20261202T073258_0055_001.dump |
| 250000 | 3 | 250000 | 477 | 0 | 0 | 20261202T073300_0056_001.dump |
| 250000 | 4 | 250000 | 471 | 0 | 0 | 20261202T073301_0057_001.dump |
| 250000 | 5 | 250000 | 451 | 0 | 0 | 20261202T073303_0058_001.dump |
| 250000 | 6 | 250000 | 466 | 0 | 0 | 20261202T073305_0059_001.dump |
| 250000 | 7 | 250000 | 453 | 0 | 0 | 20261202T073306_0060_001.dump |
| 250000 | 8 | 250000 | 464 | 0 | 0 | 20261202T073308_0061_001.dump |
| 250000 | 9 | 250000 | 452 | 0 | 0 | 20261202T073310_0062_001.dump |
| 250000 | 10 | 250000 | 449 | 0 | 0 | 20261202T073312_0063_001.dump |
| 500000 | 1 | 500000 | 1527 | 0 | 0 | 20261202T073319_0064_001.dump |
| 500000 | 2 | 500000 | 2325 | 0 | 0 | 20261202T073322_0065_001.dump |
| 500000 | 3 | 500000 | 2340 | 0 | 0 | 20261202T073325_0066_001.dump |
| 500000 | 4 | 500000 | 2344 | 0 | 0 | 20261202T073329_0067_001.dump |
| 500000 | 5 | 500000 | 2339 | 0 | 0 | 20261202T073333_0068_001.dump |
| 500000 | 6 | 500000 | 2335 | 0 | 0 | 20261202T073336_0069_001.dump |
| 500000 | 7 | 500000 | 2323 | 0 | 0 | 20261202T073340_0070_001.dump |
| 500000 | 8 | 500000 | 2320 | 0 | 0 | 20261202T073344_0071_001.dump |
| 500000 | 9 | 500000 | 2339 | 0 | 0 | 20261202T073347_0072_001.dump |
| 500000 | 10 | 500000 | 2297 | 0 | 0 | 20261202T073351_0073_001.dump |

At 500 kbit/s detection takes 1.5–2.3 s (about 2.3 s in 9 of 10 runs): the logger listens at 250 for the first window (`detect_window_ms`, 1 s),
finds no valid frame and moves on to 500.

## Course of the test: two logger defects found and fixed

1. **2026-12-01, first run** (`97e28ed`...`c320e5e`):
   - at 250: 10/10, but the file held 10 frames before the bitrate marker (the ones used for detection);
   - at 500: 250 was found in 10 of 10 runs.
   - Cause: the Linux MCP2515 driver enables "receive any message"; in listen-only mode at a wrong bitrate
     the controller delivers corrupted frames without error frames, about 1000 per second. The logger took them as valid.
2. **Fix 1** (`c876f25`):
   - frames received before the bitrate is found are not written to the file, the stream or the counters;
   - the bitrate is decided only by 29-bit data frames.
   - Rerun: 0 frames before detection, but at 500 only 1 of 10 was correct: the garbage also contains 29-bit frames, some with 8 bytes.
3. **Dump analysis** (`candump`, 3 s at each bitrate):

   | `hat0` frames (250 kbit/s) | Total | 29-bit, not RTR, EDP = 0, 8 bytes |
   | --- | --- | --- |
   | bus at 500 (garbage) | 3008 | 5 |
   | bus at 250 (real) | 590 | 590 |

4. **Fix 2** (`9254343`, `can.detect_j1939_only`):
   - a valid frame is a plausible J1939 frame (a PGN 59904 request has 3 bytes);
   - any other data frame resets the run, like a bus error;
   - a frame counts only after another valid one.
   - On the same dumps: garbage 0 counted, real 589 of 590. Third run: the table above.
