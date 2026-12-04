#!/usr/bin/env bash
# Shell scripts (shellcheck) and YAML files (yamllint).
# shellcheck source=ci/lib.sh
source "$(dirname "$0")/../lib.sh"

shell_dirs=()
cfg_list shell_dirs sources.shell
scripts=()
while IFS= read -r -d '' f; do
    case "$f" in
        *.sh) scripts+=("$f") ;;
        *) if head -c 64 "$f" | grep -Eqa '^#!.*\b(ba)?sh\b'; then scripts+=("$f"); fi ;;
    esac
done < <(tracked_files "${shell_dirs[@]}")
echo "shellcheck: ${#scripts[@]} files"
shellcheck --external-sources "${scripts[@]}"

yaml_files=()
while IFS= read -r -d '' f; do
    yaml_files+=("$f")
done < <(tracked_files '*.yaml' '*.yml' ':!:app/pubspec.lock')
echo "yamllint: ${#yaml_files[@]} files"
yamllint --strict "${yaml_files[@]}"

python3 -m py_compile tools/*.py tests/bench/*.py
