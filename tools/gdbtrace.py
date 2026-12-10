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
  --break LIN,...  linear addresses to break on as well (hex; LIN-LIN
                 every byte between: the first that runs is an instruction's
                 start), logged with all registers and segment bases
  --find WORD,...  at those breaks, every place in DS, ES and SS holding
                 these words
  --gpf IP,...   stop in the protection-fault handler (IDT 0Dh) when the
                 fault came from ring 1-3 at that IP: the fault frame (error
                 code, CS:EIP, SS:ESP), the user stack, all registers, and
                 where the faulting selector is held in DS, ES or SS
  --step NAME:N  at breakpoint NAME (TK96's MOD.ORD, #LIN... for --break's,
                 #LIN for the first of them that runs) step N instructions,
                 logging the registers after each (STEP lines); a far call
                 out of the segment is run through to its return; ends at a
                 fault (ring 0)
  --faults       OUT/faults.log: QEMU's register dump for every fault 0Bh
                 and 0Dh taken at ring 1-3 (QEMU's -d int, filtered)
  --cpu MODEL, --mem MB, --port P, --accel tcg|kvm (default tcg: under
                 KVM the guest's own debug traps reach gdb, not Windows)
OUT/trace.log: the hits, OUT/debugcon.txt: TK96's lines, OUT/qemu.txt,
OUT/end.ppm: the screen when the run ends (and the END line: where the
processor was).
TK96 names a segment as MOD#SEG+OFF too (only for a segment loaded when
it looks); it starts [TK96] exec= (gdbtrace.sh: the Win32 program) once
the breakpoints are in, so that nothing runs before them.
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
        m = re.search(r'^CS ?=.*\b(CS32|CS16)\b', out, re.M)
        r['cs32'] = bool(m and m.group(1) == 'CS32')
        for seg in ('ES', 'CS', 'SS', 'DS', 'FS', 'GS', 'LDT'):
            m = re.search(r'^' + seg + r' ?=([0-9a-f]+) ([0-9a-f]+) ([0-9a-f]+)', out, re.M)
            if m:
                r[seg.lower()] = int(m.group(1), 16)
                r[seg.lower() + 'base'] = int(m.group(2), 16)
                r[seg.lower() + 'lim'] = int(m.group(3), 16)
        m = re.search(r'^GDT= +([0-9a-f]+) ([0-9a-f]+)', out, re.M)
        r['gdtbase'] = int(m.group(1), 16) if m else 0
        m = re.search(r'^IDT= +([0-9a-f]+) ([0-9a-f]+)', out, re.M)
        r['idtbase'] = int(m.group(1), 16) if m else 0
        return r

    def read(self, addr, n):
        _, res = self.mi.cmd('-data-read-memory-bytes 0x%x %d' % (addr, n))
        m = re.search(r'contents="([0-9a-f]*)"', res)
        return bytes.fromhex(m.group(1)) if m else b''

    def word(self, addr):
        b = self.read(addr, 2)
        return b[0] | b[1] << 8 if len(b) == 2 else None

    def desc(self, sel, r):
        """a selector's descriptor: (base, limit in bytes, access byte,
        32-bit), or None"""
        table = r['ldtbase'] if sel & 4 else r['gdtbase']
        d = self.read(table + (sel & ~7), 8)
        if len(d) < 8:
            return None
        base = d[2] | d[3] << 8 | d[4] << 16 | d[7] << 24
        lim = d[0] | d[1] << 8 | (d[6] & 15) << 16
        if d[6] & 0x80:
            lim = lim << 12 | 0xFFF
        return base, lim, d[5], bool(d[6] & 0x40)

    def lin(self, sel, off, r):
        """a selector:offset's linear address (the descriptor tables)"""
        table = r['ldtbase'] if sel & 4 else r['gdtbase']
        d = self.read(table + (sel & ~7), 8)
        if len(d) < 8:
            return None
        base = d[2] | d[3] << 8 | d[4] << 16 | d[7] << 24
        return base + off


def fault_args(a):
    """--faults: QEMU's exception log (-d int) through a pipe, keeping
    only faults 0Bh/0Dh taken at ring 1-3, each with the register dump
    that follows it (registers only, never instructions)"""
    if not a.faults:
        return []
    fifo = os.path.join(a.out, 'int.fifo')
    if os.path.exists(fifo):
        os.unlink(fifo)
    os.mkfifo(fifo)
    out = os.path.join(a.out, 'faults.log')

    def keep():
        with open(fifo, encoding='latin1') as f, open(out, 'w') as o:
            n = 0
            for line in f:
                if re.search(r'v=0[bd] ', line) and not re.search(r'cpl=0', line):
                    n = 24
                    o.write('\n')
                elif re.search(r'^\s*\d+: v=', line):
                    n = 0
                if n:
                    o.write(line)
                    o.flush()
                    n -= 1
    threading.Thread(target=keep, daemon=True).start()
    return ['-d', 'int', '-D', fifo]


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
    ap.add_argument('--break', dest='brk', default='',
                    help='LIN[,LIN...]: linear addresses to break on as well (hex), '
                         'logged with all registers')
    ap.add_argument('--find', default='',
                    help='WORD[,WORD...]: at those breaks, where in DS and SS these '
                         'words are (hex)')
    ap.add_argument('--gpf', default='',
                    help='IP[,IP...]: stop in the protection fault handler (IDT 0Dh) '
                         'when the fault came from ring 1-3 at that IP (hex), logging '
                         'the fault frame and all registers')
    ap.add_argument('--step', default='',
                    help='NAME:N: at that breakpoint (MOD.ORD as TK96 names it), '
                         'step up to N instructions logging the registers after each '
                         '(never the instructions); ends at ring 0 (a fault)')
    ap.add_argument('--over-below', type=lambda x: int(x, 16), default=0,
                    help='SEL: with --step, step over far calls only into selectors below SEL '
                         '(code loaded at boot) and into everything else; through ring 0 too')
    ap.add_argument('--callbacks', action='store_true',
                    help='with --step: at the first 32-bit code, break on every far pointer '
                         'ES holds into 16-bit ring-3 code (selectors from --over-below), '
                         'logging each call (#FP lines)')
    ap.add_argument('--cb-hits', type=int, default=4, help='hits logged per callback')
    ap.add_argument('--dispatch', default='',
                    help='OFF,...: the callbacks (#FP offsets in the 16-bit side\'s DGROUP) that are '
                         'dispatchers taking a function index in BX: for each new index, the calls '
                         'it makes into code loaded at boot, named from TK96\'s exports (DISPATCH lines)')
    ap.add_argument('--dispatch-steps', type=int, default=20000)
    ap.add_argument('--dispatch-quick', action='store_true',
                    help='with --dispatch: log each new index with the function W32ALL announced '
                         'last (DISPATCHQ lines), without stepping')
    ap.add_argument('--dump-es', default='',
                    help='FROM-TO (hex): with --step, at the first 32-bit code, ES:FROM..TO as words')
    ap.add_argument('--watch-es-from', type=lambda x: int(x, 16), default=0,
                    help='OFF (hex): --watch-es starts there')
    ap.add_argument('--watch-es', type=lambda x: int(x, 16), default=0,
                    help='N (hex): with --step, at the first 32-bit code watch ES up to N-1 dword by '
                         'dword, logging the 32-bit code\'s reads and writes (ACCESS es+OFF)')
    ap.add_argument('--faults', action='store_true',
                    help="faults.log: QEMU's register state at each protection fault "
                         "(13) and not-present fault (11) taken at ring 1-3")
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
         '-gdb', 'tcp:127.0.0.1:%d' % a.port, '-S'] + fault_args(a),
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
        conds = {}              # address -> gdb condition
        fphits = {}
        expmap = {}             # (selector, offset) -> MOD.ORD (TK96's exports)
        fpdefs = []             # the callbacks' (name, address)
        seen_idx = set()

        def trace_calls(r0, limit):
            """step from r0 until the code is 32-bit again (or limit
            steps); every far call into code loaded at boot (selectors
            below --over-below) is run through and named"""
            calls = []
            prev = r0
            for _ in range(limit):
                mi.cmd('-exec-step-instruction')
                if not mi.wait_stop(30):
                    calls.append('(no stop)')
                    break
                q = t.regs()
                cs = q.get('cs', 0)
                if q.get('cs32') and cs & 3:
                    break
                if not cs & 3:
                    fr = t.read(q['esp'], 12)
                    fw = [int.from_bytes(fr[i:i + 4], 'little') for i in range(0, 12, 4)]
                    eip0 = fw[0] if (fw[1] & 0xFFFF) == prev.get('cs', 0) else fw[1]
                    nums = []
                    for d in range(1, 16):
                        _, res = mi.cmd('-break-insert -h *0x%x' % (prev['csbase'] + eip0 + d))
                        tn = re.search(r'number="(\d+)"', res)
                        if tn:
                            nums.append(tn.group(1))
                    mi.cmd('-exec-continue')
                    mi.wait_stop(120)
                    for tn in nums:
                        mi.cmd('-break-delete ' + tn)
                    prev = t.regs()
                    continue
                pcs = prev.get('cs', 0)
                if cs != pcs and cs < a.over_below:
                    sk = t.read((q['ssbase'] + (q['esp'] & 0xFFFF)) & 0xFFFFFFFF, 4)
                    if len(sk) == 4 and (sk[2] | sk[3] << 8) == pcs:
                        ip = q['eip'] & 0xFFFF
                        calls.append(expmap.get((cs, ip), '%04X:%04X' % (cs, ip)))
                        _, res = mi.cmd('-break-insert -h *0x%x' % (prev['csbase'] + (sk[0] | sk[1] << 8)))
                        tn = re.search(r'number="(\d+)"', res)
                        mi.cmd('-exec-continue')
                        mi.wait_stop(300)
                        if tn:
                            mi.cmd('-break-delete ' + tn.group(1))
                        q = t.regs()
                prev = q
            else:
                calls.append('(step limit)')
            return calls
        nsteps = int(a.step.rsplit(':', 1)[1]) if a.step else 0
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
                    for x in filter(None, a.brk.split(',')):
                        lo, _, hi = x.partition('-')     # (LIN-LIN: each byte)
                        for v in range(int(lo, 16), int(hi or lo, 16) + 1):
                            procs['#LIN%X' % v] = v
                    if a.gpf:
                        r0 = t.regs()
                        g = t.read(r0['idtbase'] + 0x0D * 8, 8)
                        h = g[0] | g[1] << 8 | g[6] << 16 | g[7] << 24
                        procs['#GPF'] = h
                        conds[h] = '(%s) && (*(unsigned int *)($esp+8) & 3) != 0' % ' || '.join(
                            '*(unsigned int *)($esp+4) == 0x%x' % int(x, 16)
                            for x in a.gpf.split(','))
                    for name, addr in procs.items():
                        if addr:
                            _, res = mi.cmd('-break-insert -h %s*0x%x' % (
                                ('-c "%s" ' % conds[addr]) if addr in conds else '', addr))
                            n = re.search(r'number="(\d+)"', res)
                            if n:
                                bkpt[n.group(1)] = (name, addr)
                                note('BREAK %s at %08X' % (name, addr))
                    mi.cmd('-data-write-memory-bytes 0x%x 0100' % flag)
                    phase = 'armed'
                    mi.cmd('-exec-continue')
                elif line.startswith('GDBTRACE exp'):
                    so = f[3]
                    expmap[(int(so[:4], 16), int(so[4:], 16))] = f[2]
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
                # (a big stack segment, Win32's flat one: all of ESP)
                sp = (r['ssbase'] + (r['esp'] if r.get('sslim', 0) > 0xFFFF else r['esp'] & 0xFFFF)) & 0xFFFFFFFF
                stk = t.read(sp, 32)
                w = [stk[i] | stk[i + 1] << 8 for i in range(0, len(stk) - 1, 2)]
                w += [0] * (16 - len(w))
                note('HIT %s from %04X:%04X ss:sp %04X:%04X words %s' % (
                    name, w[1], w[0], r['ss'], r['esp'] & 0xFFFF,
                    ' '.join('%04X' % x for x in w)))
                if name == '#GPF':  # the fault frame on the ring 0 stack
                    fr = t.read(r['esp'], 24)
                    fw = [int.from_bytes(fr[i:i + 4], 'little') for i in range(0, len(fr) - 3, 4)]
                    note('  fault err %04X at %04X:%08X efl %08X ss:esp %04X:%08X' % (
                        fw[0], fw[2] & 0xFFFF, fw[1], fw[3], fw[5] & 0xFFFF, fw[4]))
                    note('  fault cs base %08X' % (t.lin(fw[2] & 0xFFFF, 0, r) or 0))
                    rss = t.lin(fw[5] & 0xFFFF, 0, r)
                    us = t.read(rss + (fw[4] & 0xFFFF), 32) if rss is not None else b''
                    note('  user stack ' + ' '.join('%04X' % (us[i] | us[i + 1] << 8)
                                                    for i in range(0, len(us) - 1, 2)))
                    r['ss'], r['ssbase'] = fw[5] & 0xFFFF, rss or 0
                    r['sslim'] = 0xFFFF
                    extra = [(fw[0] & ~3) | k for k in range(4)] if fw[0] & ~7 else []
                else:
                    extra = []
                if name.startswith('#FP') and a.dispatch and name[8:] in {
                        nm[8:] for nm, _ in fpdefs if nm[3:7] in a.dispatch.split(',')}:
                    # a dispatcher: a new function index is traced
                    idx = r['ebx'] & 0xFFFF
                    key = (name[8:], idx)
                    if key in seen_idx:
                        mi.cmd('-break-delete ' + num)
                        del bkpt[num]
                        mi.cmd('-exec-step-instruction')
                        mi.wait_stop(30)
                        _, res = mi.cmd('-break-insert -h *0x%x' % pc)
                        tn = re.search(r'number="(\d+)"', res)
                        if tn:
                            bkpt[tn.group(1)] = (name, pc)
                        mi.cmd('-exec-continue')
                        continue
                    seen_idx.add(key)
                    # the function the probe announced last (W32ALL's
                    # "W32ALL fn" lines, [w32all] con=1), if any
                    txt = open(con, encoding='latin1').read()
                    k = txt.rfind('W32ALL fn ')
                    fn = txt[k + 10:txt.find('\n', k)] if k >= 0 else '?'
                    if a.dispatch_quick:
                        # the index and that function, no stepping
                        note('DISPATCHQ %s bx %04X fn %s' % (name[8:], idx, fn))
                        mi.cmd('-break-delete ' + num)
                        del bkpt[num]
                        mi.cmd('-exec-step-instruction')
                        mi.wait_stop(30)
                        _, res = mi.cmd('-break-insert -h *0x%x' % pc)
                        tn = re.search(r'number="(\d+)"', res)
                        if tn:
                            bkpt[tn.group(1)] = (name, pc)
                        mi.cmd('-exec-continue')
                        continue
                    for nb in [n for n, (nm, _) in bkpt.items() if nm.startswith('#FP')]:
                        mi.cmd('-break-delete ' + nb)
                        del bkpt[nb]
                    sk = t.read(sp, 32)
                    calls = trace_calls(r, a.dispatch_steps)
                    note('DISPATCH %s bx %04X fn %s ax %04X cx %04X dx %04X args %s -> %s' % (
                        name[8:], idx, fn, r['eax'] & 0xFFFF, r['ecx'] & 0xFFFF, r['edx'] & 0xFFFF,
                        ' '.join('%04X' % (sk[i] | sk[i + 1] << 8) for i in range(4, len(sk) - 1, 2)),
                        ' '.join(calls) or '(none)'))
                    for nm, ad in fpdefs:
                        _, res = mi.cmd('-break-insert -h *0x%x' % ad)
                        tn = re.search(r'number="(\d+)"', res)
                        if tn:
                            bkpt[tn.group(1)] = (nm, ad)
                    mi.cmd('-exec-continue')
                    continue
                if name.startswith('#FP'):
                    fphits[name] = fphits.get(name, 0) + 1
                    sk = t.read(sp, 48)
                    note('  regs eax %08X ebx %08X ecx %08X edx %08X esi %08X edi %08X ebp %08X esp %08X ds %04X es %04X fs %04X ss %04X' % (
                        r['eax'], r['ebx'], r['ecx'], r['edx'], r['esi'], r['edi'], r['ebp'], r['esp'],
                        r.get('ds', 0), r.get('es', 0), r.get('fs', 0), r.get('ss', 0)))
                    note('  stack ' + ' '.join('%08X' % int.from_bytes(sk[i:i + 4], 'little')
                                               for i in range(0, len(sk) - 3, 4)))
                    if fphits[name] >= a.cb_hits:
                        mi.cmd('-break-delete ' + num)
                        del bkpt[num]
                        mi.cmd('-exec-continue')
                        continue
                elif '#' in name:     # a place in a segment: all registers
                    note('  regs eax %08X ebx %08X ecx %08X edx %08X esi %08X edi %08X ebp %08X' % tuple(
                        r[k] for k in ('eax', 'ebx', 'ecx', 'edx', 'esi', 'edi', 'ebp')))
                    note('  segs ' + ' '.join('%s %04X(%08X,%X)' % (
                        k, r.get(k, 0), r.get(k + 'base', 0), r.get(k + 'lim', 0))
                        for k in ('cs', 'ds', 'es', 'fs', 'gs', 'ss')))
                    note('  stack ' + ' '.join('%04X' % x for x in w))
                    want = [int(x, 16) for x in filter(None, a.find.split(','))] + extra
                    for sg in ('ds', 'es', 'ss'):
                        if not want or not r.get(sg):
                            continue
                        mem = t.read(r[sg + 'base'], min(r[sg + 'lim'] + 1, 0x10000))
                        for o in range(0, len(mem) - 1):
                            v = mem[o] | mem[o + 1] << 8
                            if v in want:
                                note('  find %s:%04X = %04X  [%s]' % (
                                    sg, o, v, mem[max(0, o - 8):o + 10].hex(' ')))
                sname = a.step.rsplit(':', 1)[0] if a.step else None
                if sname and (name == sname or (sname == '#LIN' and name.startswith('#LIN'))):
                    for nb in [n for n, (nm, _) in bkpt.items() if nm.startswith('#LIN') or n == num]:
                        mi.cmd('-break-delete ' + nb)
                        del bkpt[nb]
                    a.step = None
                    home = r.get('cs', 0)
                    prev = r
                    note('  regs eax %08X ebx %08X ecx %08X edx %08X esi %08X edi %08X ebp %08X ds %04X es %04X' % tuple(
                        [r[k] for k in ('eax', 'ebx', 'ecx', 'edx', 'esi', 'edi', 'ebp')] + [r.get('ds', 0), r.get('es', 0)]))
                    for i in range(nsteps):
                        mi.cmd('-exec-step-instruction')
                        if not mi.wait_stop(30):
                            break
                        q = t.regs()
                        if q.get('cs32') and (q.get('cs', 0) & 3):
                            # into 32-bit code: where, the registers, the
                            # stack (values), and the step ends
                            sk = t.read((q['ssbase'] + q['esp']) & 0xFFFFFFFF, 64)
                            note('ENTER32 %04X:%08X (lin %08X) eax %08X ebx %08X ecx %08X edx %08X esi %08X edi %08X ebp %08X esp %08X ds %04X es %04X fs %04X gs %04X ss %04X' % (
                                q['cs'], q['eip'], q['csbase'] + q['eip'], q['eax'], q['ebx'], q['ecx'], q['edx'],
                                q['esi'], q['edi'], q['ebp'], q['esp'], q.get('ds', 0), q.get('es', 0),
                                q.get('fs', 0), q.get('gs', 0), q.get('ss', 0)))
                            note('  stack32 ' + ' '.join('%08X' % int.from_bytes(sk[i:i + 4], 'little')
                                                        for i in range(0, len(sk) - 3, 4)))
                            if a.dump_es:
                                de = t.desc(q.get('es', 0), q)
                                lo, hi = (int(x, 16) for x in a.dump_es.split('-'))
                                mem = t.read(de[0] + lo, hi - lo) if de else b''
                                for o in range(0, len(mem), 16):
                                    note('  es+%04X %s' % (lo + o, ' '.join(
                                        '%04X' % (mem[i] | mem[i + 1] << 8) for i in range(o, min(o + 16, len(mem) - 1), 2))))
                            if a.watch_es:
                                # watches on ES's first bytes (the 16-bit
                                # side's DGROUP), dword by dword: what the
                                # 32-bit side reads and writes there
                                de = t.desc(q.get('es', 0), q)
                                if de:
                                    for o in range(a.watch_es_from, min(a.watch_es, de[1] + 1), 4):
                                        _, res = mi.cmd('-break-watch -a "*(int *)0x%x"' % (de[0] + o))
                                        n_ = re.search(r'number="(\d+)"', res)
                                        if n_:
                                            watches[n_.group(1)] = ['es+%04X' % o, de[0] + o, 0]
                                    note('WATCHES on %04X:%04X-%04X' % (q.get('es', 0), a.watch_es_from, a.watch_es - 1))
                            if a.callbacks:
                                # far pointers in ES (the 16-bit side's
                                # data) to 16-bit ring-3 code loaded late:
                                # a breakpoint at each target
                                de = t.desc(q.get('es', 0), q)
                                mem = t.read(de[0], min(de[1] + 1, 0x10000)) if de else b''
                                codes = {}
                                n_fp = 0
                                for o in range(0, len(mem) - 3, 2):
                                    off = mem[o] | mem[o + 1] << 8
                                    sel = mem[o + 2] | mem[o + 3] << 8
                                    if sel < a.over_below or (sel & 3) != 3 or not (sel & 4):
                                        continue
                                    if sel not in codes:
                                        dd = t.desc(sel, q)
                                        codes[sel] = dd if dd and (dd[2] & 0x98) == 0x98 and not dd[3] else None
                                    dd = codes[sel]
                                    if not dd or off > dd[1]:
                                        continue
                                    name = '#FP%04X=%04X:%04X' % (o, sel, off)
                                    procs[name] = dd[0] + off
                                    _, res = mi.cmd('-break-insert -h *0x%x' % (dd[0] + off))
                                    tn = re.search(r'number="(\d+)"', res)
                                    if tn:
                                        bkpt[tn.group(1)] = (name, dd[0] + off)
                                        fpdefs.append((name, dd[0] + off))
                                        n_fp += 1
                                note('CALLBACKS %d far pointers into 16-bit code in %04X (%d bytes); code segments %s' % (
                                    n_fp, q.get('es', 0), len(mem),
                                    ' '.join('%04X' % c for c, v in sorted(codes.items()) if v)))
                            break
                        pc_ = prev.get('cs', 0)
                        if q.get('cs', 0) != pc_ and (q.get('cs', 0) & 3) and \
                                (q.get('cs', 0) < a.over_below or not a.over_below and q.get('cs', 0) != home):
                            # a far call (or INT) out of the segment into
                            # code loaded at boot: over it, to the return
                            # address on the stack
                            sk = t.read(q['ssbase'] + (q['esp'] & 0xFFFF), 4)
                            if len(sk) == 4 and (sk[2] | sk[3] << 8) == pc_:
                                ret = prev['csbase'] + (sk[0] | sk[1] << 8)
                                note('STEP %04X:%04X (a call, over it)' % (q['cs'], q['eip'] & 0xFFFF))
                                _, res = mi.cmd('-break-insert -h *0x%x' % ret)
                                tn = re.search(r'number="(\d+)"', res)
                                mi.cmd('-exec-continue')
                                mi.wait_stop(120)
                                if tn:
                                    mi.cmd('-break-delete ' + tn.group(1))
                                q = t.regs()
                        note('STEP %04X:%04X ax %04X bx %04X cx %04X dx %04X si %04X di %04X bp %04X sp %04X ds %04X es %04X ss %04X' % (
                            q.get('cs', 0), q['eip'] & 0xFFFF, q['eax'] & 0xFFFF, q['ebx'] & 0xFFFF,
                            q['ecx'] & 0xFFFF, q['edx'] & 0xFFFF, q['esi'] & 0xFFFF, q['edi'] & 0xFFFF,
                            q['ebp'] & 0xFFFF, q['esp'] & 0xFFFF, q.get('ds', 0), q.get('es', 0), q.get('ss', 0)))
                        if (q.get('cs', 0) & 3) == 0:
                            if not a.over_below:
                                break
                            # ring 0 (a fault or a trapped instruction):
                            # run until the code goes on in the same
                            # segment, at any of the 15 bytes after the
                            # trapping one
                            fr = t.read(q['esp'], 12)
                            fw = [int.from_bytes(fr[i:i + 4], 'little') for i in range(0, 12, 4)]
                            eip0 = fw[0] if (fw[1] & 0xFFFF) == pc_ else fw[1]
                            nums = []
                            for d in range(1, 16):
                                _, res = mi.cmd('-break-insert -h *0x%x' % (prev['csbase'] + eip0 + d))
                                tn = re.search(r'number="(\d+)"', res)
                                if tn:
                                    nums.append(tn.group(1))
                            mi.cmd('-exec-continue')
                            mi.wait_stop(120)
                            for tn in nums:
                                mi.cmd('-break-delete ' + tn)
                            q = t.regs()
                            note('STEP %04X:%04X (back from ring 0)' % (q.get('cs', 0), q['eip'] & 0xFFFF))
                        prev = q
                    mi.cmd('-exec-continue')
                    continue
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
                    _, res = mi.cmd('-break-insert -h %s*0x%x' % (
                        ('-c "%s" ' % conds[pc]) if pc in conds else '', pc))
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
                if wn in watches and a.watch_es and not r.get('cs32'):
                    pass                # (only the 32-bit side's accesses)
                elif wn in watches:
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
        # where it is at the end, and what the screen shows
        mi.cmd('-exec-interrupt')
        if mi.wait_stop(10):
            r = t.regs()
            note('END at %04X:%08X (lin %08X) ss:esp %04X:%08X' % (
                r.get('cs', 0), r['eip'], r.get('csbase', 0) + r['eip'],
                r.get('ss', 0), r['esp']))
            mi.cmd('-interpreter-exec console "monitor screendump %s"'
                   % os.path.join(a.out, 'end.ppm'))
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
