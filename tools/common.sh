# shellcheck shell=bash
# Common part of the project scripts (CI and deployment): sourced, never run.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
# A git hook runs with these set to this repository; tools that use git
# themselves (the Flutter SDK reads its own version from its checkout) would
# read ours instead. git finds this repository from ROOT without them.
unset GIT_DIR GIT_INDEX_FILE GIT_WORK_TREE GIT_PREFIX GIT_OBJECT_DIRECTORY

# yaml FILE KEY.PATH — a value of a YAML file (a list: one item per line).
yaml() {
    python3 "$ROOT/tools/cfg.py" "$ROOT/$1" "$2"
}

# tracked_files PATHSPEC... — files of the repository (tracked or new, not
# ignored), NUL-separated.
tracked_files() {
    git ls-files -z --cached --others --exclude-standard -- "$@"
}

# Access to the Pi: deploy/deploy.yaml, section pi.
pi_target() {
    echo "$(yaml deploy/deploy.yaml pi.user)@$(yaml deploy/deploy.yaml pi.host)"
}

pi_rsh() {
    echo "ssh -i $(yaml deploy/deploy.yaml pi.ssh_key) -o BatchMode=yes" \
        "-o ConnectTimeout=$(yaml deploy/deploy.yaml pi.connect_timeout_s)"
}

# pi_ssh COMMAND — run a command on the Pi.
pi_ssh() {
    # shellcheck disable=SC2046 # the ssh command line is split into words on purpose
    $(pi_rsh) "$(pi_target)" "$@"
}

# pi_sync_sources STAGE_DIR REMOTE_DIR — an exact copy of the repository
# files (without the application) on the Pi. Staged locally first, so that
# files deleted here disappear there as well.
# The lock every build on the Pi takes: CI and installation wait for each
# other instead of building at once (two builds do not fit its memory).
pi_build_lock() {
    yaml deploy/deploy.yaml pi.build_lock
}

pi_sync_sources() {
    local stage="$1" remote="$2"
    rm -rf "$stage"
    mkdir -p "$stage"
    tracked_files . ':!:app' | rsync -a --from0 --files-from=- ./ "$stage/"
    pi_ssh "mkdir -p '$remote'"
    # By content, without the laptop's times: a changed file gets the time of
    # the copy, so the build on the Pi sees it as newer than its old object
    # (with -a, a source edited before the last build on the Pi kept an older
    # time and its stale object was linked — 29.11). Unchanged files are left
    # alone: no full rebuild.
    rsync -rlp --checksum --delete -e "$(pi_rsh)" "$stage/" "$(pi_target):$remote/"
}
