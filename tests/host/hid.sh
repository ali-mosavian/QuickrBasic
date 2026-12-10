#!/bin/sh
# hid.qbx from lib/ beside the interpreter, its keys a program's own bytes to the 8042 (port 64h's
# D2): a key held, repeating, while another goes down and up comes in order at one update; keys.down
# is the key held, not a guess from INKEY$'s (held past 0.55 s without repeats it read up); Quickr's
# import binds it too.
# Usage: hid.sh BASIC, the build's lib/hid.qbx beside it.
set -e
B=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
D=$(mktemp -d "${TMPDIR:-/tmp}/hid.XXXXXX")
trap 'rm -rf "${D:?}"' EXIT

# check NAME WANT LINE...: the program of LINEs, then SUB give, prints WANT
check() {
    name=$1 want=$2
    shift 2
    printf '%s\n' "$@" 'sub give (b as integer)' 'out &H64, &HD2' 'out &H60, b' 'end sub' > "$D/t.bas"
    out=$(cd "$D" && "$B" t.bas < /dev/null 2>&1 | tr -d '\r') || true
    [ "$out" = "$want" ] || { echo "hid: $name: got '$out'"; exit 1; }
}

check 'in order' "$(printf ' 1  4  3  4  1  44  2  44 \n-1 -1 -1  0 ')" \
    'import hid' \
    'dim e as hid.HidEvent' \
    'hid.update' \
    'give &H1E: give &H1E: give &H39: give &HB9' \
    'hid.update' \
    'do while hid.poll(e)' \
    'print e.kind; e.code;' \
    'loop' \
    'print' \
    'print hid.key_down(hid.KEY_A); hid.key_pressed(hid.KEY_SPACE); hid.key_released(hid.KEY_SPACE); hid.key_down(hid.KEY_SPACE)'

# Quickr's, as keys is a Quickr module: give.bas gives it the bytes
printf '%s\n' 'sub give (b as integer)' 'out &H64, &HD2' 'out &H60, b' 'end sub' > "$D/give.bas"
printf '%s\n' 'option dialect quickr' 'import keys' 'import hid' 'import time' 'from give import give' \
    'print keys.down(hid.KEY_A); " ";' 'give(0x1E)' 'print keys.down(hid.KEY_A); " ";' 'time.sleep(0.6)' \
    'print keys.down(hid.KEY_A); " ";' 'give(0x9E)' 'print keys.down(hid.KEY_A)' > "$D/k.bas"
out=$(cd "$D" && "$B" k.bas < /dev/null 2>&1 | tr -d '\r')
[ "$out" = "false true true false" ] || { echo "hid: keys.down held: got '$out'"; exit 1; }

printf '%s\n' 'option dialect quickr' 'from hid import HidEvent, KEY_ESCAPE' 'import hid' 'var e as HidEvent' \
    'hid.update()' 'print KEY_ESCAPE; " "; hid.pads(); " "; hid.poll(e)' > "$D/q.bas"
out=$(cd "$D" && "$B" q.bas < /dev/null 2>&1 | tr -d '\r')
[ "$out" = "41 0 0" ] || { echo "hid: quickr: got '$out'"; exit 1; }
