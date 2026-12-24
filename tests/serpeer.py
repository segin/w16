#!/usr/bin/env python3
"""serpeer.py SOCKET SCRIPT LOG: the far end of a guest's serial port, a
scripted one (tests/vcdprobe.sh, tests/vcommcmp.sh): it connects to QEMU's
character device SOCKET (unix:SOCKET,server=on,wait=off) and does what
SCRIPT's lines say, with everything the guest sent in LOG.

  wait TEXT [SECS]   until the guest has sent TEXT (since the last wait)
  send TEXT          sent (python escapes: \\r, \\x13)
  bytes N [RATE]     N bytes, 0, 1, 2 ... , RATE a second (0: at once)
  sleep SECS
LOG: "< text" what came, "! line" a wait that ran out, "> n bytes" sent.
"""
import socket
import sys
import time


def main():
    path, script, logname = sys.argv[1:4]
    log = open(logname, 'w', buffering=1)
    s = None
    for _ in range(600):
        try:
            s = socket.socket(socket.AF_UNIX)
            s.connect(path)
            break
        except OSError:
            s.close()
            s = None
            time.sleep(0.1)
    if s is None:
        log.write('! no guest\n')
        return
    s.settimeout(0.05)
    buf = b''
    got = b''

    def pump():
        nonlocal buf, got
        try:
            d = s.recv(4096)
        except socket.timeout:
            return True
        except OSError:
            return False
        if not d:
            return False
        buf += d
        got += d
        return True

    def put(d):
        # (a guest that does not take its bytes for a while: the time-out
        # is for reading only)
        s.settimeout(60)
        s.sendall(d)
        s.settimeout(0.05)

    alive = True
    for line in open(script):
        line = line.rstrip('\n')
        op, _, arg = line.partition(' ')
        if op == 'wait':
            w = arg.split()
            t0 = time.time()
            limit = float(w[1]) if len(w) > 1 else 120
            pat = w[0].encode().decode('unicode_escape').encode('latin-1')
            while alive and pat not in buf and time.time() - t0 < limit:
                alive = pump()
            if pat in buf:
                buf = buf[buf.index(pat) + len(pat):]
            else:
                log.write('! %s\n' % line)
        elif op == 'send':
            d = arg.encode().decode('unicode_escape').encode('latin-1')
            put(d)
            log.write('> %d bytes\n' % len(d))
        elif op == 'bytes':
            w = arg.split()
            n = int(w[0])
            rate = float(w[1]) if len(w) > 1 else 0
            d = bytes(i & 255 for i in range(n))
            if rate:
                t0 = time.time()
                for i in range(n):
                    put(d[i:i + 1])
                    time.sleep(max(0.0, t0 + (i + 1) / rate - time.time()))
            else:
                put(d)
            log.write('> %d bytes\n' % n)
        elif op == 'sleep':
            t0 = time.time()
            while alive and time.time() - t0 < float(arg):
                alive = pump()
    while alive:
        alive = pump()
    log.write('< %r\n' % got.decode('latin-1'))


if __name__ == '__main__':
    main()
