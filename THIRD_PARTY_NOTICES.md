# Third-party notices

The project's own code is under the Apache License 2.0 (see `LICENSE`). It uses the
components below under their own licenses.

## Vendored in this repository (`third_party/`)

Each directory keeps the original license file. Versions and SHA-256 hashes: `third_party/README.md`.

| Component | Version | License | Used for |
| --- | --- | --- | --- |
| doctest | 2.4.12 | MIT | C++ unit tests (not part of the programs) |
| cpp-httplib | 0.18.3 | MIT | HTTP API of the logger |
| nlohmann/json | 3.11.3 | MIT | JSON in the HTTP API |

## System libraries (installed from the distribution, linked dynamically)

| Component | Version tested (Ubuntu 24.04 / Raspberry Pi OS) | License | Used for |
| --- | --- | --- | --- |
| yaml-cpp | 0.8.0 / 0.7.0 | MIT | settings files |
| zstd (libzstd) | 1.5.5 / 1.5.4 | BSD-3-Clause or GPL-2.0 (dual; used under BSD) | compression of closed log files |
| libsocketcan | 0.0.12 | LGPL-2.1-or-later | CAN port state and bitrate |

The LGPL libraries are linked dynamically and are not modified; a binary built from this
repository can be relinked against another version of them.

## Flutter application (`app/`, fetched by `flutter pub get`)

| Package | Version (`app/pubspec.lock`) | License |
| --- | --- | --- |
| Flutter SDK | 3.50.1 | BSD-3-Clause |
| material_ui | 1.12.0 | BSD-3-Clause |
| path_provider | 2.1.5 | BSD-3-Clause |
| share_plus | 13.3.1 | BSD-3-Clause |
| shared_preferences | 2.5.3 | BSD-3-Clause |
| yaml | 3.1.4 | MIT |
| flutter_lints (development only) | 5.0.0 | BSD-3-Clause |

Transitive packages are listed in `app/pubspec.lock`; the app shows all their licenses on
its Licenses screen (Flutter `LicenseRegistry`).

## Copied from the author's earlier project

`libs/cancore` and `libs/j1939req` (C) were written by the author of this repository for an
earlier project and are included unchanged under the same Apache License 2.0
(origin and hashes: `libs/*/ORIGIN.md`).

## External tools (not distributed)

`can-utils` (GPL-2.0) and the Linux kernel CAN drivers and device-tree overlays (GPL-2.0) are
used as installed on the system; nothing from them is copied into this repository.

## Data

`config/j1939.yaml` (17 PGNs) contains definitions published in public SAE J1939-71 /
FMS summaries; it is not a copy of the SAE J1939 Digital Annex. Use your own copy of the
Digital Annex for the complete database.

## Hardware model

The enclosure and part models in `hardware/` were made by the author; bought parts are modelled
from typical published dimensions, not from vendor CAD files.
