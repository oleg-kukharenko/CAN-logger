# Example recording

`bench-sample.dump.zst` is a 13-second recording made by `canlog-recorder` (mode `logger-1`) on a
virtual CAN bus of a development machine, while the project's own emulator played bus `B` of
`config/emulator.yaml` (engine ECU, tachograph, test frames: 2552 frames). It is synthetic: no vehicle
was involved. The text is the logger's format (`candump -l` lines plus `# … canlog …` marker lines);
read it with `zstd -dc`, play it with `canplayer`, or replay it from the logger (`POST /replay`, after
copying it into the log directory). `docs/tests/replay.md` used it for the bench replay test.
