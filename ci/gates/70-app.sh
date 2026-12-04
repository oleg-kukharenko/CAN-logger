#!/usr/bin/env bash
# The Flutter application: analysis, tests, debug APK.
# shellcheck source=ci/lib.sh
source "$(dirname "$0")/../lib.sh"

flutter="$(cfg flutter.bin_dir)/flutter"
# The SDK of the project, at the version the settings name.
want="$(cfg flutter.version)"
have="$("$flutter" --version --machine | python3 -c 'import json, sys; print(json.load(sys.stdin)["frameworkVersion"])')"
if [ "$have" != "$want" ]; then
    echo "Flutter $have at $(cfg flutter.bin_dir), ci.yaml asks for $want" >&2
    exit 1
fi
cd app
"$flutter" pub get --enforce-lockfile
"$flutter" analyze --fatal-infos
"$flutter" test --reporter expanded
"$flutter" build apk --debug
