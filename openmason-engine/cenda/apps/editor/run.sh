#!/usr/bin/env bash
# Builds the C++ editor (only what changed) and starts it; the IntelliJ run configuration "Open Mason" is this script.
# Arguments go to the editor: a project, a model, or --help. A failed build starts nothing.
set -euo pipefail
cenda="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
(
    cd "$cenda"
    cmake --preset editor
    cmake --build --preset editor --parallel "$("$BASH" ./build-jobs.sh || echo 4)" --target openmason
)
exec "$cenda/build/release/apps/editor/openmason" "$@"
