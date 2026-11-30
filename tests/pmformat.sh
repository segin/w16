#!/bin/sh
# Program Manager's group files across display modes (boot-test case
# pmformat): w16's tree (build/w16) on SVGA.DRV under DOSBox-X
# (tests/svga.sh -T), five sessions in a row, each starting from the
# group files and PROGMAN.INI the one before left:
#   1 1024x768x24  File > New, a program item "probe" in the active group
#                  (tests/scripts/input/pmnewitem.txt), Windows ended
#   2 vga          (w16's VGA.DRV) Program Manager started and left
#                  (tests/scripts/input/pmload.txt)
#   3 1024x768x8   another "probe" added, Windows ended
#   4 1024x768x24  started and left
#   5 1024x768x24  started and left, with ACCESSOR.GRP replaced by one as
#                  w16's Program Manager wrote it before 2026-11-30 at 24
#                  bits (a user's report): w16's default Accessories (VGA
#                  format) and a sixth item whose icon is 24-bit but only
#                  128 bytes long, its icon file not there. 3.1 takes such
#                  a file (and converts it, the sixth item getting Program
#                  Manager's icon 6); w16's called it damaged
# Windows 3.1's Program Manager converts a group whose cached icons are
# for another display when it loads it, and writes it at once
# (ARCHITECTURE.md, Program Manager's group files): after each session
# every group file must be in that session's format (tools/grpdump.py -f:
# the header and every item's icon, its XOR bits the size that format
# takes), and hold the probes added so far. The chain runs twice, with
# Microsoft's PROGMAN.EXE on the tree and with w16's: the group files must
# be the same byte for byte after every session, but for the icons taken
# from PROGMAN.EXE itself (the Command Prompt's, icon 6 for a missing
# icon file: Microsoft's pictures and w16's).
#
#   usage: tests/pmformat.sh OUTDIR
# PMFORMAT_PROGMAN=FILE in the environment: that PROGMAN.EXE on the
# tree instead of w16's build (e.g. an older one, to see a failure).
# Prints "ok   pmformat ..." or "FAIL pmformat: ..."; exit status 0 or 1.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
[ $# = 1 ] || { sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2; }
out=$1
mkdir -p "$out"
out=$(cd "$out" && pwd)
ms=$root/.tools/ref/win31/cdrive/WINDOWS/PROGMAN.EXE
steps="1:1024x768x24:pmnewitem:24,1:1 2:vga:pmload:1,4:1 3:1024x768x8:pmnewitem:8,1:2 4:1024x768x24:pmload:24,1:2 5:1024x768x24:pmload:24,1:2"

# session 5's ACCESSOR.GRP: the tree's own, plus the short 24-bit item
python3 - "$root/assets/progman/ACCESSOR.GRP" "$out/old24.GRP" <<'PY'
import struct, sys
d = bytearray(open(sys.argv[1], 'rb').read())
n = struct.unpack_from('<H', d, 0x20)[0]
assert struct.unpack_from('<H', d, 6)[0] == len(d)          # no tags
# one more slot: everything after rgiItems moves up 2 bytes
d[0x22 + 2 * n:0x22 + 2 * n] = b'\0\0'
struct.pack_into('<H', d, 0x16, struct.unpack_from('<H', d, 0x16)[0] + 2)
for i in range(n):
    off = struct.unpack_from('<H', d, 0x22 + 2 * i)[0]
    if off:
        off += 2
        struct.pack_into('<H', d, 0x22 + 2 * i, off)
        for k in (12, 14, 16, 18, 20, 22):
            struct.pack_into('<H', d, off + k, struct.unpack_from('<H', d, off + k)[0] + 2)
struct.pack_into('<H', d, 0x20, n + 1)
rec = len(d)
strs = b'Old Item\0C:\\W16\\NOSUCH.EXE\0C:\\W16\\NOSUCH.EXE\0'
hdr = struct.pack('<5H2B', 16, 16, 32, 32, 4, 1, 24)
bits = bytes(128) + bytes((i * 7) & 255 for i in range(128))
at = rec + 24 + len(strs)
d += struct.pack('<2h10H', 21, 72, 0, 12, 128, 128, at, at + 12, at + 140,
                 rec + 24, rec + 33, rec + 51) + strs + hdr + bits
struct.pack_into('<H', d, 0x22 + 2 * n, rec)
struct.pack_into('<H', d, 6, len(d))
d[4:6] = b'\0\0'
pad = bytes(d[:len(d) & ~1])                # an odd last byte: not summed
s = sum(struct.unpack('<%dH' % (len(pad) // 2), pad)) & 0xFFFF
struct.pack_into('<H', d, 4, (-s) & 0xFFFF)
open(sys.argv[2], 'wb').write(d)
PY

chain() {   # chain SIDE [svga.sh options...]: the sessions
    side=$1; shift
    prev=
    for s in $steps; do
        IFS=: read -r n m scr fmt probes <<EOF
$s
EOF
        d=$out/$side-$n
        files=
        if [ -n "$prev" ]; then
            for f in "$prev"/*.GRP "$prev"/PROGMAN.INI; do
                [ -f "$f" ] && files="$files -f $f=W16/$(basename "$f")"
            done
        fi
        if [ "$n" = 5 ]; then files="$files -f $out/old24.GRP=W16/ACCESSOR.GRP"; fi
        # shellcheck disable=SC2086
        "$root/tests/svga.sh" -T -S -X "$root/tests/scripts/input/$scr.txt" "$@" $files "$d" "$m" \
            > "$d.txt" 2>&1 || true
        prev=$d/$m/work/c/W16
        [ -d "$prev" ] || { echo "$side $n ($m): no tree after the run ($d)" > "$out/$side.err"; return; }
    done
}

chain ms -f "$ms=W16/PROGMAN.EXE" &
if [ -n "${PMFORMAT_PROGMAN:-}" ]; then chain w16 -f "$PMFORMAT_PROGMAN=W16/PROGMAN.EXE" &
else chain w16 &
fi
wait

# Two group files the same but for the icon bits Program Manager takes
# from its own file (PROGMAN.EXE's icons: Microsoft's and w16's differ):
# items whose icon file is PROGMAN.EXE, or is not there (icon 6 of
# Program Manager's own)
same() {
    python3 - "$1" "$2" <<'PY'
import struct, sys
def masked(f):
    d = bytearray(open(f, 'rb').read())
    n = struct.unpack_from('<H', d, 0x20)[0]
    for off in struct.unpack_from('<%dH' % n, d, 0x22):
        if not off:
            continue
        it = struct.unpack_from('<2h10H', d, off)
        ip = d[it[11]:d.index(b'\0', it[11])].upper()
        if ip.endswith(b'PROGMAN.EXE') or ip.endswith(b'NOSUCH.EXE'):
            for p, c in ((it[7], it[4]), (it[8], it[5])):
                d[p:p + c] = bytes(c)
    d[4:6] = b'\0\0'                    # the checksum
    return bytes(d)
sys.exit(0 if masked(sys.argv[1]) == masked(sys.argv[2]) else 1)
PY
}

r=ok
for side in ms w16; do
    [ -f "$out/$side.err" ] && { r=$(cat "$out/$side.err"); break; }
done
if [ "$r" = ok ]; then
    for s in $steps; do
        IFS=: read -r n m scr fmt probes <<EOF
$s
EOF
        for side in ms w16; do
            w=$out/$side-$n/$m/work/c/W16
            for g in "$w"/*.GRP; do
                python3 "$root/tools/grpdump.py" -f "$fmt" "$g" > "$g.dump" ||
                    { r="$side, session $n ($m): $(basename "$g") not in format $fmt: $(grep -m1 note: "$g.dump") ($g.dump)"; break 3; }
            done
            c=$(cat "$w"/*.GRP.dump | grep -c "name='probe'" || true)
            [ "$c" = "$probes" ] || { r="$side, session $n ($m): $c probe items, not $probes ($w)"; break 2; }
            if [ "$n" = 5 ] && ! grep -q "icon=6 name='Old Item'" "$w/ACCESSOR.GRP.dump"; then
                r="$side, session 5: ACCESSOR.GRP's old 24-bit item not converted ($w/ACCESSOR.GRP.dump)"; break 2
            fi
        done
        for g in "$out/ms-$n/$m/work/c/W16"/*.GRP; do
            same "$g" "$out/w16-$n/$m/work/c/W16/$(basename "$g")" ||
                { r="session $n ($m): $(basename "$g") differs from Microsoft's Program Manager's ($out)"; break 2; }
        done
    done
fi
if [ "$r" = ok ]; then
    echo "ok   pmformat: group files converted at 24, 4 (VGA), 8 and 24 bits per pixel, items added at 24 and 8, an old w16 24-bit file taken: as Microsoft's Program Manager's"
else
    echo "FAIL pmformat: $r"
    exit 1
fi
