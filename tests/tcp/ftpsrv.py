#!/usr/bin/env python3
"""ftpsrv.py - a small FTP server for tests/tcp/ftprun.sh: one connection on
stdin and stdout (QEMU's guestfwd starts it).

usage: ftpsrv.py DIR LOG [old]
Files are DIR's, a flat directory and what MKD makes in it. The guest's
port N is reached at 127.0.0.1:20000+N; ports 3000 to 3009 of the server's
address lead to 127.0.0.1:23000 and on (ftprun.sh). LOG: every command.
old: a server that knows XPWD and the like only, and no PASV.
Names it treats specially: slow.bin is sent slowly.
"""
import fnmatch
import os
import socket
import sys
import time

root = os.path.abspath(sys.argv[1])
log = open(sys.argv[2], 'a', buffering=1)
old = sys.argv[3:] == ['old']
cwd = root
port = None                             # where data goes
lsock = None
npasv = 0
kind = 'A'


def say(s):
    log.write('  ' + s.split('\r\n')[0] + '\n')
    os.write(1, (s + '\r\n').encode('latin-1'))


def path(n):
    p = os.path.abspath(os.path.join(root if n.startswith('/') else cwd, n.lstrip('/')))
    return p if p == root or p.startswith(root + os.sep) else None


def data():
    global port, lsock
    if lsock:
        s, _ = lsock.accept()
        lsock.close()
        lsock = None
    else:
        s = socket.create_connection(('127.0.0.1', 20000 + port))
        port = None
    s.settimeout(20)
    return s


def names(arg):
    d = path(arg) if arg else cwd
    if d and os.path.isdir(d):
        return sorted(os.listdir(d))
    return sorted(n for n in os.listdir(cwd) if fnmatch.fnmatch(n, arg))


def send(b, slow=False):
    if port is None and not lsock:
        say('425 No data connection.')
        return
    say('150 Here it comes.')
    try:
        s = data()
        for i in range(0, len(b), 4096):
            s.sendall(b[i:i + 4096])
            if slow:
                time.sleep(0.8)
        s.close()
        say('226 Done.')
    except OSError as e:
        say('426 Broken: %s' % e)


def receive(p, how):
    say('150 Go ahead.')
    try:
        s = data()
        got = b''
        while True:
            d = s.recv(65536)
            if not d:
                break
            got += d
        s.close()
        with open(p, how) as f:
            f.write(got.replace(b'\r\n', b'\n') if kind == 'A' else got)
        say('226 Stored.')
    except OSError as e:
        say('426 Broken: %s' % e)


log.write('called\n')
say('220-A server for tests.\r\n  220 is not the end of this\r\n220 Ready.')
buf = b''
frm = None
while True:
    while b'\r\n' not in buf:
        d = os.read(0, 4096)
        if not d:
            log.write('closed\n')
            sys.exit(0)
        buf += d
    line, buf = buf.split(b'\r\n', 1)
    line = line.decode('latin-1')
    log.write(line + '\n')
    verb, _, arg = line.partition(' ')
    verb = verb.upper()
    if old and verb in ('PWD', 'MKD', 'RMD', 'PASV'):
        say('500 %s is not known here.' % verb)
    elif verb == 'USER':
        say('331 Password, please.')
    elif verb == 'PASS':
        say('230 Hello.' if arg == 'secret word' else '530 No.')
    elif verb == 'QUIT':
        say('221 Bye.')
        sys.exit(0)
    elif verb == 'TYPE':
        kind = arg[0]
        say('200 Type %s.' % arg)
    elif verb == 'PORT':
        v = [int(x) for x in arg.split(',')]
        port = v[4] * 256 + v[5]
        say('200 Port %d.' % port)
    elif verb == 'PASV':
        lsock = socket.socket()
        lsock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        lsock.bind(('127.0.0.1', 23000 + npasv))
        lsock.listen(1)
        lsock.settimeout(20)
        say('227 Entering Passive Mode (192,168,1,1,%d,%d).' % divmod(3000 + npasv, 256))
        npasv = (npasv + 1) % 10
    elif verb in ('PWD', 'XPWD'):
        say('257 "/%s" is where you are.' % os.path.relpath(cwd, root).replace('.', ''))
    elif verb in ('CWD', 'CDUP'):
        p = path(arg if verb == 'CWD' else '..') or root
        if os.path.isdir(p):
            cwd = p
            say('250 There.')
        else:
            say('550 No such directory.')
    elif verb in ('MKD', 'XMKD', 'RMD', 'XRMD', 'DELE'):
        try:
            {'M': os.mkdir, 'R': os.rmdir, 'D': os.remove}[verb.lstrip('X')[0]](path(arg))
            say('250 Done.')
        except (OSError, TypeError):
            say('550 %s: that does not work.' % arg)
    elif verb == 'RNFR':
        frm = path(arg)
        say('350 To what?' if frm and os.path.exists(frm) else '550 No such file.')
    elif verb == 'RNTO':
        os.rename(frm, path(arg))
        say('250 Renamed.')
    elif verb == 'NLST':
        n = names(arg)
        if n:
            send(''.join(x + '\r\n' for x in n).encode())
        else:
            say('550 No files found.')
    elif verb == 'LIST':
        send(''.join('-rw-r--r-- 1 w16 w16 %8d Dec 24 12:00 %s\r\n' % (os.path.getsize(os.path.join(cwd, x)), x) for x in names(arg)).encode())
    elif verb == 'RETR':
        p = path(arg)
        if p and os.path.isfile(p):
            b = open(p, 'rb').read()
            send(b.replace(b'\n', b'\r\n') if kind == 'A' else b, 'slow' in arg)
        else:
            say('550 %s: no such file.' % arg)
    elif verb in ('STOR', 'APPE'):
        receive(path(arg), 'wb' if verb == 'STOR' else 'ab')
    elif verb == 'HELP':
        say('214-These are known:\r\n   USER PASS QUIT\r\n214 That is all.')
    else:
        say('502 %s: not here.' % verb)
