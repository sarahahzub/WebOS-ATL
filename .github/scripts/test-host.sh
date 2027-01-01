#!/bin/bash
# Use the same commands locally and on the release runner.
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sh runtime-build/tests/avb-same.sh
python3 -B runtime-build/tests/drm-cutout/run.py
python3 -B native/atlvdec/capstest.py
python3 -B native/atlcbe/bridgetest.py
python3 -B native/atlvdec/sstest.py
gcc -O1 -ffunction-sections -fdata-sections -Wl,--gc-sections -Wl,--wrap=realloc \
    native/atlvdec/test_audio_queue.c native/atlvdec/tg_vm.c -ldl -lm -pthread -o "$tmp/test-audio"
"$tmp/test-audio"
gcc -O2 -Wall -Wextra -Werror -I native/atlvdec native/atlvdec/tg_vm.c \
    native/atlvdec/tgvmtest.c -ldl -pthread -o "$tmp/tgvmtest"
"$tmp/tgvmtest"
for test in manager/build/tests/test_*.py; do
    echo "Running $test"
    python3 -B "$test"
done
sh manager/build/tools/test_logtrim.sh
