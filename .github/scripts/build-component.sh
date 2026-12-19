#!/bin/bash
set -euo pipefail
component=${1:?component name}
hit=${2:-}
attempts=1
if [[ $component == atl ]]; then
    # Temurin 8's ARM32 JIT occasionally crashes in dx on a different jar
    # each time. A retry can reuse the classes already compiled.
    attempts=3
fi
for ((attempt=1; attempt<=attempts; attempt++)); do
    if sudo -E env "PATH=$PATH" bash runtime-build/build/32/ci.sh comp "$component" "$hit"; then
        exit 0
    fi
    echo "::warning::$component build attempt $attempt of $attempts failed"
done
exit 1
