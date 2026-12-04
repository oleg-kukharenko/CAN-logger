#!/usr/bin/env bash
# Deployment files: the unit templates render completely from the settings.
# Nothing is sent to the Pi.
# shellcheck source=ci/lib.sh
source "$(dirname "$0")/../lib.sh"

deploy/install.sh --render-only
# The programs the units start exist only on the Pi: those complaints are
# expected here and filtered out; anything else is a real problem.
{ systemd-analyze verify --man=no "$BUILD_DIR"/deploy/systemd/*.service 2>&1 || true; } |
    { grep -vE 'is not executable|No such file or directory|Failed to load|not found' || true; } |
    tee "$BUILD_DIR/deploy/verify.txt"
if [ -s "$BUILD_DIR/deploy/verify.txt" ]; then
    echo "systemd-analyze reports problems in the rendered units" >&2
    exit 1
fi
