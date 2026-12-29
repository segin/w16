#!/usr/bin/env python3
"""mkhdd - make a bootable DOS hard disk image for DOSBox (test tooling).

One active FAT16 partition, formatted with mtools, booting the DOS whose
system files and boot sector are given. --os picks a DOS and puts its
shell (COMMAND.COM) in the root too (the default: the environment's
W16_DOS, else tddos): tddos (TD-DOS, MS-DOS 4.00 built from Microsoft's
MIT-licensed source, tools/msdos-build.sh), freedos (FreeDOS, from
tools/freedos-fetch.sh in .tools/freedos/bin, or $W16_FREEDOS) or
FILE.img: a copy of that disk image, one another DOS has formatted itself
(its FORMAT /S; MS-DOS 3.30's is at most 32 MB), gets the files. --boot,
--io and --dos give MS-DOS's files instead. The MBR is w16's own
(tools/dos/mbr.asm).

usage: mkhdd.py OUT.IMG --mbr MBR.BIN [--os freedos|tddos|FILE.img]
                [--boot MSBOOT.BIN --io IO.SYS --dos MSDOS.SYS]
                [--cyl N] [FILE[=DEST] | DIR[=DEST]] ...
Files land in the root, or at DEST (a DOS path such as WIN386/X.EXE);
a directory is copied recursively. Geometry: N cylinders x 16 heads x
63 sectors (default 130, about 64 MB), as for DOSBox's
`imgmount 2 OUT.IMG -size 512,63,16,N -t hdd`.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys

HEADS, SECTORS = 16, 63
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def dos_files(name):
    """@brief A DOS's files for --os.
    @param name freedos or tddos
    @return (boot sector, [(file, root name)...] of its system files in
            the order the boot code wants them, its COMMAND.COM)"""
    if name == 'freedos':
        d = os.environ.get('W16_FREEDOS') or os.path.join(ROOT, '.tools/freedos/bin')
        if not os.path.exists(os.path.join(d, 'KERNEL.SYS')):
            sys.exit('mkhdd: no FreeDOS in %s (tools/freedos-fetch.sh)' % d)
        return (os.path.join(d, 'FAT16COM.BIN'), [(os.path.join(d, 'KERNEL.SYS'), 'KERNEL.SYS')],
                os.path.join(d, 'COMMAND.COM'))
    if name == 'tddos':
        d = os.path.join(ROOT, 'build/msdos/src')
        if not os.path.exists(os.path.join(d, 'BIOS/IO.SYS')):
            sys.exit('mkhdd: TD-DOS not built (make msdos)')
        return (os.path.join(d, 'BOOT/MSBOOT.BIN'),
                [(os.path.join(d, 'BIOS/IO.SYS'), 'IO.SYS'), (os.path.join(d, 'DOS/MSDOS.SYS'), 'MSDOS.SYS')],
                os.path.join(d, 'CMD/COMMAND/COMMAND.COM'))
    sys.exit('mkhdd: unknown DOS %s (freedos, tddos)' % name)


def chs(lba, cyls):
    c = lba // (HEADS * SECTORS)
    h = (lba // SECTORS) % HEADS
    s = lba % SECTORS + 1
    c = min(c, 1023)
    return bytes([h, s | ((c >> 2) & 0xC0), c & 0xFF])


def mtools(*args, img):
    env = dict(os.environ, MTOOLS_SKIP_CHECK='1', MTOOLS_NO_VFAT='1')
    subprocess.run(args, check=True, env=env)


def put_files(files, img):
    """@brief Copies files and directories to the disk.
    @param files FILE[=DEST] or DIR[=DEST] each
    @param img the partition, as mtools takes it"""
    made = set()

    def parents(dest):
        """@brief Make DEST's parent directories on the disk (mcopy does not).
        @param dest a DOS path such as ADOBE/PHOTOSHP"""
        parts = dest.replace('\\', '/').split('/')[:-1]
        for i in range(1, len(parts) + 1):
            d = '/'.join(parts[:i])
            if d and d.upper() not in made:
                made.add(d.upper())
                env = dict(os.environ, MTOOLS_SKIP_CHECK='1', MTOOLS_NO_VFAT='1')
                subprocess.run(('mmd', '-D', 's', '-i', img, '::' + d), env=env,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    for spec in files:
        src, _, dest = spec.partition('=')
        if dest:
            parents(dest)
        if os.path.isdir(src):
            dest = dest or os.path.basename(src.rstrip('/'))
            mtools('mcopy', '-i', img, '-s', src, '::' + dest, img=img)
        else:
            dest = dest or os.path.basename(src).upper()
            # (-D o: a file given after a directory replaces the
            # directory's copy, as "MAIN.CPL=WINDOWS/SYSTEM/MAIN.CPL" after
            # the reference's WINDOWS; mtools would otherwise ask)
            mtools('mcopy', '-D', 'o', '-i', img, src, '::' + dest, img=img)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out')
    ap.add_argument('--mbr', required=True)
    ap.add_argument('--os')
    ap.add_argument('--boot')
    ap.add_argument('--io')
    ap.add_argument('--dos')
    ap.add_argument('--cyl', type=int, default=130)
    ap.add_argument('files', nargs='*')
    a = ap.parse_args()
    shell = None
    ready = a.os or os.environ.get('W16_DOS') or ''
    if not a.io and ready.endswith('.img'):
        shutil.copyfile(ready, a.out)
        put_files(a.files, '%s@@%d' % (a.out, SECTORS * 512))
        return
    if a.io:
        if not (a.boot and a.dos):
            sys.exit('mkhdd: --io needs --boot and --dos')
        bootf, sysfiles, oem = a.boot, [(a.io, 'IO.SYS'), (a.dos, 'MSDOS.SYS')], b'MSDOS4.0'
    else:
        name = a.os or os.environ.get('W16_DOS') or 'tddos'
        bootf, sysfiles, shell = dos_files(name)
        oem = b'FRDOS5.1' if name == 'freedos' else b'MSDOS4.0'

    total = a.cyl * HEADS * SECTORS
    start = SECTORS                         # partition at cylinder 0, head 1
    count = total - start
    with open(a.out, 'wb') as f:
        f.truncate(total * 512)

    # MBR: our code, one active FAT16 (>32M: type 06h) partition
    mbr = bytearray(open(a.mbr, 'rb').read()[:446].ljust(446, b'\0'))
    entry = (b'\x80' + chs(start, a.cyl) + bytes([0x06 if count >= 65536 else 0x04])
             + chs(total - 1, a.cyl) + struct.pack('<II', start, count))
    mbr += entry + bytes(48) + b'\x55\xAA'
    with open(a.out, 'r+b') as f:
        f.write(mbr)

    img = '%s@@%d' % (a.out, start * 512)
    mtools('mformat', '-i', img, '-T', str(count), '-h', str(HEADS), '-s', str(SECTORS),
           '-H', str(start), '::', img=img)
    # no volume label: it would take the first directory entry, where the
    # DOS boot code expects IO.SYS

    # DOS's boot code, keeping the BPB mformat wrote (bytes 3..3Dh)
    boot = open(bootf, 'rb').read()
    if len(boot) > 512:                     # assembled at ORG 7C00h
        boot = boot[0x7C00:0x7C00 + 512]
    with open(a.out, 'r+b') as f:
        f.seek(start * 512)
        vbr = bytearray(f.read(512))
        new = bytearray(boot)
        new[3:0x3E] = vbr[3:0x3E]
        new[3:11] = oem
        new[0x24] = 0x80                    # BIOS drive number
        f.seek(start * 512)
        f.write(new)

    # system files first: the boot code expects them as the first two entries
    for src, name in sysfiles:
        mtools('mcopy', '-i', img, src, '::' + name, img=img)
        mtools('mattrib', '-i', img, '+s', '+h', '+r', '::' + name, img=img)
    if shell:
        mtools('mcopy', '-i', img, shell, '::COMMAND.COM', img=img)
    put_files(a.files, img)


if __name__ == '__main__':
    main()
