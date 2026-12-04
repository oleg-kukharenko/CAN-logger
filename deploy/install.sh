#!/usr/bin/env bash
# deploy/install.sh — build on the Pi and install the programs, the settings
# and the systemd unit of the project. Run on the laptop after a green CI.
# Settings: deploy/deploy.yaml (and deploy/deploy.local.yaml over it, if present).
#
#   deploy/install.sh [--render-only] [--system] [--restart]
#
#   (no options)   build on the Pi, run the unit tests there, install programs
#                  and settings under /data/canlog (no root needed), copy the
#                  rendered units next to them and report whether they differ
#                  from the ones installed in the system. Running services
#                  keep running the old programs until restarted.
#   --render-only  only render the unit files into BUILD_DIR/deploy (used by CI).
#   --system       also install the units into systemd and enable them, remove
#                  the obsolete ones, set the logger's capabilities (sudo on the Pi).
#   --restart      then re-apply the active profile if it is a logger profile,
#                  so that the services restart with the new programs.
#
# The script never switches the Pi to another profile and never touches the
# files of other projects.
# shellcheck source=tools/common.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/tools/common.sh"

render_only=""
system=""
restart=""
for arg in "$@"; do
    case "$arg" in
        --render-only) render_only=1 ;;
        --system) system=1 ;;
        --restart) restart=1 ;;
        *) sed -n '2,/^# shellcheck/{/^# shellcheck/!s/^# \{0,1\}//p}' "$0" >&2; exit 2 ;;
    esac
done

dep() { yaml deploy/deploy.yaml "$1"; }

out="$(yaml ci/ci.yaml build.dir)/deploy"
units="$out/systemd"
# With the Pi profiles (systemd.profiles: true) the unit belongs to the logger
# profile targets; without them it starts at boot (multi-user.target).
if [ "$(dep systemd.profiles)" = True ]; then
    profile_lines=(-e '/^@NO_PROFILES@/d' -e 's/^@PROFILES@//')
else
    profile_lines=(-e '/^@PROFILES@/d' -e 's/^@NO_PROFILES@//')
fi

# render TEMPLATE DESTINATION — fill the @NAME@ fields of a unit template.
render() {
    mkdir -p "$(dirname "$2")"
    sed "${profile_lines[@]}" \
        -e "s|@PI_USER@|$(dep pi.user)|g" \
        -e "s|@BIN_DIR@|$(dep layout.bin_dir)|g" \
        -e "s|@ETC_DIR@|$(dep layout.etc_dir)|g" \
        -e "s|@DATA_DIR@|$(dep layout.data_dir)|g" \
        -e "s|@BENCH_TARGET@|$(dep systemd.bench_target)|g" \
        -e "s|@FIELD_TARGET@|$(dep systemd.field_target)|g" \
        -e "s|@PROJECT_MARKER@|$(dep systemd.project_marker)|g" \
        -e "s|@STOP_TIMEOUT_S@|$(dep systemd.stop_timeout_s)|g" \
        -e "s|@RESTART_DELAY_S@|$(dep systemd.restart_delay_s)|g" \
        "$1" >"$2"
}

rm -rf "$units"
for template in deploy/systemd/*.service.in; do
    render "$template" "$units/$(basename "$template" .in)"
done
if grep -rnE '@[A-Z_]+@' "$units"; then
    echo "install: a template field is not filled in" >&2
    exit 1
fi
echo "units rendered: $units"
[ -z "$render_only" ] || exit 0

src="$(dep build.src_dir)"
build="$(dep build.dir)"
bin_dir="$(dep layout.bin_dir)"
etc_dir="$(dep layout.etc_dir)"
emulator_dir="$(dep layout.emulator_dir)"
units_dir="$(dep layout.units_dir)"
system_dir="$(dep systemd.system_dir)"
programs=()
configs=()
mapfile -t programs < <(dep install.programs)
mapfile -t configs < <(dep install.configs)
scenarios=()
mapfile -t scenarios < <(dep install.scenarios)
scenario_dir="$(yaml config/canlog.yaml generators.scenario_dir)"
obsolete=()
mapfile -t obsolete < <(dep systemd.obsolete)
enable_units=()
mapfile -t enable_units < <(dep systemd.enable)

echo "== build and unit tests on the Pi"
pi_sync_sources "$out/pi-stage" "$src"
pi_ssh "set -e
    mkdir -p '$build'
    cd '$src'
    cmake --preset release -B '$build' >/dev/null
    flock '$(pi_build_lock)' nice cmake --build '$build' -j '$(dep build.jobs)'
    ctest --test-dir '$build' --output-on-failure -LE vcan"

echo "== install programs and settings (no root)"
pi_ssh "set -e
    mkdir -p '$bin_dir' '$etc_dir' '$emulator_dir' '$units_dir' '$scenario_dir'
    cd '$src'
    '$build/logger/canlog-recorder' --config config/canlog.yaml --check-config
    # Replace through a rename: a running program keeps its old file.
    put() { install -m \"\$1\" \"\$2\" \"\$3.new\" && mv \"\$3.new\" \"\$3\"; }
    for p in ${programs[*]}; do put 755 '$build'/\$p '$bin_dir'/\$(basename \$p); done
    for c in ${configs[*]}; do put 644 \$c '$etc_dir'/\$(basename \$c); done
    ls -l '$bin_dir' '$etc_dir'"

# Generator scenarios: each checked by the programs that read it, then
# installed as SCENARIO_DIR/NAME.yaml. A scenario of the local settings may
# lie outside the repository: it is sent along.
echo "== generator scenarios"
for scenario in "${scenarios[@]}"; do
    name="$(basename "$scenario")"
    rsync -a -e "$(pi_rsh)" "$scenario" "$(pi_target):$scenario_dir/.$name.new"
    pi_ssh "set -e
        for p in bus-gen ecu-sim; do '$bin_dir'/\$p --config '$scenario_dir/.$name.new' --check-config; done
        mv '$scenario_dir/.$name.new' '$scenario_dir/$name'"
done

# The token of the HTTP API: made on the Pi once, never replaced, never
# printed or copied off the Pi. The phone's settings take it by hand.
token_file="$(yaml config/canlog.yaml http.token_file)"
echo "== API token"
pi_ssh "set -e
    if [ -s '$token_file' ]; then
        echo 'token kept: $token_file'
    else
        umask 077
        mkdir -p \"\$(dirname '$token_file')\"
        head -c '$(dep install.token_bytes)' /dev/urandom | base64 | tr '+/' '-_' > '$token_file.new'
        mv '$token_file.new' '$token_file'
        echo 'token created: $token_file (cat it on the Pi to enter it in the app)'
    fi
    chmod 600 '$token_file'"

rsync -a --delete -e "$(pi_rsh)" "$units/" "$(pi_target):$units_dir/"

# Lists the unit files that differ from the installed ones (exit 1 if any).
compare="cd '$units_dir' && rc=0 && for f in \$(find . -type f | sort); do
    cmp -s \"\$f\" '$system_dir'/\"\$f\" || { echo \"  differs: \$f\"; rc=1; }; done; exit \$rc"

if [ -n "$system" ]; then
    echo "== install units into systemd (sudo)"
    pi_ssh "set -e
        cd '$units_dir'
        for f in \$(find . -type f | sort); do
            sudo -n install -D -m 644 \"\$f\" '$system_dir'/\"\$f\"
        done
        # Units this version no longer has (the logger now starts the generators).
        for u in ${obsolete[*]}; do
            if [ -e '$system_dir'/\$u ]; then
                sudo -n systemctl stop \$u 2>/dev/null || true
                sudo -n systemctl disable \$u 2>/dev/null || true
                sudo -n rm -rf '$system_dir'/\$u
                echo \"removed \$u\"
            fi
        done
        sudo -n systemctl daemon-reload
        # [Install] WantedBy= attaches them to the targets of the unit.
        sudo -n systemctl enable ${enable_units[*]}"
fi
cap_program="$bin_dir/$(dep capabilities.program)"
cap_list="$(dep capabilities.caps)"
if [ -n "$system" ]; then
    echo "== capabilities of $cap_program (sudo)"
    pi_ssh "set -e
        sudo -n '$(dep capabilities.setcap)' '$cap_list' '$cap_program'
        '$(dep capabilities.getcap)' '$cap_program'"
elif ! pi_ssh "'$(dep capabilities.getcap)' '$cap_program' | grep -q ."; then
    echo "$cap_program has no capabilities (replacing the file drops them): run with --system" >&2
fi

if pi_ssh "$compare"; then
    echo "units in systemd: up to date"
else
    echo "units in systemd are NOT the ones of this version: run with --system" >&2
    [ -z "$restart" ] || { echo "install: not restarting with outdated units" >&2; exit 1; }
fi

if [ -n "$restart" ]; then
    if [ "$(dep systemd.profiles)" = True ]; then
        echo "== restart the active logger profile"
        pi_ssh "active=\$(cat '$(dep systemd.proj_state)')
            case \"\$active\" in
                canlog-*) '$(dep systemd.proj)' \"\$active\" ;;
                *) echo \"active profile is \$active: nothing restarted\" ;;
            esac"
    else
        echo "== restart the logger"
        pi_ssh "sudo -n systemctl restart ${enable_units[*]}"
    fi
fi
