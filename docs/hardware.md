# Hardware

The enclosure model, the internal layout and the panel drilling are described in
[../hardware/README.md](../hardware/README.md). This page covers the electronics, the wiring of
the CAN controllers and the Raspberry Pi set-up.

## Bill of materials

| Part | Quantity | Price, USD | Note |
| --- | --- | ---: | --- |
| Raspberry Pi Zero 2 W | 1 | 35 | Raspberry Pi OS (bookworm), 32-bit (armv7l) |
| 2-channel CAN HAT with two MCP2515, 16 MHz crystal | 1 | 30 | SPI0; 120 Ω termination jumper per channel |
| MCP2515 CAN module, 8 MHz crystal | 2 | 3 (both) | SPI1; on the prototype the 5 V TJA1050 transceiver was replaced with a 3.3 V SN65HVD230 |
| microSD card, 32 GB | 1 | 10 | recordings live on a separate data partition |
| Aluminium enclosure 160 × 122 × 72 mm | 1 | 7 | extruded profile, two end panels |
| Panel connectors: M12 receptacle, A-coded, PG9, with cable plug (CAN 1, CAN 2); GX12 (power) | 3 | 6 (all) | front and rear panel |
| DC/DC converter 9–36 V → 5 V | 1 | 4 | vehicle power |
| Battery pack 4S (16.8 V): 4 × 18650 Li-ion cells with holder | 1 | 15 | |
| 4S BMS | 1 | 4 | |
| 16 mm illuminated push button | 1 | 1 | power, rear panel |
| Status LED in a chrome holder | 1 | 0.5 | front panel |
| SAE J1939 9-pin plug (Deutsch HD16 type) | 1 | 4 | bus 1 harness |
| SAE J1962 (OBD-II) plug | 1 | 3 | bus 2 harness |
| **Total** | | **122.5** | |
| *LTE option (in the model only, not built; the software does not use a modem):* | | | |
| SIMCom A7670E LTE Cat-1 modem board | 1 | 15 | left wall |
| SMA pigtail | 1 | 1 | to the rear panel SMA port |
| LTE antenna | 1 | 3 | |
| **Total with the LTE option** | | **141.5** | |

Prices are what the author paid for the prototype parts in 2026, rounded. They are a guide
only and vary by seller. Wires, standoffs and screws are not included.

## CAN controllers

Two controllers sit on each bus. In the logger modes one of them records in listen-only mode and
the other one transmits only when needed (requests on bus A); in the generator and replay modes
both controllers of a generated bus transmit. Interface names are fixed by a
udev rule, so the settings never depend on the probe order.

| Name | SPI device | Board | CS (GPIO / pin) | INT (GPIO / pin) | Crystal | Bus |
| --- | --- | --- | --- | --- | --- | --- |
| `hat0` | spi0.0 | HAT, channel CAN0 | GPIO8 (CE0) / 24 | GPIO23 / 16 | 16 MHz | A |
| `hat1` | spi0.1 | HAT, channel CAN1 | GPIO7 (CE1) / 26 | GPIO25 / 22 | 16 MHz | B |
| `moda` | spi1.0 | module A | GPIO5 / 29 | GPIO6 / 31 | 8 MHz | B |
| `modb` | spi1.1 | module B | GPIO13 / 33 | GPIO26 / 37 | 8 MHz | A |

Shared lines: SPI0 MOSI GPIO10/19, MISO GPIO9/21, SCK GPIO11/23; SPI1 MOSI GPIO20/38,
MISO GPIO19/35, SCK GPIO21/40. The modules are powered from 3.3 V (pin 17). Pin 26 (GPIO7) is the
HAT's CE1: do not use it for anything else.

### Device tree overlays (`/boot/firmware/config.txt`)

```ini
dtparam=spi=on
dtoverlay=mcp2515-can0,oscillator=16000000,interrupt=23,spimaxfrequency=10000000
dtoverlay=mcp2515-can1,oscillator=16000000,interrupt=25,spimaxfrequency=10000000
dtoverlay=spi1-2cs,cs0_pin=5,cs1_pin=13
dtoverlay=mcp2515,spi1-0,oscillator=8000000,interrupt=6
dtoverlay=mcp2515,spi1-1,oscillator=8000000,interrupt=26
# Bluetooth shares the radio with Wi-Fi; the device uses Wi-Fi only
dtoverlay=disable-bt
```

### Interface names (udev rule)

```text
# /etc/udev/rules.d/70-canlog-can.rules
SUBSYSTEM=="net", ACTION=="add", KERNELS=="spi0.0", NAME="hat0"
SUBSYSTEM=="net", ACTION=="add", KERNELS=="spi0.1", NAME="hat1"
SUBSYSTEM=="net", ACTION=="add", KERNELS=="spi1.0", NAME="moda"
SUBSYSTEM=="net", ACTION=="add", KERNELS=="spi1.1", NAME="modb"
```

Any other names work if they are changed in the port lists of the modes in `config/canlog.yaml`
(the emulator programs get their port on the command line from the logger).

### Pitfalls found on the bench

- **Bring the ports up one after another.** Bringing up two MCP2515 on the same SPI bus at the
  same moment froze the Pi. The logger brings ports up strictly in sequence.
- **MCP2515 at 8 MHz** supports 250 and 500 kbit/s with the kernel's computed timings; check
  other bitrates before relying on them.
- **At a wrong bitrate in listen-only mode** the MCP2515 driver delivers corrupted frames without
  error frames. That is why bitrate detection accepts only plausible J1939 frames (29-bit, data
  length 8, EDP 0) and counts anything else as a bus error.
- **After a port restart** a socket that was open before reports `ENETDOWN` once, and the first
  frame is lost. The logger opens the request socket only after the port is up, and waits for
  the echo of its own frames before it takes the port down again, instead of a fixed delay.
- **Wi-Fi drop-outs** on the Pi Zero 2 W coincided with `brcmfmac` driver timeouts in the
  kernel log, with Wi-Fi power saving enabled; disabling power saving for field use is advisable.

## Connectors and harnesses

| Bus | Panel | Harness end | CAN-H | CAN-L | Ground |
| --- | --- | --- | --- | --- | --- |
| 1 (A) | M12 "CAN 1" | SAE J1939 9-pin | C | D | A |
| 2 (B) | M12 "CAN 2" | SAE J1962 OBD-II | 6 | 14 | 4, 5 |

Harnesses are twisted pairs; keep the stub to the vehicle backbone short. Termination rules:
[safety.md](safety.md#termination).

## Power

9–36 V from the vehicle through a DC/DC converter to 5 V, or the internal 4S Li-ion pack
(4 × 18650, 16.8 V full) with a BMS. Measured on the prototype: over 4 h on a worn pack; about
10 h estimated for new cells from the capacity and the measured current.

## Software installation on the Pi

1. Raspberry Pi OS (bookworm), user `pi`, SSH key access; overlays and udev rule as above.
2. Packages: `sudo apt install cmake ninja-build g++ pkg-config libyaml-cpp-dev libzstd-dev
   libsocketcan-dev can-utils`.
3. On the host: put the Pi's address into `deploy/deploy.local.yaml` (not in git; it overrides
   `deploy/deploy.yaml`), then `deploy/install.sh` builds and tests on the Pi and installs the
   programs and settings under `/data/canlog` without root.
4. `deploy/install.sh --system` installs the systemd service and grants the logger
   `cap_net_admin` and `cap_sys_time` (it brings CAN ports up and sets the clock from the phone).
5. The API token is generated on the Pi at the first install: `cat /data/canlog/etc/token`
   on the Pi, then enter it in the app's settings.

On a Pi of its own set `systemd.profiles: false` in `deploy/deploy.local.yaml`: the service then
starts at boot (`multi-user.target`). The author's Pi is shared with other projects that take the
CAN ports in turn, so there (`profiles: true`) the service belongs to two "profile" targets
(`proj-canlog-bench.target`, `proj-canlog-field.target`) and runs only while one of them is
active. `deploy/install.sh --system --restart` installs a new version and restarts the service.
