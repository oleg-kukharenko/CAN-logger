# FAQ and troubleshooting

The project is published as is and questions are not answered ([SUPPORT.md](../SUPPORT.md)).
This page collects the answers instead.

## General

### Does it work with my vehicle?

It records any classic CAN bus (11- or 29-bit identifiers) at a bitrate it can detect: 250 and
500 kbit/s are tried by default (`can.bitrates` in `config/canlog.yaml`). Bitrate detection
accepts only J1939-like frames, so on a bus that is not J1939 set a fixed bitrate (`POST
/bitrate` or the app's Bus bitrate switch) instead of Auto. J1939 requests are only useful on
J1939 vehicles (trucks, buses, agricultural and construction machines). Nothing manufacturer
specific is decoded; the J1939 database in `config/j1939.yaml` is a small public subset.

### Is it safe to connect to a vehicle?

Read [safety.md](safety.md). In short: recording is listen-only, only J1939 requests are sent from
a separate controller, generator modes must never be used on a vehicle, and the device must be
connected to a terminated bus.

### Can it decode my truck's proprietary messages?

Not by itself. It records everything and decodes only the PGNs listed in `config/j1939.yaml`;
add your own definitions there (and to `app/assets/j1939.yaml`, which must stay equal). For
proprietary messages, record your vehicle, open the files with your DBC in an external tool
(cantools, python-can and similar) and replay the recording on the bench to test your own
system against it. DBC decoding inside the app is a possible extension, not implemented.

### Why candump text and not a binary format?

`canplayer` (can-utils 2023.03) replays the files as they are, skipping the logger's `#`
marker lines; readers that do not skip comment lines (python-can 4.3, for example) need
`grep -v '^#' FILE` first. The text survives a power loss line by line, and zstd compresses it about 7–8 times. See
[architecture.md](architecture.md#design-decisions).

### Can I use another board than a Raspberry Pi Zero 2 W?

Any Linux board with SocketCAN works: the programs only use `CAN_RAW` sockets and netlink through
`libsocketcan`. Change the interface names in the settings. On a board
with more RAM the build is faster; nothing depends on the Zero.

### Can I use other CAN controllers than the MCP2515?

Yes, if the kernel driver supports listen-only mode (`ip link set CANx type can listen-only on`).
Most do (FlexCAN, M_CAN, gs_usb adapters). The plausibility rule of bitrate detection was tuned on
the MCP2515.

### Why are there two controllers on each bus?

So that recording never transmits. One controller per bus is listen-only and records; the other
one is up only for a request window (bus A) or runs the ECU simulator (generator modes).

### Does it support CAN FD?

No: the MCP2515 is a classic CAN controller.

### Where are LTE, MQTT, a dashboard?

Not in this project. The enclosure model has a place and a panel cut-out for an LTE module, but
the variant was not built and the software has no modem support.

## Building

### `Could NOT find PkgConfig`

Install `pkg-config`.

### `yaml-cpp`, `zstd` or `libsocketcan` not found

`sudo apt install libyaml-cpp-dev libzstd-dev libsocketcan-dev`.

### The build on the Pi is killed or the Pi stops answering

Out of memory. Build with one job (`cmake --build build/release -j 1`); a full build takes about
45 minutes on a Pi Zero 2 W. `deploy/install.sh`, run on the host, copies the sources and builds on
the Pi with one job.

### `flutter` complains about the version

The app is pinned to Flutter 3.50.1 (`ci/ci.yaml`); `ci/run.sh` uses the SDK at
`flutter.bin_dir`.

### Integration tests are skipped or fail with "Cannot find device vcanlog0"

They need the `vcan` kernel module and the interfaces `vcanlog0`, `vcanlog1`:
`sudo modprobe vcan` and run `ci/run.sh build-test sanitize integration` (the gate tests both
builds and creates the interfaces with `sudo -n`).

## Running

### No frames are recorded

Frames of a bus are written only after its bitrate is found. Look at the last markers in the log
(`# (time) canlog bitrate ...`) or the status in the app:
- no plausible frames at any bitrate: wrong wiring (CAN-H/CAN-L swapped), no termination, no
  common ground, or the bus is not J1939 (set a fixed bitrate);
- the port is not up: check `ip -details link show <port>`.

### The CAN ports do not exist

Check the overlays in `/boot/firmware/config.txt` and the udev rule ([hardware.md](hardware.md)),
then `dmesg | grep mcp251`. With two MCP2515 on one SPI bus, a wrong interrupt GPIO gives a
port that exists but never receives.

### `Operation not permitted` when the logger brings a port up

The logger needs `cap_net_admin` (and `cap_sys_time` to set the clock). Replacing the binary drops
file capabilities: run `deploy/install.sh --system` again, or `sudo setcap
cap_net_admin,cap_sys_time+ep /data/canlog/bin/canlog-recorder`.

### The app cannot connect

The phone and the device must be on the same network; the address and the token are in the app's
settings (Service page). The token is on the device: `cat /data/canlog/etc/token`. A `401` means a
wrong token.

### "lost by the controller" grows

The MCP2515 has two receive buffers; at high bus load and with a slow SPI some frames are lost in
the controller. The counter shows how many; at the bench load (about 200 frames/s at 250 kbit/s)
the app showed single lost frames over millions received (observed, not a formal test).

### The disk fills up

The archiver removes the oldest compressed files when free space falls below
`storage.min_free_mb`, and writes a `removed ... reason=space` marker for each.

### A request answers `busy` or `no_bitrate`

`busy`: another request is running, or the last one was less than `requests.min_interval_ms`
(2 s by default) ago. `no_bitrate`: the bitrate of the bus is not known yet, so the request port
cannot be brought up.

## Can I try it without a Raspberry Pi?

Yes, on a Linux host with virtual CAN buses. The unit tests run in Docker without any CAN
interface: `docker build -t canlog . && docker run --rm canlog`. The integration tests run the
emulator and the logger together on `vcan`: `ci/run.sh build-test sanitize integration`.

A manual session on one virtual bus, from the repository root after `cmake --preset release &&
cmake --build build/release` (the generator plays bus B of `config/emulator.yaml` onto `vcan0`,
the logger records it):

```sh
sudo modprobe vcan
sudo ip link add dev vcan0 type vcan && sudo ip link set vcan0 up

# a working copy of the settings: paths under ./demo, one mode recording vcan0, local HTTP
mkdir -p demo/etc/scenarios demo/logs demo/state demo/emulator
cp config/emulator.yaml demo/etc/scenarios/ && cp config/j1939.yaml demo/etc/
echo demotoken > demo/etc/token
python3 - <<'PY'
import os
s = open("config/canlog.yaml").read().replace("/data/canlog", os.path.abspath("demo"))
start, end = s.index("  mode: bench"), s.index("  restart_ms:")
s = s[:start] + ("  mode: logger-1\n  modes:\n"
                 "    - {name: logger-1, record: [vcan0], requests: [], generators: [],"
                 " replay: [], ack: []}\n") + s[end:]
s = s.replace("bind: 0.0.0.0", "bind: 127.0.0.1")
open("demo/canlog.yaml", "w").write(s)
PY

build/release/logger/canlog-recorder --config demo/canlog.yaml &
build/release/emulator/bus-gen --config config/emulator.yaml --bus B --interface vcan0 \
    --control-fifo demo/bus-gen.ctl &
build/release/emulator/ecu-sim --config config/emulator.yaml --bus B --interface vcan0 \
    --control-fifo demo/ecu-sim.ctl &

sleep 3                                                   # bitrate detection
curl -s -H 'X-Token: demotoken' localhost:8080/status    # bitrate 250000 found, ~200 frames/s
curl -s -H 'X-Token: demotoken' 'localhost:8080/frames?after=0'
curl -s -H 'X-Token: demotoken' localhost:8080/files
candump vcan0                                             # the same traffic, from can-utils
kill %1 %2 %3                                             # the recording is in demo/logs
```

A virtual port is never reconfigured by the logger: it has to be up before the logger starts. On
`vcan` the logger "detects" the first bitrate in the list, since a virtual bus has none. Requests
and replay need a second port on the same bus (a `vxcan` pair); the integration tests
(`tests/` and `logger/tests/test_recorder_bus.cpp`) show those set-ups.
