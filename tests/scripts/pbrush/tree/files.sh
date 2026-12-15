#!/bin/sh
# tests/pbtree.sh's preparation for the files script: the pictures it
# opens, into DIR. One drawing (white, a red box, a blue disc, a black
# line; no antialiasing: four VGA colours) as ImageMagick's PCX files (an
# encoder not w16's: 1 bit, 4 planes, 8 bits, 3 planes of 8) and as MSP
# files (Windows 1's DanM and Windows 2's LinS, written here).
set -eu
d=${1:?usage: files.sh DIR}
mkdir -p "$d"
magick -size 200x120 xc:white +antialias -fill red -draw "rectangle 20,20 90,80" \
    -fill blue -draw "circle 140,60 140,20" -fill black -draw "line 0,119 199,0" "$d/t.png"
magick "$d/t.png" -colors 16 -type palette "$d/T16.PCX"
magick "$d/t.png" -type palette -depth 8 "$d/T8.PCX"
magick "$d/t.png" -type truecolor "$d/T24.PCX"
magick "$d/t.png" -monochrome "$d/T1.PCX"
magick "$d/t.png" -monochrome "$d/t1.pbm"
python3 - "$d" <<'PY'
import struct, sys
d = sys.argv[1]
raw = open(d + '/t1.pbm', 'rb').read()
# P4: magic, width height, then rows of bits with 1 black; MSP's 1 is white
parts = raw.split(b'\n', 2)
w, h = map(int, parts[1].split())
bpr = (w + 7) // 8
bits = parts[2]
rows = [bytes(255 - b for b in bits[y * bpr:(y + 1) * bpr]) for y in range(h)]
head = lambda key: key + struct.pack('<HHHHHHHHHHH', w, h, w, h, w, h, 0, 0, 0, 0, 0) + b'\0' * 6
open(d + '/DANM.MSP', 'wb').write(head(b'DanM') + b''.join(rows))
def rle(r):
    out, i = b'', 0
    while i < len(r):
        k = 1
        while i + k < len(r) and r[i + k] == r[i] and k < 255:
            k += 1
        if k >= 3:
            out += bytes([0, k, r[i]]); i += k
        else:
            j = i
            while j < len(r) and j - i < 255 and not (j + 2 < len(r) and r[j] == r[j + 1] == r[j + 2]):
                j += 1
            out += bytes([j - i]) + r[i:j]; i = j
    return out
packed = [rle(r) for r in rows]
open(d + '/LINS.MSP', 'wb').write(head(b'LinS') + b''.join(struct.pack('<H', len(p)) for p in packed) + b''.join(packed))
PY
rm -f "$d/t1.pbm"
