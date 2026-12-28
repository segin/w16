#!/bin/sh
# make for tests that run beside each other: one at a time in this checkout,
# so that two do not write the same object file at once.
#   usage: tests/mk.sh TARGET...
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$root/build"
exec flock "$root/build/.tests-make.lock" make -s -C "$root" "$@"
