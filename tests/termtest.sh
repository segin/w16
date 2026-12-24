#!/bin/sh
# termtest.sh - TELNET.EXE's terminal (shell/telnet/term.c) with fixed input, on
# the host. usage: tests/termtest.sh
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$root/build/tests"
cc -std=gnu99 -Wall -Wextra -Wno-stringop-truncation -Wno-unknown-pragmas -fsanitize=address,undefined -D__huge= -D__far= \
    -I"$root/shell/telnet" -o "$root/build/tests/termtest" "$root/tests/dos/termtest.c" "$root/shell/telnet/term.c"
"$root/build/tests/termtest"
