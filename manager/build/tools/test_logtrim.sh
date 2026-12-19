#!/bin/sh
# Exercise the same trim function bundled into each launcher while a writer
# keeps appending. Run with busybox sh to check TV shell compatibility.
. "$(dirname "$0")/../manager/assets/log-trim.sh" || exit 1
R=$(mktemp -d) || exit 1
trap 'rm -rf "$R"' EXIT
( i=0; while [ $i -lt 90000 ]; do echo "line $i"; i=$((i+1)); done; sleep 2; echo "after trim" ) >> "$R/app.log" 2>&1 &
W=$!
sleep 1; while kill -0 $W 2>/dev/null && [ "$(wc -c < "$R/app.log")" -lt 600000 ]; do sleep 0.2; done
B=$(wc -c < "$R/app.log"); echo "before: $B bytes"
trim
wait $W
echo "after:  $(wc -c < "$R/app.log") bytes: $(cat "$R/app.log" | tail -1)"
echo ".1:     $(wc -c < "$R/app.log.1") bytes, last line: $(tail -1 "$R/app.log.1")"
printf 'small\n' > "$R/shim.log"; trim; echo "small shim.log kept: $(cat "$R/shim.log") (.1 exists: $([ -f "$R/shim.log.1" ] && echo yes || echo no))"
ok=1
[ "$(tail -1 "$R/app.log")" = "after trim" ] || ok=0
[ "$(wc -c < "$R/app.log")" -lt "$B" ] || ok=0                # the writer went on at the start
[ "$(tr -d '\000' < "$R/app.log" | wc -c)" -eq "$(wc -c < "$R/app.log")" ] || ok=0  # no zero-filled hole
[ "$(wc -c < "$R/app.log.1")" -eq 524288 ] || ok=0
[ ! -f "$R/shim.log.1" ] || ok=0
[ $ok = 1 ] && echo PASS || { echo FAIL; exit 1; }
