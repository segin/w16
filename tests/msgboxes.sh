#!/bin/sh
# MessageBox's boxes under Windows 3.1 and w16: MBH (tests/apps/mbh.c) as
# the shell opens them one by one, answered with real keys
# (tests/inputrun.sh). Each step below is LETTER:KEY[,KEY...]: the box's
# screen is taken (NN-L.png), then after each key but the last the screen
# again (NN-L-1.png ...); the last key ends the box, whose result MBH logs
# (OUTDIR/mbh.log). A step that ends in "!" is answered with Return as
# well, for keys that may leave the box up.
# The hard boxes come first: 3.1's focus dots there start with the other
# colour once a dialog's focus rectangle has been drawn at an odd place.
#   usage: tests/msgboxes.sh [-E REFDIR] OUTDIR [dropin.sh options...]
#     -E  3.1's OUTDIR: screens are taken once they equal its
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/.." && pwd)
ref=
while getopts E: opt; do
    case $opt in
    E) ref=$OPTARG ;;
    *) sed -n '2,15p' "$0"; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
out=$1; shift
steps=${MSGBOXES:-a:Return b:space c:Tab,Return c:Escape d:r d:Escape! e:Escape f:n f:Escape! g:Return h:Return i:Return j:Return k:Return d:Tab,Tab,Return d:shift+Tab,Return A:Return l:Return m:Return o:Escape p:Return q:Return r:Escape s:n t:Escape u:Return v:Return w:Return x:y}
rm -rf "$out"
mkdir -p "$out"
s=$out/script.txt arg= n=0
: > "$s"
for st in $steps; do
    l=${st%%:*} keys=${st#*:} n=$((n + 1)) k=0
    nn=$(printf '%02d' $n)-$l
    arg=$arg$l
    more=
    case $keys in *!) more=1 keys=${keys%!} ;; esac
    { echo "settle 15 1"; echo "key n"; echo "sleep 1"; echo "match $nn 20 2"; echo "shot $nn"; } >> "$s"
    IFS=,
    for key in $keys; do
        if [ $k -gt 0 ]; then
            { echo "match $nn-$k 20 2"; echo "shot $nn-$k"; } >> "$s"
        fi
        k=$((k + 1))
        { echo "key $key"; echo "sleep 1"; } >> "$s"
    done
    unset IFS
    [ -z "$more" ] || { echo "match $nn-x 20 2"; echo "shot $nn-x"; echo "key Return"; echo "sleep 1"; } >> "$s"
done
{ echo "settle 15 1"; echo "key n"; echo "waitexit 30"; } >> "$s"
printf '%s' "$arg" > "$out/MBH.ARG"
rc=0
"$root/tests/inputrun.sh" ${ref:+-E "$ref"} -s -b 60 -t $((120 + 45 * n)) "$s" "$out/run" "$@" \
    -f "$root/build/dos/MBH.EXE=MBH.EXE" -f "$out/MBH.ARG=MBH.ARG" \
    -i 'boot:shell=C:\MBH.EXE' > "$out/run.txt" 2>&1 || rc=$?
for f in "$out"/run/work/c/WINDOWS/TK.LOG "$out"/run/work/c/W16/TK.LOG "$out"/run/work/c/TK.LOG; do
    [ ! -f "$f" ] || tr -d '\r' < "$f" > "$out/mbh.log"
done
for f in "$out"/run/*.png; do
    [ ! -f "$f" ] || mv "$f" "$out/"
done
rm -rf "$out/run/work"
cat "$out/mbh.log" 2>/dev/null || true
exit $rc
