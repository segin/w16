#!/bin/sh
# EXPAND.EXE's cases run under DOSBox (tests/dosrun.sh) with Windows 3.1's
# EXPAND.EXE (the reference install's) and with w16's (shell/expand), each
# on the same files (SZDD-compressed ones from Windows 3.1's Disk 1, a
# plain file, a file with an unknown compression scheme); what each prints
# (standard output and error: tests/dos/err2out.c; each invocation's
# lines after its two-line banner), its exit code, the
# files it made (their bytes) and their dates compared.
#   usage: tests/expandrun.sh OUTDIR [ref|own|both]
# OUTDIR/ref/LOG.TXT and OUTDIR/own/LOG.TXT keep each run's output.
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1 which=${2:-both}
mkdir -p "$out"
out=$(cd "$out" && pwd)
export MTOOLS_SKIP_CHECK=1
disk=$root/.tools/ref/win31/Disk01.img

# one run: the sample files in OUTDIR/WHO, EXPAND.EXE from EXE
run() {
    who=$1 exe=$2 d=$out/$1
    rm -rf "$d"
    mkdir -p "$d/SUB" "$d/R"
    for f in COMM.DR_ EGA.DR_ SYSTEM.DR_ SETUP.TXT; do
        mcopy -n -m -i "$disk" "::$f" "$d/$f"
    done
    cp "$d/SETUP.TXT" "$d/PLAIN.TXT"
    # an SZDD header with compression scheme 'B'
    python3 -I - "$d/BAD.DR_" <<'PY'
import sys
open(sys.argv[1], 'wb').write(b'SZDD\x88\xf0\x27\x33B\x56\x10\x00\x00\x00' + b'\xff' + b'ABCDEFGH')
PY
    # an SZDD file whose stored last character is 0
    python3 -I - "$d/COMM.DR_" "$d/ZERO.DR_" <<'PY'
import sys
b = bytearray(open(sys.argv[1], 'rb').read())
b[9] = 0
open(sys.argv[2], 'wb').write(b)
PY
    printf 'COMM.DR_\r\nINTER.DRV\r\n' > "$d/IN1.TXT"
    printf '\r\n' > "$d/IN2.TXT"
    cp "$exe" "$d/EXPAND.EXE"
    cp "$root/build/dos/ERR2OUT.EXE" "$d/"
    L='>> C:\LOG.TXT'
    c() {   # one case: a marker, the command (its standard error on its
            # output; its input NUL unless the case gives one), its exit code
        case $1 in *'<'*) cmd=$1 ;; *) cmd="$1 < NUL" ;; esac
        pre="$pre
echo ==== $1 $L
ERR2OUT $cmd $L
if errorlevel 1 echo EXIT NONZERO $L
if not errorlevel 1 echo EXIT 0 $L"
    }
    pre=
    c 'EXPAND COMM.DR_ COMM.DRV'
    c 'EXPAND -r EGA.DR_'
    c 'EXPAND /R SYSTEM.DR_ R'
    c 'EXPAND -r ZERO.DR_ R'
    c 'EXPAND *.DR_ SUB'
    c 'EXPAND -r COMM.DR_ EGA.DR_ R'
    c 'EXPAND PLAIN.TXT COPY.TXT'
    c 'EXPAND COMM.DR_ COMM.DR_'
    c 'EXPAND COMM.DR_ .\COMM.DR_'
    c 'EXPAND NOSUCH.DR_ OUT.DRV'
    c 'EXPAND BAD.DR_ BAD.DRV'
    c 'EXPAND COMM.DR_ NOSUCHDIR\X.DRV'
    pre="$pre
dir $L"
    DOSRUN_DPMI=dosx DOSRUN_PRE="$pre" "$root/tests/dosrun.sh" "$d" 'echo done' > /dev/null 2>&1 || true
    rm -f "$d/EXPAND.EXE" "$d/ERR2OUT.EXE"
    tr -d '\r' < "$d/LOG.TXT" > "$d/log" 2>/dev/null || : > "$d/log"
}
make -C "$root" -s build/dos/ERR2OUT.EXE
case $which in ref|both) run ref "$root/.tools/ref/win31s/cdrive/WINDOWS/EXPAND.EXE" ;; esac
case $which in own|both)
    make -C "$root" -s build/dos/EXPAND.EXE
    run own "$root/build/dos/EXPAND.EXE" ;;
esac
[ "$which" = both ] || { cat "$out/$which/log"; exit 0; }
python3 -I - "$out" <<'PY'
import os, re, sys, hashlib
out = sys.argv[1]
def lines(who):
    t = open(os.path.join(out, who, 'log'), errors='replace').read().split('\n')
    res, skip = [], 0
    for l in t:
        if l.startswith('===='):
            res.append(l); skip = 2      # each invocation's banner
            continue
        if skip and l.strip() and not l.startswith('EXIT'):
            skip -= 1
            continue
        if re.match(r'\s*(Volume|Directory of|\d+ (File|Dir)|.*bytes free)', l) or \
           re.match(r'(EXPAND|ERR2OUT|LOG|OUT) +(EXE|TXT) ', l):   # (the programs, the log)
            continue
        res.append(l.rstrip())
    return res
a, b = lines('ref'), lines('own')
bad = len(a) != len(b)
if bad:
    print('FAIL lines: 3.1 %d, w16 %d' % (len(a), len(b)))
for x, y in zip(a, b):
    if x != y:
        print('FAIL 3.1 %r\n     w16 %r' % (x, y)); bad = True
def files(who):
    r = {}
    base = os.path.join(out, who)
    for dp, dn, fn in os.walk(base):
        for f in fn:
            if f in ('log', 'LOG.TXT', 'OUT.TXT'):
                continue
            p = os.path.join(dp, f)
            r[os.path.relpath(p, base).upper()] = hashlib.md5(open(p, 'rb').read()).hexdigest()
    return r
fa, fb = files('ref'), files('own')
for k in sorted(set(fa) | set(fb)):
    if fa.get(k) != fb.get(k):
        print('FAIL file %s: 3.1 %s, w16 %s' % (k, fa.get(k, 'none'), fb.get(k, 'none'))); bad = True
print('expandrun: %s' % ('differences' if bad else 'the same'))
sys.exit(1 if bad else 0)
PY
