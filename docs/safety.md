# Safety

The device connects to a vehicle network and has controllers that can transmit. Read this page
before connecting it to a vehicle or to any other equipment. Using it is at your own risk; see
the disclaimer at the end.

## What the logger sends to a vehicle

- **Recording is listen-only.** The recording controller of each bus is brought up in the
  MCP2515 listen-only mode: it does not transmit, does not acknowledge frames and does not send
  error frames. Bench test I2 checks that its `tx_packets` counter stays at zero
  ([tests/I2-bitrate.md](tests/I2-bitrate.md)).
- **The bitrate is found without transmitting.** Detection only listens; a wrong bitrate never
  makes the device disturb the bus.
- **Only J1939 requests are sent,** PGN 59904 (Request), asking for parameter groups listed in
  `config/canlog.yaml` (`requests.kinds`; by default engine hours, VIN and distance). Answers that
  need the transport protocol are received through BAM or RTS/CTS; the logger then sends only the
  CTS and End-of-Message acknowledgement frames that the protocol requires.
- **Requests go through a separate controller** that is brought up only for the request window
  and brought down after it (also after a timeout). At most one request per
  `requests.min_interval_ms` (2 s by default).
- **In the logger modes (`logger-1`, `logger-2`) there is no code path for control messages.**
  The logger builds only Request and transport protocol frames. Do not add other transmissions
  for use on a vehicle.

## Generator and replay modes are for the bench only

In the generator modes (`generator-2`, `bench`) the device sends a continuous stream of vehicle
messages and answers requests as an engine ECU. In the replay modes it plays a recording back onto
the bus, and a recording of a vehicle may contain any message, including control messages.
**Never connect the device to a vehicle in these modes.** A vehicle would receive conflicting or
unexpected messages. Use them only on a desk with the device under test.

## Termination

A CAN bus needs exactly two 120 Ω terminators, one at each end (60 Ω measured between CAN-H and
CAN-L with the power off).

- **On a vehicle** the device must have no terminators: it joins the vehicle's already terminated
  backbone as a short stub (the harness is a twisted pair, keep it short). In the author's set-up
  both terminators are on bus B (CAN 2): the 120 Ω jumper of the HAT channel `hat1` and the
  jumper J1 of the module `moda`. **Remove both before connecting CAN 2 to a vehicle;** bus A
  (CAN 1) has none. A third terminator lowers the bus resistance to 40 Ω.
- **Do not connect the device to an unterminated bus.** Without termination the bus does not
  work reliably and the device may record nothing or garbage.
- **On the bench** the termination is part of the user's wiring. In the author's bench both
  terminators are on bus B and a loop cable joins the CAN 1 and CAN 2 connectors, which makes
  one correctly terminated bus with four nodes. If you separate the buses, each one needs its own two terminators.

## Electrical

- The device has its own battery. **Its ground must be connected to the vehicle ground** (J1939
  connector pin A, OBD-II pins 4/5) before CAN-H and CAN-L, otherwise the common-mode voltage of
  the transceivers is undefined.
- The 9–36 V input is for vehicle power through the DC/DC converter. The 4S Li-ion pack needs its
  BMS; do not charge or discharge it without one.
- Disconnect the device before welding, jump-starting or any other work on the vehicle's
  electrical system.

## Network access

The HTTP API that controls recording, requests and modes is protected by a token but served over
plain HTTP. Use it only on the device's own Wi-Fi or a trusted bench network. Anyone with the
token can start requests and switch the device into generator mode.

## Disclaimer

This is a prototype published as is, without warranty (Apache License 2.0, sections 7 and 8).
It has not been qualified on vehicles. Connecting equipment to a vehicle network can affect the
vehicle's behaviour; you are responsible for checking that your use is safe and allowed.
