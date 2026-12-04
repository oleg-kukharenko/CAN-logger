#!/usr/bin/env bash
# Formatting: clang-format for our C++, dart format for the application.
# shellcheck source=ci/lib.sh
source "$(dirname "$0")/../lib.sh"

own_cpp_files | xargs -0 --no-run-if-empty clang-format --dry-run --Werror

# dart format takes the language version of the package from its resolved
# dependencies: without them (a fresh checkout) it formats by other rules.
(cd app && "$(cfg flutter.bin_dir)/flutter" pub get --enforce-lockfile >/dev/null)
dart="$(cfg flutter.bin_dir)/dart"
"$dart" format --output=none --set-exit-if-changed app/lib app/test
