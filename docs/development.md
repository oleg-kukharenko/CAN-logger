# Development notes

For anyone who forks the project. The repository is not maintained; see [../SUPPORT.md](../SUPPORT.md).

## Rules the code follows

- One repository for the logger, the app, the emulator, deployment and CI.
- Programs apart from data, both in the repository and on the device.
- No tunable values in code: ports, addresses, periods, paths and limits are in YAML, and gate
  `60-config` fails on known patterns (port names, IP addresses, `/data/` paths, bitrates...).
  The patterns are in `ci/ci.yaml` (`hardcode`).
- Settings files are read strictly: a missing, unknown or repeated key, a wrong type or a value
  out of range is an error with file, line and key. Programs offer `--config FILE --check-config`.
- No change is finished until the whole `ci/run.sh` passes.

## Local CI

```sh
ci/run.sh              # all gates, including the build and tests on the Pi
ci/run.sh --no-pi      # without the Pi; the verdict is INCOMPLETE (exit code 3)
ci/run.sh format lint  # only the named gates
```

Only one run at a time: a second one exits at once with code 2 (lock file `build/ci/.lock`).
Logs: `build/ci/NAME.log`; summary: `build/ci/report.txt`.

A new gate is a new file `ci/gates/NN-name.sh`. A line `# needs: pi` marks a gate that needs the
Pi; a line `# after: NAME` marks a gate that depends on another one: if that one failed, the
dependent gate is reported as BLOCKED and not run.

Git hooks (`git config core.hooksPath .githooks`): `format` and `lint` before a commit, the whole
CI before a push. The pre-push hook includes the Pi gate: without a Pi configured in
`deploy/deploy.local.yaml`, do not enable the hooks, and run `ci/run.sh --no-pi` by hand.

Tools on the host (Ubuntu 24.04 versions): CMake 3.28, Ninja, GCC 13, pkg-config, the `-dev`
libraries of the build, clang-format and clang-tidy 18, cppcheck 2.13, shellcheck, yamllint,
Python 3 with PyYAML, `systemd-analyze`, `flock`, and for the Pi gate `ssh` and `rsync`. The app
needs Flutter 3.50.1 at `flutter.bin_dir` of `ci/ci.yaml`
(`git clone --depth 1 --branch 3.50.1 https://github.com/flutter/flutter.git ~/flutter-canlog`),
JDK 17 and the Android SDK with the NDK for `flutter build apk`. Gate `45-integration` creates the virtual CAN interfaces
`vcanlog0`, `vcanlog1` with `sudo -n ip link add ... type vcan` if they do not exist.

## Build presets

```sh
cmake --preset release && cmake --build build/release && ctest --preset release -LE vcan
cmake --preset sanitize && cmake --build build/sanitize && ctest --preset sanitize -LE vcan
```

Tests labelled `vcan` need the virtual CAN interfaces and two environment variables:
`CANLOG_TEST_CAN_IF=vcanlog0 CANLOG_TEST_REQUEST_IF=vcanlog1 ctest --test-dir build/release -L vcan`,
or simply `ci/run.sh build-test sanitize integration`.

## Building on the Pi

The Pi Zero 2 W has 426 MB of usable RAM; one compiler process takes up to 354 MB. Builds on the
Pi therefore run with one job (`build.jobs` in `deploy/deploy.yaml`, `pi.jobs` in `ci/ci.yaml`)
and under a lock file so that CI and installation never build at the same time. `cpp-httplib` is
split into a header and a source file for the same reason (see `third_party/README.md`).

## Settings files

| File | Read by | Check |
| --- | --- | --- |
| `config/canlog.yaml` | `canlog-recorder` | `canlog-recorder --config FILE --check-config` |
| `config/emulator.yaml` | `bus-gen`, `ecu-sim` | `bus-gen --config FILE --check-config` |
| `config/j1939.yaml` | logger (recognised PGNs), app (decoding; a copy in `app/assets/`) | gate `60-config` checks both copies are equal |
| `app/assets/defaults.yaml` | app | app tests |
| `deploy/deploy.yaml` (+ `deploy/deploy.local.yaml`, not in git) | `deploy/install.sh`, CI | the scripts stop on a missing key |
| `ci/ci.yaml` | `ci/run.sh` | the scripts stop on a missing key |

The schema of the logger settings is the set of structures in
`libs/config/include/canlog/config.hpp`.

## Third-party code

`third_party/` holds single-header libraries with pinned versions and hashes
(`third_party/README.md`). To update one: replace the files, update the table, run CI.
