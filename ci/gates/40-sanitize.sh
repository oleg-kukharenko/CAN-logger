#!/usr/bin/env bash
# The same tests under AddressSanitizer and UndefinedBehaviorSanitizer.
# shellcheck source=ci/lib.sh
source "$(dirname "$0")/../lib.sh"

cmake --preset sanitize -B "$BUILD_DIR/sanitize"
cmake --build "$BUILD_DIR/sanitize" -j "$JOBS"
ctest --test-dir "$BUILD_DIR/sanitize" --output-on-failure -j "$JOBS" -LE vcan
