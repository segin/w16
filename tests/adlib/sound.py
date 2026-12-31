#!/usr/bin/env python3
"""sound - measures what ADLIB.DRV has played (tests/adlib/adlib.sh).

usage: sound.py scale|programs|drums|bend|NAME FILE.wav

scale and bend: the pitches, within 12 cents; programs and drums: each is heard, and how loud the softest and the
loudest are; any other: how much of the time there is sound, and its peak.
"""
import array
import math
import sys

kind, name = sys.argv[1:3]
try:
    raw = open(name, 'rb').read()
except OSError:
    sys.exit('FAIL %s: no sound' % kind)
rate = int.from_bytes(raw[24:28], 'little')
ch = int.from_bytes(raw[22:24], 'little')
x = array.array('h', raw[44:44 + (len(raw) - 44) // (2 * ch) * 2 * ch])[::ch]     # (the chip has one channel)
w = rate // 100


def rms(s):
    m = sum(s) / len(s)
    return math.sqrt(sum(v * v for v in s) / len(s) - m * m if len(s) else 0) / 32768


level = [rms(x[i:i + w]) for i in range(0, len(x) - w, w)]
if not level or max(level) < 1e-3:
    sys.exit('FAIL %s: silence' % kind)
loudest = max(level)
start = next(i for i, v in enumerate(level) if v > loudest / 30) * w


def strength(s, f):
    """how much of the frequency f there is (Goertzel)"""
    k = 2 * math.cos(2 * math.pi * f / rate)
    a = b = 0.0
    for v in s:
        a, b = v + k * a - b, a
    return a * a + b * b - k * a * b


def pitch(at, secs, near):
    n = int(secs * rate)
    s = [v * (0.5 - 0.5 * math.cos(2 * math.pi * i / n)) for i, v in enumerate(x[at:at + n])]
    best = 0
    for step in (20, 5, 1):             # cents, around the best so far
        best = max((best + step * i for i in range(-5, 6)), key=lambda c: strength(s, near * 2 ** (c / 1200)))
    return near * 2 ** (best / 1200)


def cents(a, b):
    return 1200 * math.log2(a / b)


hz = lambda n: 440 * 2 ** ((n - 69) / 12)
bad = 0
if kind == 'scale':
    worst = 0
    for i, n in enumerate(range(36, 97, 5)):
        c = cents(pitch(start + int((i * .5 + .08) * rate), .3, hz(n)), hz(n))
        worst = max(worst, abs(c))
    bad = worst > 12
    text = '13 notes, at most %.1f cents off' % worst
elif kind == 'bend':
    got = [cents(pitch(start + int((i * .5 + .1) * rate), .3, hz(n)), hz(n)) for i, n in enumerate((69, 71, 67, 81))]
    bad = max(map(abs, got)) > 12
    text = 'bent by ' + ', '.join('%+.1f' % g for g in got) + ' cents beside 0, +2, -2, +12 semitones'
elif kind in ('programs', 'drums'):
    n = 128 if kind == 'programs' else 47
    loud = []
    for i in range(n):
        a = (start + int(i * .5 * rate)) // w
        loud.append(20 * math.log10(max(max(level[a:a + 45]), 1e-6)))
    first = 0 if kind == 'programs' else 35
    med = sorted(loud)[n // 2]
    text = 'middle %.1f dB; ' % med + ', '.join('%d %+.0f' % (i + first, l - med) for i, l in enumerate(loud) if abs(l - med) > 7)
    bad = min(loud) < med - 30
else:
    s = level[start // w:]
    text = 'sound %.0f%% of %.0f s, peak %.2f, middle level %.3f' % (
        100 * sum(v > loudest / 100 for v in s) / len(s), len(s) / 100, max(map(abs, x)) / 32768, sorted(s)[len(s) // 2])
print('%s %s: %s' % ('FAIL' if bad else 'ok  ', kind, text))
sys.exit(1 if bad else 0)
