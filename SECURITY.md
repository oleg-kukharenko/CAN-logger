# Security

No security support is provided, and vulnerability reports are not handled.
Do not deploy this code in production or connect it to a vehicle without your own review.

What the code does to limit risk is described in [docs/safety.md](docs/safety.md) and
in the "Security model" section of [docs/architecture.md](docs/architecture.md). In short:

- the HTTP API of the logger requires a token (header `X-Token`), but it is served over plain HTTP:
  use it only on a network you trust (the device's own Wi-Fi access point or a bench LAN);
- the token is generated on the device and is never part of the repository;
- the logger runs as an unprivileged user with two file capabilities
  (CAP_NET_ADMIN to bring CAN ports up, CAP_SYS_TIME to set the clock from the phone).
