#!/bin/bash
# Only for a disposable GitHub ARM runner. Fail before building an image on
# hosts without native AArch32 support so retry-arm32.yml can try another.
set -euo pipefail
[[ ${GITHUB_ACTIONS:-} == true && ${RUNNER_ENVIRONMENT:-} == github-hosted ]] || {
    echo "The native arm32 check is intended for a GitHub-hosted runner." >&2
    exit 1
}
for handler in /proc/sys/fs/binfmt_misc/qemu-*; do
    [[ -e $handler ]] || continue
    echo -1 | sudo tee "$handler" >/dev/null
done
base=$(sed -n 's/^ARG BASE=//p' runtime-build/build/32/Dockerfile)
if ! docker run --rm --platform linux/arm/v5 "$base" true; then
    echo "::error::This runner cannot run 32-bit ARM programs. Re-run the failed jobs."
    exit 1
fi
echo "Native 32-bit ARM available"
