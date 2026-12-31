#!/bin/sh
# qemu-me.sh - boot the w16 apps image (build/qemu-apps/w16.img: MS-DOS
# 4.00, w16's HIMEM.SYS, WIN /3) in QEMU on the desktop, detached: the command
# returns at once with QEMU's PID, QEMU keeps running after it.
#   usage: tools/qemu-me.sh [-u] [-n] [-f] [-c CARD] [-r IFACE] [-d DISPLAY] [QEMU options...]
#     -u          update the image first (build/qemu-apps/update.sh: the
#                 install tree's changed files into C:\W16; INI and group
#                 files left as they are). Refused while QEMU has the image.
#     -n          with TCP/IP: a copy of the image, w16net.img, with w16's
#                 network drivers and tools (tools/qemu-net.sh) and an
#                 NE2000 on QEMU's own network. Made the first time; with -u
#                 its w16 files are updated, and what was installed or set
#                 in it stays.
#     -f          with -n: the network image made anew from w16.img (what was
#                 changed in it is lost)
#     -c CARD     with -n: the network card, ne2000 (the default) or rtl8139;
#                 another than the image was made for needs -f too.
#     -r IFACE    with -n: on the real network, through this wired interface,
#                 by a "macvtap" (made with sudo, gone after a restart; the
#                 host's own connection stays as it is). The host itself and
#                 the machine do not reach each other, all others do. Its
#                 address is made once and kept (w16net.mac).
#     -d DISPLAY  the X display (default $QEMU_ME_DISPLAY, else :1)
# Already running on the image: says so and starts nothing (closing it is
# the user's: never killed here). QEMU's output: build/qemu-apps/qemu.log.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
dir=$root/build/qemu-apps
img=$dir/w16.img
update=0
net=0
fresh=0
card=ne2000
real=
disp=${QEMU_ME_DISPLAY:-:1}
while [ $# -gt 0 ]; do
    case $1 in
    -u) update=1; shift ;;
    -n) net=1; shift ;;
    -f) fresh=1; shift ;;
    -c) card=$2; shift 2 ;;
    -r) real=$2; net=1; shift 2 ;;
    -d) disp=$2; shift 2 ;;
    *) break ;;
    esac
done
[ -f "$img" ] || { echo "qemu-me: no image at $img" >&2; exit 2; }
main=$img
[ $net = 0 ] || img=$dir/w16net.img
running() { ps -C qemu-system-i386 -o pid=,args= | grep -F "$img" | awk '{print $1}' | head -1; }
pid=$(running || true)
if [ -n "$pid" ]; then
    [ $update = 1 ] && echo "qemu-me: QEMU (PID $pid) has the image open; not updated (close it first)" >&2
    echo "qemu-me: already running, PID $pid"
    exit 0
fi
if [ $net = 1 ] && [ $fresh = 0 ] && [ -f "$img" ]; then
    if [ $update = 1 ]; then
        W16_IMG=$img "$dir/update.sh"
        "$root/tools/qemu-net.sh" -k "$img"
    fi
elif [ $update = 1 ]; then
    "$dir/update.sh"
fi
if [ $net = 1 ]; then
    if [ $fresh = 1 ] || [ ! -f "$img" ]; then
        if ps -C qemu-system-i386 -o args= | grep -qF "$main"; then
            echo "qemu-me: QEMU has $main open; close it first" >&2
            exit 1
        fi
        "$root/tools/qemu-net.sh" "$main" "$img" "$card"
        rm -f "$dir/w16net.seen"
    fi
    case $card in
    ne2000) dev=ne2k_isa,netdev=n0,iobase=0x300,irq=3 ;;
    *) dev=$card,netdev=n0 ;;
    esac
    if [ -n "$real" ]; then
        [ -s "$dir/w16net.mac" ] || od -An -N3 -tx1 /dev/urandom | awk '{ print "52:54:00:" $1 ":" $2 ":" $3 }' > "$dir/w16net.mac"
        mac=$(cat "$dir/w16net.mac")
        [ ! -e /sys/class/net/w16tap ] || sudo ip link del w16tap
        sudo ip link add link "$real" name w16tap address "$mac" type macvtap mode bridge
        sudo sysctl -q -w net.ipv6.conf.w16tap.disable_ipv6=1      # (the host itself is not to speak there)
        sudo ip link set w16tap up
        tap=/dev/tap$(cat /sys/class/net/w16tap/ifindex)
        i=0
        while [ ! -e "$tap" ] && [ $i -lt 20 ]; do sleep 0.1; i=$((i + 1)); done
        sudo chown "$(id -u)" "$tap"
        exec 3<> "$tap"                 # (QEMU gets it open)
        set -- -netdev tap,id=n0,fd=3 -device "$dev,mac=$mac" "$@"
    else
        set -- -netdev user,id=n0 -device "$dev" "$@"
    fi
fi
export W16_IMG="$img"
# setsid -f: QEMU in a session of its own, so this returns at once and
# QEMU outlives the shell that started it
DISPLAY=$disp setsid -f "$dir/run.sh" "$@" > "$dir/qemu.log" 2>&1 < /dev/null
i=0
while [ $i -lt 20 ]; do
    pid=$(running || true)
    [ -n "$pid" ] && break
    sleep 0.25
    i=$((i + 1))
done
if [ -z "$pid" ]; then
    echo "qemu-me: QEMU did not start:" >&2
    cat "$dir/qemu.log" >&2
    exit 1
fi
echo "qemu-me: running on $disp, PID $pid"
