#!/usr/bin/env bash
# after: 30-build-test
# Settings: every YAML file of config/ is accepted by the logger, and the
# program sources carry no tunable values (ci.yaml: hardcode).
# shellcheck source=ci/lib.sh
source "$(dirname "$0")/../lib.sh"

recorder="$BUILD_DIR/release/logger/canlog-recorder"
[ -x "$recorder" ] || { echo "no $recorder: run the build gate first" >&2; exit 1; }

# Every file of config/ has the program that reads it; a file without a
# reader is an error, so that a new file cannot stay unchecked.
for f in config/*.yaml; do
    case "$(basename "$f")" in
        canlog.yaml) "$recorder" --config "$f" --check-config ;;
        j1939.yaml)
            # Read by the logger (its PGNs; logger test pgn_set) and by the
            # application, which keeps a copy: the two must not differ.
            cmp "$f" app/assets/j1939.yaml ||
                { echo "app/assets/j1939.yaml differs from $f: copy it" >&2; exit 1; }
            ;;
        emulator.yaml)
            "$BUILD_DIR/release/emulator/bus-gen" --config "$f" --check-config
            "$BUILD_DIR/release/emulator/ecu-sim" --config "$f" --check-config
            ;;
        *) echo "$f: no program checks this file (add it to $0)" >&2; exit 1 ;;
    esac
done

# The check itself must reject a bad file, or the loop above proves nothing.
bad="$(mktemp)"
trap 'rm -f "$bad"' EXIT
sed 's/^  port:.*/  prot: 1/' config/canlog.yaml >"$bad"
if "$recorder" --config "$bad" --check-config; then
    echo "a settings file with an unknown key was accepted" >&2
    exit 1
fi

# The emulator's check must reject a bad scenario too.
sed 's/^      tick_ms:/      tick:/' config/emulator.yaml >"$bad"
for program in bus-gen ecu-sim; do
    if "$BUILD_DIR/release/emulator/$program" --config "$bad" --check-config 2>/dev/null; then
        echo "$program accepted a scenario with an unknown key" >&2
        exit 1
    fi
done

# The logger's generators play buses of its boot scenario: the scenario must
# be installed (deploy.yaml install.scenarios) and have every bus a mode names.
python3 - config/canlog.yaml deploy/deploy.yaml <<'PY'
import os, sys, yaml
canlog = yaml.safe_load(open(sys.argv[1], encoding="utf-8"))
deploy = yaml.safe_load(open(sys.argv[2], encoding="utf-8"))
name = canlog["generators"]["scenario"]
files = {os.path.splitext(os.path.basename(f))[0]: f for f in deploy["install"]["scenarios"]}
if name not in files:
    sys.exit(f"generators.scenario {name}: not among deploy.yaml install.scenarios {sorted(files)}")
buses = {b["name"] for b in yaml.safe_load(open(files[name], encoding="utf-8"))["buses"]}
for mode in canlog["device"]["modes"]:
    for g in mode["generators"]:
        if g["bus"] not in buses:
            sys.exit(f"mode {mode['name']}: bus {g['bus']} is not in {files[name]} {sorted(buses)}")
print(f"generators: scenario {name} ({files[name]}) has the buses of every mode")
PY

# The app's bench panel returns the VIN answer to its normal pace with
# "vin slow N", whichever bus it targets: N must be the gap of every bus of
# the emulator's scenario.
mapfile -t gaps < <(python3 -c '
import sys, yaml
for bus in yaml.safe_load(open(sys.argv[1], encoding="utf-8"))["buses"]:
    print(bus["name"], bus["ecu_sim"]["answer_packet_gap_ms"])
' config/emulator.yaml)
[ "${#gaps[@]}" -gt 0 ] || { echo "config/emulator.yaml: no buses" >&2; exit 1; }
for line in "${gaps[@]}"; do
    read -r bus gap <<<"$line"
    grep -Eq "label: Normal pace, target: ecu, cmd: vin slow $gap\}" app/assets/bench_commands.yaml || {
        echo "app/assets/bench_commands.yaml: Normal pace must be 'vin slow $gap'" \
            "(config/emulator.yaml, bus $bus: ecu_sim.answer_packet_gap_ms)" >&2
        exit 1
    }
done
echo "bench commands: VIN normal pace matches the emulator on every bus (${gaps[*]})"

paths=()
patterns=()
cfg_list paths hardcode.paths
cfg_list patterns hardcode.patterns
args=()
for p in "${patterns[@]}"; do args+=(-e "$p"); done
found="$(tracked_files "${paths[@]}" | xargs -0 --no-run-if-empty grep -nE "${args[@]}" || true)"
if [ -n "$found" ]; then
    echo "tunable values in program sources (move them to YAML):" >&2
    echo "$found" >&2
    exit 1
fi
echo "hardcode: clean (${#patterns[@]} patterns, paths: ${paths[*]})"
