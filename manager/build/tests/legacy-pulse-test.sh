#!/bin/sh
set -eu
launcher=$(dirname "$0")/../manager/assets/launcher.sh
probe=$(sed -n '/^# LG webOS 3.9 (PulseAudio/,/^# the GPU through/{ /^# the GPU through/d; p; }' "$launcher")
test -n "$probe"
o() { :; }
pactl() { :; }
timeout() {
    case "$mode" in
      old) [ "$1" = "-t" ] || return 1 ;;
      fail) return 1 ;;
      *) [ "$1" = "2" ] || return 1 ;;
    esac
    printf '%s\n' "$fixture"
}
check() (
    PS=$1 EXTRA=$2 mode=$3 fixture=$4 expected=$5
    eval "$probe"
    [ "$PAENV" = "$expected" ] || { printf 'FAIL: expected %s got %s\n' "$expected" "$PAENV"; exit 1; }
)
old='Server Protocol Version: 26
Server Version: 2.1'
new='Server Protocol Version: 35
Server Version: 15.0'
check /socket '' old "$old" ATLFIX_NOPA=1
check /socket '' modern "$old" ATLFIX_NOPA=1
check /socket '' modern "$new" ''
check /socket '' fail "$old" ''
check /socket 'ATLFIX_NOPA=1' old "$old" ''
check /socket '' modern 'Server Protocol Version: 26
Server Version: 2x1' ''
check /socket '' modern 'Server Protocol Version: 35
Server Version: 2.1' ''
check '' '' modern "$old" ''
echo '8 compatibility cases passed'