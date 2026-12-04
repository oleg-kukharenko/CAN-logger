# shellcheck shell=bash
# Common part of the CI gates: sourced, never run.
# shellcheck source=tools/common.sh
source "$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/tools/common.sh"

# cfg KEY.PATH — a value of ci/ci.yaml (a list: one item per line).
cfg() {
    yaml ci/ci.yaml "$1"
}

# cfg_list VAR KEY.PATH — a list of ci/ci.yaml into the array VAR.
cfg_list() {
    local out
    out="$(cfg "$2")"
    mapfile -t "$1" <<<"$out"
}

BUILD_DIR="$(cfg build.dir)"
JOBS="$(cfg build.jobs)"
if [ "$JOBS" -eq 0 ]; then JOBS="$(nproc)"; fi
export BUILD_DIR JOBS

# own_cpp_files — our C++ sources, NUL-separated.
own_cpp_files() {
    local dirs=()
    cfg_list dirs sources.cpp
    local globs=() d
    for d in "${dirs[@]}"; do
        globs+=("$d/*.cpp" "$d/*.hpp")
    done
    tracked_files "${globs[@]}"
}
