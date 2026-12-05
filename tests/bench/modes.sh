#!/usr/bin/env bash
# tests/bench/modes.sh: every device mode on the bench, through the HTTP API of
# the running logger service. For each mode of bench.yaml (modes.run): switch,
# wait, then report the recording ports (bitrate, frames/s, state), the
# generators (running, restarts), the request port with one request, and the
# overall state. Ends in modes.final.
# Output: a Markdown table for the test report (docs/tests/).
# shellcheck source=tools/common.sh
source "$(dirname "$0")/../../tools/common.sh"

bench=tests/bench/bench.yaml
api=$(yaml $bench logger.api)
switch_timeout=$(yaml $bench logger.switch_timeout_s)
settle=$(yaml $bench modes.settle_s)
request=$(yaml $bench modes.request)
final=$(yaml $bench modes.final)
mapfile -t modes < <(yaml $bench modes.run)
token_file=$(yaml config/canlog.yaml http.token_file)

# api_call METHOD PATH [BODY] — the logger's HTTP API, on the Pi (the token
# stays there).
api_call() {
    local data=""
    if [ $# -ge 3 ]; then
        data="-d '$3'"
    fi
    pi_ssh "curl -s --max-time 10 -X $1 -H \"X-Token: \$(cat '$token_file')\" \
        -H 'Content-Type: application/json' $data '$api$2'"
}

field() {  # field PYTHON-EXPRESSION — of the status JSON on stdin, as `s`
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

echo "| Mode | State | Recording ports (bitrate, frames/s, state) | Generators | Request port | Request ($request) |"
echo "| --- | --- | --- | --- | --- | --- |"
for mode in "${modes[@]}"; do
    switch_to "$mode"
    sleep "$settle"
    status=$(api_call GET /status)
    result="-"
    if [ "$(field 's["request_port"] is not None' <<<"$status")" = True ]; then
        id=$(api_call POST /request "{\"what\":\"$request\"}" | field 's.get("id", s.get("error"))')
        result=$id  # a refusal: the error code instead of an id
        if [[ $id =~ ^[0-9]+$ ]]; then
            sleep 2
            result=$(api_call GET "/request/$id" |
                field '" ".join(str(s.get(k, "")) for k in ("result", "value", "unit"))')
        fi
    fi
    python3 tests/bench/status_row.py "$result" <<<"$status"
done
switch_to "$final"
echo
echo "Left in mode $final."
