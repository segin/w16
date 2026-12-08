#!/usr/bin/env python3
"""gdbtrace - watch what code reads and writes while Windows 3.1 runs in
QEMU, through QEMU's gdb stub (gdb's machine interface) and data
watchpoints: a run-time observation tool (ARCHITECTURE.md 12.24).

It never looks at instructions: at each breakpoint or watchpoint it logs
registers (CS:EIP as numbers, the stack's words), the address and the
value; tests/apps/tk96.c, running inside Windows, says on QEMU's debug
console (port E9h) where to break, and at the end which module and
segment each block of memory is, so that the log can name
MODULE:segment:offset for each hit.

usage: gdbtrace.py IMAGE OUT [options]
  --watch SPEC   what to watch once KERNEL's LoadModule (the first proc
                 TK96 names) is called with Win32s's lpCmdShow block (count
                 0Ch): comma-separated TARGET+OFF:LEN, TARGET one of struct
                 (the structure the block's far pointer names) or code (the
                 far pointer at struct+0Ah); LEN 1, 2 or 4 (at most four
                 watches: the processor has four debug registers). Default
                 struct+0:4,struct+4:4,struct+8:4,struct+0C:4 (TCG takes more
                 than four)
  --max-hits N   stop watching an address after N hits (default 64)
  --timeout S    end the run after S seconds (default 240)
  --cpu MODEL, --mem MB, --port P, --accel tcg|kvm (default tcg: under
                 KVM the guest's own debug traps reach gdb, not Windows)
OUT/trace.log: the hits, OUT/debugcon.txt: TK96's lines, OUT/qemu.txt.
"""
import argparse
import os
import queue
import re
import subprocess
import sys
import threading
import time


class MI:
    """gdb's machine interface: commands in, records out (a reader thread)"""

    def __init__(self, log):
        self.p = subprocess.Popen(['gdb', '--interpreter=mi3', '-nx', '-q'],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True, bufsize=1)
        self.q = queue.Queue()
        self.log = log
        self.tok = 100
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        for line in self.p.stdout:
            self.q.put(line.rstrip('\n'))
        self.q.put(None)

    def cmd(self, text, timeout=30):
        """run a command; the console output and the result record"""
        self.tok += 1
        t = str(self.tok)
        self.p.stdin.write(t + text + '\n')
        self.p.stdin.flush()
        out = []
        end = time.time() + timeout
        while time.time() < end:
            try:
                line = self.q.get(timeout=0.5)
            except queue.Empty:
                continue
            if line is None:
                raise RuntimeError('gdb ended')
            if line.startswith('~') or line.startswith('@'):
                out.append(_unq(line[1:]))
            elif line.startswith('*stopped'):
                self.pending_stop = line
            elif line.startswith(t + '^'):
                return ''.join(out), line
        raise RuntimeError('gdb: no answer to ' + text)

    def wait_stop(self, timeout):
        """the next *stopped record, or None"""
        if getattr(self, 'pending_stop', None):
            s, self.pending_stop = self.pending_stop, None
            return s
        end = time.time() + timeout
        while time.time() < end:
            try:
                line = self.q.get(timeout=0.2)
            except queue.Empty:
                return None
            if line is None:
                raise RuntimeError('gdb ended')
            if line.startswith('*stopped'):
                return line
        return None


def _unq(s):
    s = s.strip()
    if s.startswith('"') and s.endswith('"'):
        s = s[1:-1]
    return bytes(s, 'latin1').decode('unicode_escape')


class Target:
    def __init__(self, mi):
        self.mi = mi

    def regs(self):
        """segment selectors and bases, EIP, ESP, GDT and LDT bases (QEMU's
        monitor: info registers)"""
        out, _ = self.mi.cmd('-interpreter-exec console "monitor info registers"')
        r = {}
        m = re.search(r'EIP=([0-9a-f]+)', out)
        r['eip'] = int(m.group(1), 16) if m else 0
        for name in ('EAX', 'EBX', 'ECX', 'EDX', 'ESI', 'EDI', 'EBP', 'ESP'):
            m = re.search(name + r'=([0-9a-f]+)', out)
            r[name.lower()] = int(m.group(1), 16) if m else 0
        for seg in ('ES', 'CS', 'SS', 'DS', 'FS', 'GS', 'LDT'):
            m = re.search(r'^' + seg + r' ?=([0-9a-f]+) ([0-9a-f]+) ([0-9a-f]+)', out, re.M)
            if m:
                r[seg.lower()] = int(m.group(1), 16)
                r[seg.lower() + 'base'] = int(m.group(2), 16)
        m = re.search(r'^GDT= +([0-9a-f]+) ([0-9a-f]+)', out, re.M)
        r['gdtbase'] = int(m.group(1), 16) if m else 0
        return r

    def read(self, addr, n):
        _, res = self.mi.cmd('-data-read-memory-bytes 0x%x %d' % (addr, n))
        m = re.search(r'contents="([0-9a-f]*)"', res)
        return bytes.fromhex(m.group(1)) if m else b''

    def word(self, addr):
        b = self.read(addr, 2)
        return b[0] | b[1] << 8 if len(b) == 2 else None

    def lin(self, sel, off, r):
        """a selector:offset's linear address (the descriptor tables)"""
        table = r['ldtbase'] if sel & 4 else r['gdtbase']
        d = self.read(table + (sel & ~7), 8)
        if len(d) < 8:
            return None
        base = d[2] | d[3] << 8 | d[4] << 16 | d[7] << 24
        return base + off


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('image')
    ap.add_argument('out')
    ap.add_argument('--watch', default='struct+0:4,struct+4:4,struct+8:4,struct+0C:4')
    ap.add_argument('--max-hits', type=int, default=64)
    ap.add_argument('--timeout', type=int, default=240)
    ap.add_argument('--cpu', default='qemu32')
    ap.add_argument('--mem', default='64')
    ap.add_argument('--port', type=int, default=1234)
    ap.add_argument('--accel', default='tcg')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    con = os.path.join(a.out, 'debugcon.txt')
    open(con, 'w').close()
    log = open(os.path.join(a.out, 'trace.log'), 'w')

    def note(s):
        log.write(s + '\n')
        log.flush()

    # TCG, QEMU's own processor: under KVM the guest's own debug traps go
    # to gdb while it is attached (WIN386's, endlessly at one address)
    accel = a.accel
    qemu = subprocess.Popen(
        ['qemu-system-i386', '-accel', accel, '-cpu', a.cpu, '-m', a.mem, '-machine', 'pc',
         '-vga', 'std', '-display', 'none', '-no-reboot', '-monitor', 'none',
         '-serial', 'none', '-parallel', 'none', '-debugcon', 'file:' + con,
         '-drive', 'file=%s,format=raw,if=ide,index=0' % a.image,
         '-gdb', 'tcp:127.0.0.1:%d' % a.port, '-S'],
        stdout=open(os.path.join(a.out, 'qemu.txt'), 'w'), stderr=subprocess.STDOUT)
    mi = MI(log)
    t = Target(mi)
    end = time.time() + a.timeout
    try:
        time.sleep(1)
        mi.cmd('-gdb-set mi-async on')     # (commands while it runs)
        mi.cmd('-gdb-set architecture i386')
        mi.cmd('-target-select remote 127.0.0.1:%d' % a.port)
        mi.cmd('-exec-continue')
        seen = 0
        flag = None
        procs = {}
        phase = 'wait'          # wait -> armed (LoadModule) -> watching
        watches = {}            # gdb number -> [label, addr, hits]
        bkpt = {}               # gdb number -> proc name
        while time.time() < end:
            lines = open(con, encoding='latin1').read().split('\n')
            for line in lines[seen:-1]:
                note('CON ' + line)
                f = line.split()
                if line.startswith('GDBTRACE flag'):
                    flag = int(f[2], 16)
                elif line.startswith('GDBTRACE proc'):
                    procs[f[2]] = int(f[3], 16)
                elif line.startswith('GDBTRACE wait') and flag:
                    mi.cmd('-exec-interrupt')
                    mi.wait_stop(10)
                    for name, addr in procs.items():
                        if addr:
                            _, res = mi.cmd('-break-insert -h *0x%x' % addr)
                            n = re.search(r'number="(\d+)"', res)
                            if n:
                                bkpt[n.group(1)] = (name, addr)
                                note('BREAK %s at %08X' % (name, addr))
                    mi.cmd('-data-write-memory-bytes 0x%x 0100' % flag)
                    phase = 'armed'
                    mi.cmd('-exec-continue')
                elif line.startswith('GDBTRACE done'):
                    end = 0
            seen = max(seen, len(lines) - 1)
            stop = mi.wait_stop(0.3)
            if not stop:
                continue
            r = t.regs()
            pc = r.get('csbase', 0) + r['eip']
            # (QEMU stops at a breakpoint's linear address; gdb compares
            # its address with EIP alone and calls it a SIGTRAP)
            num = next((n for n, (nm, ad) in bkpt.items() if ad == pc), None)
            if num is not None:
                name = bkpt[num][0]
                sp = r['ssbase'] + (r['esp'] & 0xFFFF)
                stk = t.read(sp, 12)
                w = [stk[i] | stk[i + 1] << 8 for i in range(0, len(stk) - 1, 2)]
                note('HIT %s from %04X:%04X ss:sp %04X:%04X words %s' % (
                    name, w[1], w[0], r['ss'], r['esp'] & 0xFFFF,
                    ' '.join('%04X' % x for x in w)))
                armed = False
                # LoadModule(name, params): params at [sp+4]
                params = None
                if name.startswith('KERNEL.002D') and len(w) >= 4 and (w[2], w[3]) != (0xFFFF, 0xFFFF):
                    params = t.lin(w[3], w[2], r)
                blk = t.read(params, 10) if params else b''
                if len(blk) == 10:
                    bw = [blk[i] | blk[i + 1] << 8 for i in range(0, 10, 2)]
                    cl = t.lin(bw[2], bw[1], r)
                    cb = t.read(cl, 128) if cl else b''
                    note('  params env %04X cmdline %04X:%04X "%s" show %04X:%04X' % (
                        bw[0], bw[2], bw[1],
                        cb[1:1 + cb[0]].decode('latin1', 'replace') if cb else '',
                        bw[4], bw[3]))
                    if bw[0]:
                        eb = t.read(t.lin(bw[0], 0, r), 160)
                        note('  env: %s' % eb.split(b'\0\0')[0].replace(b'\0', b' | ').decode('latin1', 'replace'))
                    show = t.lin(blk[8] | blk[9] << 8, blk[6] | blk[7] << 8, r)
                    sb = t.read(show, 16) if show else b''
                    sw = [sb[i] | sb[i + 1] << 8 for i in range(0, len(sb) - 1, 2)]
                    note('  lpCmdShow %s' % ' '.join('%04X' % x for x in sw))
                    if sw and sw[0] == 0x0C:
                        armed = True
                        st = t.lin(sw[3], sw[2], r)
                        code = None
                        sd = t.read(st, 0x1C)
                        if len(sd) == 0x1C:
                            code = t.lin(sd[0xC] | sd[0xD] << 8, sd[0xA] | sd[0xB] << 8, r)
                        note('  struct %04X:%04X lin %08X: %s' % (sw[3], sw[2], st, sd.hex(' ')))
                        if code is not None:
                            note('  code pointer lin %08X' % code)
                # past the breakpoint: lifted for one instruction
                mi.cmd('-break-delete ' + num)
                del bkpt[num]
                mi.cmd('-exec-step-instruction')
                mi.wait_stop(30)
                if not armed:
                    _, res = mi.cmd('-break-insert -h *0x%x' % pc)
                    n = re.search(r'number="(\d+)"', res)
                    if n:
                        bkpt[n.group(1)] = (name, pc)
                else:
                    for nb in list(bkpt):
                        mi.cmd('-break-delete ' + nb)
                    bkpt.clear()
                    for spec in a.watch.split(','):
                        m = re.match(r'(struct|code)\+([0-9A-Fa-f]+):([124])$', spec)
                        if not m:
                            continue
                        base = st if m.group(1) == 'struct' else code
                        if base is None:
                            continue
                        addr = base + int(m.group(2), 16)
                        typ = {'1': 'char', '2': 'short', '4': 'int'}[m.group(3)]
                        _, res = mi.cmd('-break-watch -a "*(%s *)0x%x"' % (typ, addr))
                        n = re.search(r'number="(\d+)"', res)
                        if n:
                            watches[n.group(1)] = [spec, addr, 0]
                            note('WATCH %s lin %08X (%s)' % (spec, addr, n.group(1)))
                    phase = 'watching'
            else:
                wn = re.search(r'wpt=\{number="(\d+)"', stop) or re.search(r'hw-awpt=\{number="(\d+)"', stop)
                wn = wn.group(1) if wn else None
                val = re.search(r'value=\{([^}]*)\}', stop)
                if wn in watches:
                    wv = watches[wn]
                    wv[2] += 1
                    note('ACCESS %s lin %08X by %04X:%08X (lin %08X) ss %04X esp %08X eax %08X %s' % (
                        wv[0], wv[1], r.get('cs', 0), r['eip'], pc, r.get('ss', 0), r['esp'],
                        r['eax'], val.group(1) if val else ''))
                    if wv[2] >= a.max_hits:
                        mi.cmd('-break-delete ' + wn)
                        note('  (%s: %d hits, no longer watched)' % (wv[0], wv[2]))
                        del watches[wn]
                else:
                    note('STOP %s at %04X:%08X' % (stop[:120], r.get('cs', 0), r['eip']))
            mi.cmd('-exec-continue')
        # what is left of the console, the blocks for naming
        for line in open(con, encoding='latin1').read().split('\n')[seen:]:
            if line:
                note('CON ' + line)
    finally:
        try:
            mi.p.kill()
        except Exception:
            pass
        qemu.kill()
        log.close()
    name_hits(os.path.join(a.out, 'trace.log'))


def name_hits(path):
    """trace.log's hits named MODULE:segment+offset (TK96's BLK lines)"""
    blks = []
    lines = open(path).read().split('\n')
    for line in lines:
        f = line.split()
        if len(f) >= 7 and f[0] == 'CON' and f[1] == 'BLK':
            blks.append((int(f[4], 16), int(f[5], 16), f[2], int(f[3], 16)))
    out = []
    for line in lines:
        m = re.search(r'\(lin ([0-9A-F]{8})\)', line)
        if m and line.startswith('ACCESS'):
            pc = int(m.group(1), 16)
            for base, size, mod, seg in blks:
                if base <= pc < base + size:
                    line += '  = %s seg %d +%04X' % (mod, seg, pc - base)
                    break
        out.append(line)
    open(path, 'w').write('\n'.join(out))


if __name__ == '__main__':
    main()
