# Test report: replay on the bench

Requirement: the logger plays a recording of its own onto a bus with the original timing; the frames
that arrive are the recorded ones, in order, with the recorded gaps; frames that fail are counted.

- **Date:** 2026-12-05. **Device:** Raspberry Pi Zero 2 W, logger service, the code of commit `b33e47e`.
- **Recording:** `examples/bench-sample.dump.zst` — 2552 frames, 12.9 s, made by `canlog-recorder`
  on a virtual bus of the development machine while the project's emulator played bus `B` of
  `config/emulator.yaml` (synthetic; no vehicle). Copied into the logger's log directory as
  `bench-sample.dump`.
- **How:** `tests/bench/replay.sh` (settings: `tests/bench/bench.yaml`): mode `replay` (replay port
  `hat1` on bus B, `moda` up only to acknowledge), `POST /replay` with the default mapping (the
  recorded interface to `hat1`) at speed 1; `candump -L moda` (read only) captured what arrived on
  bus B; `tests/bench/replay_compare.py` compared it with the recording.
- **Bus:** bus B as in `docs/tests/modes.md` (60 Ω measured; an external adapter on the bus sending
  requests `18EA00F9`; bus A not joined to bus B). Because bus A was not joined, the replay was
  captured on bus B with `candump` instead of being recorded by the logger on bus A.

## Result: passed

Replay status at the end:
`{"state": "ended", "frames_sent": 2552, "frames_failed": 0, "frames_skipped": 0, "loops": 1, "progress": 1.0, "map": [{"from": "vcanlog0", "to": "hat1"}]}`

| Check | Result |
| --- | --- |
| frames in the original | 2552 |
| frames compared | 2552 |
| frames of other nodes, left out | 5 (`18EA00F9`, the external adapter) |
| same identifier and data, in order | 2552 |
| duration original / replay, s | 12.935 / 12.939 |
| gap deviation median / p95 / max, ms | 0.653 / 1.399 / 6.758 |

A first run the day before (same file, same set-up, working tree of the same code before the final
`clang-tidy` clean-up) gave the same counts and 0.690 / 1.399 / 3.449 ms.

Speed factors, loops, explicit mappings, the end/stop/loop markers and failure counting are checked by
the unit tests (`logger/tests/test_replay_source.cpp`) and the integration test on a `vxcan` pair
("replay: a recording played onto one port arrives on the other, with its timing": gaps within 8 ms
at speed 1 and 2).

**Replay is a bench tool: never play a recording onto a vehicle bus.**
