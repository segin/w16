#!/usr/bin/env python3
"""mkmidi - MIDI files of known contents for the sequencer scripts
(tests/mmsystem/mci/seq3.txt): what MCISEQ answers for lengths and
positions follows from their ticks, tempos and divisions, so the rule
can be worked out from Windows 3.1's answers. w16's own test material.

usage: mkmidi.py OUTDIR      writes T1.MID ... T7.MID and T5.RMI
  T1  format 0, 96 a quarter, 120 BPM, one note of 960 ticks, the end of
      track 48 ticks after it
  T2  format 1, 120 a quarter: tempo 352941 us, 400000 from tick 480,
      300000 from 960 (track 0); notes in track 1 to tick 1430, ends 1440
  T3  format 0, 96 a quarter: 10 tempo changes, 333333 and 444443 us
      alternating every 10 ticks, 100 ticks
  T4  SMPTE division, 25 frames of 40 ticks: 1000 ticks (one second)
  T5  T1 in a RIFF RMID form (T5.RMI)
  T6  format 0, 96 a quarter, 120 BPM: notes to tick 96, end at 960
  T7  format 0, 96 a quarter, tempo 352941: a note of 4127 ticks
  U1  format 0, 4 a quarter (a song pointer is a tick): 500000 us, 250000
      from tick 8, 1000000 from tick 16, a note to tick 24
  U2  format 1, U1's tempos in track 0, the note in track 1
  V1  format 0, 4 a quarter: 500000 and 250000 us alternating every tick
      for 12 ticks, a note to tick 16
  V2  V1's tempos at 8 a quarter (a song pointer is two ticks)
  V3  format 0, 96 a quarter: T3's tempos (every 10 ticks), a note to
      tick 240
"""
import os
import struct
import sys


def vlq(n):
    out = [n & 0x7F]
    n >>= 7
    while n:
        out.insert(0, 0x80 | (n & 0x7F))
        n >>= 7
    return bytes(out)


def track(events):
    """events: (tick, bytes), put in tick order (stable); the end of track
    is the last"""
    data = b''
    last = 0
    for tick, ev in sorted(events, key=lambda e: e[0]):
        data += vlq(tick - last) + ev
        last = tick
    return b'MTrk' + struct.pack('>I', len(data)) + data


def tempo(us):
    return b'\xff\x51\x03' + us.to_bytes(3, 'big')


EOT = b'\xff\x2f\x00'


def midi(fmt, div, tracks):
    return b'MThd' + struct.pack('>IHHH', 6, fmt, len(tracks), div) + b''.join(tracks)


def note(t0, t1, key=60, ch=0):
    return [(t0, bytes([0x90 | ch, key, 100])), (t1, bytes([0x80 | ch, key, 0]))]


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    files = {}
    t1 = midi(0, 96, [track([(0, tempo(500000)), (0, b'\xc0\x00')] + note(0, 960) + [(1008, EOT)])])
    files['T1.MID'] = t1
    files['T2.MID'] = midi(1, 120, [
        track([(0, tempo(352941)), (480, tempo(400000)), (960, tempo(300000)), (1440, EOT)]),
        track([(0, b'\xc1\x05')] + note(0, 470, 64, 1) + note(480, 950, 67, 1) +
              note(960, 1430, 72, 1) + [(1440, EOT)])])
    ev = []
    for k in range(10):
        ev.append((k * 10, tempo(333333 if k % 2 == 0 else 444443)))
    ev = ev[:1] + [(0, b'\xc0\x00')] + ev[1:]
    ev += note(0, 100)
    ev.sort(key=lambda e: e[0])
    files['T3.MID'] = midi(0, 96, [track(ev + [(100, EOT)])])
    files['T4.MID'] = midi(0, (0x100 - 25) << 8 | 40, [track(note(0, 1000) + [(1000, EOT)])])
    files['T5.RMI'] = (b'RIFF' + struct.pack('<I', 4 + 8 + len(t1)) + b'RMID' + b'data' +
                       struct.pack('<I', len(t1)) + t1)
    files['T6.MID'] = midi(0, 96, [track([(0, tempo(500000))] + note(0, 96) + [(960, EOT)])])
    files['T7.MID'] = midi(0, 96, [track([(0, tempo(352941))] + note(0, 4127) + [(4127, EOT)])])
    u = [(0, tempo(500000)), (8, tempo(250000)), (16, tempo(1000000))]
    files['U1.MID'] = midi(0, 4, [track(u + note(0, 24) + [(24, EOT)])])
    files['U2.MID'] = midi(1, 4, [track(u + [(24, EOT)]), track(note(0, 24) + [(24, EOT)])])
    v = [(k, tempo(500000 if k % 2 == 0 else 250000)) for k in range(12)]
    files['V1.MID'] = midi(0, 4, [track(v + note(0, 16) + [(16, EOT)])])
    files['V2.MID'] = midi(0, 8, [track(v + note(0, 16) + [(16, EOT)])])
    w = [(k * 10, tempo(333333 if k % 2 == 0 else 444443)) for k in range(10)]
    files['V3.MID'] = midi(0, 96, [track(w + note(0, 240) + [(240, EOT)])])
    for name, data in files.items():
        open(os.path.join(out, name), 'wb').write(data)


main()
