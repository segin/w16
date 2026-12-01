#!/usr/bin/env python3
"""mkcrd - make Cardfile .CRD files for tests (docs/crd-format.md): many
cards, long texts, a 3.0 picture with any header, a file cut short.

usage: mkcrd.py [options] OUT.CRD
  -n N          N cards (default 1), index lines "Card 00001" ... in
                order, each with the text "Text 00001" unless -t
  -t TEXT       every card's text (\\n becomes CR LF); "@N" makes an N-byte
                text of words ("lorem0 lorem1 ..." with CR LF every 40),
                "zq @N" the same after "zq ";
                "A|B|C": card 1 A, card 2 B, ... (repeated)
  --last TEXT   the last card's text instead (same forms)
  --pic W,H,X,Y,SIZE   the first card has a 3.0 (MGC) picture whose header
                says W x H at X,Y with SIZE bytes of bits; SIZE bytes of
                0xAA follow (a header that does not match its bits is the
                point: Cardfile must not read past them)
  --cut BYTES   keep only the first BYTES bytes of the file (a file cut
                short: negative counts from the end)
The files are MGC (no objects), as Cardfile 3.1 writes a file without
pictures; the index entries' fields are the line, a NUL and zeros.
"""
import argparse
import struct


def text_of(spec, i):
    if spec is None:
        return b'Text %05d' % i
    pre, at, num = spec.rpartition('@')
    if at and num.isdigit():
        n = int(num)
        out, line, k = b'', pre.encode('latin-1'), 0
        while len(out) + len(line) < n:
            w = b'lorem%d ' % k
            k += 1
            if len(line) + len(w) > 40:
                out += line.rstrip(b' ') + b'\r\n'
                line = b''
            line += w
        return (out + line)[:n]
    return spec.replace('\\n', '\r\n').encode('latin-1')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out')
    ap.add_argument('-n', type=int, default=1)
    ap.add_argument('-t')
    ap.add_argument('--last')
    ap.add_argument('--pic')
    ap.add_argument('--cut', type=int)
    a = ap.parse_args()
    if not 0 <= a.n <= 0xFFFF:
        ap.error('the card count is a WORD')
    bodies = []
    texts = a.t.split('|') if a.t and '|' in a.t else [a.t]
    for i in range(1, a.n + 1):
        t = text_of(a.last if (i == a.n and a.last is not None) else texts[(i - 1) % len(texts)], i)
        if i == 1 and a.pic:
            w, h, x, y, size = (int(v) for v in a.pic.split(','))
            pic = struct.pack('<HHHHH', size & 0xFFFF, w, h, x, y) + b'\xaa' * size
        else:
            pic = struct.pack('<H', 0)
        bodies.append(pic + struct.pack('<H', len(t)) + t)
    head = b'MGC' + struct.pack('<H', a.n)
    pos = len(head) + 52 * a.n
    index = []
    for i, b in enumerate(bodies, 1):
        line = (b'Card %05d' % i).ljust(40, b'\0')
        index.append(b'\0' * 6 + struct.pack('<I', pos) + b'\0' + line + b'\0')
        pos += len(b)
    d = head + b''.join(index) + b''.join(bodies)
    if a.cut is not None:
        d = d[:a.cut]
    open(a.out, 'wb').write(d)


if __name__ == '__main__':
    main()
