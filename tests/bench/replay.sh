#!/usr/bin/env bash
# tests/bench/replay.sh: replay on the bench. Copies a recording of the
# logger into its log directory, switches to replay.mode, starts capturing
# the replayed bus on replay.capture_port (candump, on the Pi), plays the
# recording, and compares what arrived with the recording
# (tests/bench/replay_compare.py): identifiers, data, order, gaps.
# Output: Markdown for the test report (docs/tests/). Ends in the mode the
# logger was in.
#
#   tests/bench/replay.sh RECORDING   (a plain .dump file of this logger)
# shellcheck source=tools/common.sh
source "$(dirname "$0")/../../tools/common.sh"

recording=${1:?usage: tests/bench/replay.sh RECORDING}
bench=tests/bench/bench.yaml
api=$(yaml $bench logger.api)
switch_timeout=$(yaml $bench logger.switch_timeout_s)
mode=$(yaml $bench replay.mode)
capture_port=$(yaml $bench replay.capture_port)
speed=$(yaml $bench replay.speed)
tail_s=$(yaml $bench replay.tail_s)
token_file=$(yaml config/canlog.yaml http.token_file)
log_dir=$(yaml config/canlog.yaml storage.log_dir)
name=$(basename "$recording")
capture=/tmp/canlog-replay-capture.log

api_call() {
    local data=""
    if [ $# -ge 3 ]; then
        data="-d '$3'"
    fi
    pi_ssh "curl -s --max-time 10 -X $1 -H \"X-Token: \$(cat '$token_file')\" \
        -H 'Content-Type: application/json' $data '$api$2'"
}

field() {
    python3 -c "import json, sys; s = json.load(sys.stdin); print($1)"
}

switch_to() {
    api_call POST /mode "{\"mode\":\"$1\"}" >/dev/null
    local waited=0
    until [ "$(api_call GET /status | field 's["mode"] + str(s["switching"])')" = "$1False" ]; do
        waited=$((waited + 1))
        [ "$waited" -le "$switch_timeout" ] || { echo "mode $1: switch not done" >&2; exit 1; }
        sleep 1
    done
}

before=$(api_call GET /status | field 's["mode"]')
rsync -a -e "$(pi_rsh)" "$recording" "$(pi_target):$log_dir/$name"
switch_to "$mode"
pi_ssh "rm -f $capture; nohup candump -L $capture_port >$capture 2>/dev/null </dev/null & echo \$! >$capture.pid"
api_call POST /replay "{\"file\":\"$name\",\"speed\":$speed}" >/dev/null
until [ "$(api_call GET /status | field 's["replay"]["state"]')" != playing ]; do
    sleep 1
done
sleep "$tail_s"
pi_ssh "kill \$(cat $capture.pid); rm -f $capture.pid"
replay=$(api_call GET /status | field 'json.dumps(s["replay"])')
switch_to "$before"

local_capture=$(mktemp)
trap 'rm -f "$local_capture"' EXIT
rsync -a -e "$(pi_rsh)" "$(pi_target):$capture" "$local_capture"
echo "Recording \`$name\`, played in mode \`$mode\` at speed $speed, captured on \`$capture_port\`."
echo
echo "Replay status: \`$replay\`"
echo
echo "| Check | Result |"
echo "| --- | --- |"
python3 tests/bench/replay_compare.py "$recording" "$local_capture"
