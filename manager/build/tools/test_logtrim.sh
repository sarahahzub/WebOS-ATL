#!/bin/sh
# test_logtrim.sh: the log trim of the no-root app run.sh (trim() taken from manager/assets/launcher.sh), with a
# writer that keeps appending as ATL does to app.log. Run with the TV's shell: busybox sh tools/test_logtrim.sh
R=$(mktemp -d)
eval "$(sed -n '/^trim() {/,/^done; }/p' "$(dirname "$0")/../manager/assets/launcher.sh")"
command -v trim >/dev/null || { echo "FAIL: trim() not found in launcher.sh"; exit 1; }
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
rm -rf "$R"
[ $ok = 1 ] && echo PASS || { echo FAIL; exit 1; }
