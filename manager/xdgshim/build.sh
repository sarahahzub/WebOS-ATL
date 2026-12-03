#!/bin/sh
# build.sh [OUT]: static armel (soft-float EABI5, the webOS userland ABI) xdgshim for every LG TV ATL WebOS supports.
# Needs arm-linux-gnueabi-gcc (Ubuntu/Debian: gcc-arm-linux-gnueabi). Prints the sha256 to compare with shipped copies.
set -e
D=$(cd "$(dirname "$0")" && pwd); O=${1:-$D/xdgshim}
arm-linux-gnueabi-gcc -static -O2 -Wall -Wextra -o "$O.unstripped" "$D"/*.c -lm
arm-linux-gnueabi-strip -o "$O" "$O.unstripped"
sha256sum "$O"
