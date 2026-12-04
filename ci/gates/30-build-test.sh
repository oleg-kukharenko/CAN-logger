#!/usr/bin/env bash
# Build everything (warnings are errors) and run the unit tests (the tests
# that need a CAN interface run in 45-integration).
# shellcheck source=ci/lib.sh
source "$(dirname "$0")/../lib.sh"

cmake --preset release -B "$BUILD_DIR/release"
cmake --build "$BUILD_DIR/release" -j "$JOBS"
ctest --test-dir "$BUILD_DIR/release" --output-on-failure -j "$JOBS" -LE vcan
