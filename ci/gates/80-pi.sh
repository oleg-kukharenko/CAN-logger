#!/usr/bin/env bash
# needs: pi
# Build and unit tests on the target: the sources are copied to the Pi, built
# there with the same CMake preset and tested. Works in its own directories
# (ci.yaml: pi.src_dir, pi.build_dir); the deployed logger and the emulator are
# not touched, no CAN port is used.
# shellcheck source=ci/lib.sh
source "$(dirname "$0")/../lib.sh"

src="$(cfg pi.src_dir)"
build="$(cfg pi.build_dir)"
jobs="$(cfg pi.jobs)"

pi_sync_sources "$BUILD_DIR/pi-stage" "$src"
pi_ssh "set -e
    cd '$src'
    mkdir -p '$build'
    cmake --preset release -B '$build/release'
    flock '$(pi_build_lock)' nice cmake --build '$build/release' -j '$jobs'
    ctest --test-dir '$build/release' --output-on-failure -LE vcan
    '$build/release/logger/canlog-recorder' --config config/canlog.yaml --check-config
    '$build/release/emulator/bus-gen' --config config/emulator.yaml --check-config
    '$build/release/emulator/ecu-sim' --config config/emulator.yaml --check-config
    file -b '$build/release/logger/canlog-recorder' | cut -d, -f1-2"
