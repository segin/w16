#!/usr/bin/env python3
"""termpeer.py SOCKET|tcp:PORT LOG SECS: the other computer, for w16's Terminal (boot-test
case terminal; its keys: tests/scripts/qemu/terminal.txt). It follows what
Terminal does: a word typed, a modem dialed, files by XMODEM and Kermit in
both directions, a text file, a function key, a modem hung up. Written from
the protocols' descriptions, not from Terminal's own code. LOG: a line "ok ..."
or "FAIL ..." for each.
"""
import random
import socket
import sys
import time

random.seed(5)
DATA = bytes(random.randrange(256) for _ in range(700)) + b'\x01\x04\x18\x1a##&&' + b'end'


class Line:
    def __init__(self, path, end):
        self.end = end
        self.buf = b''
        if path.startswith('tcp:'):             # (DOSBox's null modem calls us)
            lst = socket.create_server(('127.0.0.1', int(path[4:])))
            lst.settimeout(max(1, end - time.time()))
            self.s = lst.accept()[0]
            self.s.settimeout(0.1)
            return
        while True:
            self.s = socket.socket(socket.AF_UNIX)
            try:
                self.s.connect(path)
                break
            except OSError:
                self.s.close()
                if time.time() > end:
                    raise TimeoutError('no guest')
                time.sleep(0.2)
        self.s.settimeout(0.1)

    def send(self, b):
        self.s.sendall(b)

    def more(self):
        if time.time() > self.end:
            raise TimeoutError('no time left, have %r' % self.buf[:60])
        try:
            b = self.s.recv(4096)
            if not b:
                raise TimeoutError('the guest has gone')
            self.buf += b
        except socket.timeout:
            pass

    def byte(self, secs):
        """the next one, None after so long"""
        t = time.time() + secs
        while not self.buf:
            if time.time() > t:
                return None
            self.more()
        b, self.buf = self.buf[0], self.buf[1:]
        return b

    def until(self, text, secs=60):
        t = time.time() + secs
        while text not in self.buf:
            if time.time() > t:
                raise TimeoutError('no %r, but %r' % (text, self.buf[:80]))
            self.more()
        i = self.buf.index(text) + len(text)
        b, self.buf = self.buf[:i], self.buf[i:]
        return b


def crc(d):
    v = 0
    for b in d:
        v ^= b << 8
        for _ in range(8):
            v = (v << 1 ^ 0x1021 if v & 0x8000 else v << 1) & 0xFFFF
    return v


def xsend(l, data):
    l.until(b'C')
    n = 1
    spoil = 2                                   # (the second block comes damaged once)
    for at in range(0, len(data), 128):
        d = data[at:at + 128].ljust(128, b'\x1a')
        while True:
            c = crc(d)
            bad = d[:5] + bytes([d[5] ^ 8]) + d[6:] if n == spoil else d
            spoil = 0 if n == spoil else spoil
            l.send(bytes([1, n & 255, 255 - (n & 255)]) + bad + bytes([c >> 8, c & 255]))
            a = l.byte(15)
            if a == 6:
                break
            if a != 0x15:
                raise ValueError('block %d answered by %r' % (n, a))
        n += 1
    l.send(b'\x04')
    if l.byte(15) != 6:
        raise ValueError('the end was not acknowledged')


def xrecv(l):
    l.buf = b''
    for _ in range(20):
        l.send(b'C')
        b = l.byte(2)
        if b is not None:
            break
    out, n = b'', 1
    while True:
        if b == 4:
            l.send(b'\x06')
            return out
        if b != 1:
            raise ValueError('a block begins with %r' % b)
        p = bytes(l.byte(5) for _ in range(132))
        d = p[2:130]
        if p[0] != n & 255 or p[0] + p[1] != 255 or crc(d) != p[130] << 8 | p[131]:
            raise ValueError('block %d is wrong' % n)
        out += d
        n += 1
        l.send(b'\x06')
        b = l.byte(15)


def kpack(seq, kind, data=b''):
    b = bytes([len(data) + 3 + 32, (seq & 63) + 32]) + kind + data
    s = sum(b)
    return b'\x01' + b + bytes([(s + ((s & 192) >> 6) & 63) + 32]) + b'\r'


def kget(l, secs=12):
    while True:
        b = l.byte(secs)
        if b is None:
            raise TimeoutError('no packet')
        if b == 1:
            break
    n = l.byte(5)
    p = bytes(l.byte(5) for _ in range(n - 32))
    s = n + sum(p[:-1])
    if (s + ((s & 192) >> 6) & 63) + 32 != p[-1]:
        raise ValueError('a packet with a wrong check')
    return p[0] - 32, p[1:2], p[2:-1]


PARAMS = bytes([94 + 32, 8 + 32, 32, 64, 13 + 32, 35]) + b'N1'


def ksend(l, data):
    l.buf = b''
    seq = 0

    def go(kind, d=b''):
        nonlocal seq
        for _ in range(8):
            l.send(kpack(seq, kind, d))
            try:
                while True:
                    s, k, r = kget(l, 4)
                    if k == b'Y' and s == seq & 63:
                        seq += 1
                        return r
                    if k == b'E':
                        raise ValueError('Terminal says %r' % r)
                    if s == seq & 63 and k == b'N':
                        break
            except TimeoutError:
                pass
        raise TimeoutError('%r was not acknowledged' % kind)
    go(b'S', PARAMS)
    go(b'F', b'X.BIN')
    d = b''
    for b in data:
        q = b & 127
        c = bytes([35, b ^ 64]) if q < 32 or q == 127 else bytes([35, b]) if q == 35 else bytes([b])
        if len(d) + len(c) > 88:
            go(b'D', d)
            d = b''
        d += c
    go(b'D', d)
    go(b'Z')
    go(b'B')


def krecv(l):
    l.buf = b''
    out, want = b'', 0
    while True:
        s, k, d = kget(l, 30)
        if s != want & 63:
            l.send(kpack(s, b'Y'))
            continue
        l.send(kpack(s, b'Y', PARAMS if k == b'S' else b''))
        want += 1
        i = 0
        while k == b'D' and i < len(d):
            c = d[i]
            if c == 35:
                i += 1
                c = d[i]
                if 63 <= c & 127 <= 95:
                    c ^= 64
            out += bytes([c])
            i += 1
        if k == b'B':
            l.until(b'\r', 2)
            return out
        if k == b'E':
            raise ValueError('Terminal says %r' % d)


def main():
    path, log, secs = sys.argv[1], open(sys.argv[2], 'w', buffering=1), float(sys.argv[3])
    l = Line(path, time.time() + secs)

    def step(name, f):
        try:
            r = f()
            log.write('%s %s%s\n' % ('FAIL' if r else 'ok', name, ': %s' % r if r else ''))
        except (OSError, ValueError, TypeError) as e:
            log.write('FAIL %s: %s\n' % (name, e))
            if isinstance(e, TimeoutError) and 'guest has gone' in str(e):
                raise SystemExit

    def same(got, want):
        return None if got == want else '%d bytes, not the %d: %r' % (len(got), len(want), got[:40])

    def word():
        l.until(b'hello', 90)
        l.send(b'\x1b[2J\x1b[3;7H\x1b[6n')
        return same(l.until(b'R', 10), b'\x1b[3;7R')

    def call():
        r = same(l.until(b'\r', 40), b'ATQ0V1E1S0=0\r') or same(l.until(b'\r', 10), b'ATDT555-1234\r')
        l.send(b'\r\nBUSY?\r\n')
        time.sleep(1)
        l.send(b'\r\nCONNECT 9600\r\n')
        return r

    def xup():
        got = xrecv(l)
        return same(got.rstrip(b'\x1a'), DATA) if len(got) % 128 == 0 else 'no whole blocks'

    def text():
        return same(l.until(b'three\r', 40), b'one\rtwo\rthree\r')

    def hang():
        r = same(l.until(b'+++', 40), b'+++')
        t = time.time()
        r = r or same(l.until(b'\r', 10), b'ATH\r')
        return r or ('no silence behind +++' if time.time() - t < 0.8 else None)
    step('typed, and the cursor asked for', word)
    step('a modem dialed', call)
    step('XMODEM to Terminal, a block damaged', lambda: xsend(l, DATA))
    step('XMODEM from Terminal', xup)
    step('Kermit to Terminal', lambda: ksend(l, DATA))
    step('Kermit from Terminal', lambda: same(krecv(l), DATA))
    step('a text file', text)
    step('a function key', lambda: same(l.until(b'^', 40), b'user\r^'))
    step('hung up', hang)


main()
