#!/usr/bin/env bash
# after: 30-build-test
# Static analysis of our C++: clang-tidy and cppcheck.
# (uses the compile_commands.json of the build gate).
# shellcheck source=ci/lib.sh
source "$(dirname "$0")/../lib.sh"

db="$BUILD_DIR/release/compile_commands.json"
[ -f "$db" ] || { echo "no $db: run the build gate first" >&2; exit 1; }

# Production sources follow .clang-tidy; test sources (*/tests/*) follow
# ci/clang-tidy-tests.yaml, which inherits it.
sources=()
tests=()
while IFS= read -r -d '' f; do
    case "$f" in
        */tests/*.cpp) tests+=("$f") ;;
        *.cpp) sources+=("$f") ;;
    esac
done < <(own_cpp_files)
echo "clang-tidy: ${#sources[@]} sources, ${#tests[@]} tests"
tidy=(clang-tidy -p "$BUILD_DIR/release" --quiet --warnings-as-errors='*')
printf '%s\0' "${sources[@]}" | xargs -0 -n 1 -P "$JOBS" "${tidy[@]}"
printf '%s\0' "${tests[@]}" |
    xargs -0 -n 1 -P "$JOBS" "${tidy[@]}" --config-file=ci/clang-tidy-tests.yaml

# cppcheck: everything the build compiles (defines and include paths come from
# the compile database) except the code kept "as is".
as_is=()
cfg_list as_is sources.as_is
ignore=()
for d in "${as_is[@]}"; do ignore+=(-i "$d" "--suppress=*:*/$d/*"); done
mkdir -p "$BUILD_DIR/cppcheck"
cppcheck --project="$db" "${ignore[@]}" \
    --enable=warning,performance,portability --inline-suppr \
    --suppress=missingIncludeSystem --error-exitcode=1 \
    --cppcheck-build-dir="$BUILD_DIR/cppcheck" | { grep -v '^[0-9]*/[0-9]* files checked' || true; }
