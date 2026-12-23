#!/usr/bin/env python3
"""smbrelay.py: joins standard input and output to 127.0.0.1:$SMBRELAY_PORT. QEMU
starts one for each connection a guest makes to its guestfwd address
(tests/smb/clirun.sh): so a guest reaches tests/smb/smbsrv.py's port as
port 139, which only root could listen on."""
import os, socket, threading

s = socket.create_connection(('127.0.0.1', int(os.environ['SMBRELAY_PORT'])))
s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)


def up():
    while True:
        d = os.read(0, 65536)
        if not d:
            break
        s.sendall(d)
    s.shutdown(socket.SHUT_WR)


threading.Thread(target=up, daemon=True).start()
while True:
    d = s.recv(65536)
    if not d:
        break
    while d:
        d = d[os.write(1, d):]
os._exit(0)
