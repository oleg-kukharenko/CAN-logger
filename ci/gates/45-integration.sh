#!/usr/bin/env bash
# after: 30-build-test
# after: 40-sanitize
# Integration tests on a virtual CAN bus (CTest label "vcan"), in the optimised
# and in the sanitizer build.
# The interfaces (ci.yaml: test.can_interface, test.request_interface) are
# ours alone: other projects keep traffic on vcan0/vcan1.
# shellcheck source=ci/lib.sh
source "$(dirname "$0")/../lib.sh"

# Creates the virtual interface when it is missing and brings it up.
ensure_vcan() {
    if ! ip link show "$1" >/dev/null 2>&1; then
        sudo -n ip link add dev "$1" type vcan
    fi
    if ! ip -brief link show "$1" | grep -Eq '\bUP\b|UNKNOWN'; then
        sudo -n ip link set "$1" up
    fi
}

# Creates the vxcan pair when it is missing and brings both ends up.
ensure_vxcan() {
    if ! ip link show "$1" >/dev/null 2>&1; then
        sudo -n ip link add dev "$1" type vxcan peer name "$2"
    fi
    for end in "$1" "$2"; do
        if ! ip -brief link show "$end" | grep -Eq '\bUP\b|UNKNOWN'; then
            sudo -n ip link set "$end" up
        fi
    done
}

CANLOG_TEST_CAN_IF="$(cfg test.can_interface)"
CANLOG_TEST_REQUEST_IF="$(cfg test.request_interface)"
extra=()
pair=()
cfg_list extra test.extra_interfaces
cfg_list pair test.replay_pair
for name in "$CANLOG_TEST_CAN_IF" "$CANLOG_TEST_REQUEST_IF" "${extra[@]}"; do
    ensure_vcan "$name"
done
ensure_vxcan "${pair[0]}" "${pair[1]}"
CANLOG_TEST_CAN_IF2="${extra[0]}"
CANLOG_TEST_CAN_IF3="${extra[1]}"
CANLOG_TEST_REPLAY_IF="${pair[0]}"
CANLOG_TEST_REPLAY_PEER_IF="${pair[1]}"
export CANLOG_TEST_CAN_IF CANLOG_TEST_REQUEST_IF CANLOG_TEST_CAN_IF2 CANLOG_TEST_CAN_IF3 \
    CANLOG_TEST_REPLAY_IF CANLOG_TEST_REPLAY_PEER_IF
for build in release sanitize; do
    ctest --test-dir "$BUILD_DIR/$build" --output-on-failure -L vcan --no-tests=error
done
