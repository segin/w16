#!/usr/bin/env python3
"""cpucheck - 386 instructions in w16's code that must run on an 80286.

Standard mode runs on an 80286 (KRNL286, DOSX, and everything they load:
USER, GDI, the drivers, WIN87EM, the DLLs, the programs). An instruction
an 80286 does not have raises the invalid-opcode exception there
(exception 6; DOSBox-X cputype=286 does the same). NASM takes the 386's
near conditional jump (0F 8x) by itself under "cpu 386", or with no cpu
directive at all, once the target is more than 127 bytes away (under
"cpu 286" it makes a short jump around a near JMP): that is how WIN87EM's
__fpMath faulted on an 80286 at its first call (2026-11-28).

A binary's code is followed from its entry points, as the processor runs
it (a recursive descent, so that the data a code segment carries, string
literals, tables, bitmaps, is not taken for instructions): an NE file's
entry table, its start address, the targets of its far CALLs and JMPs
within itself (relocations), and every symbol of its WLINK map in a code
segment (-m DIR: the newest map under DIR whose "Executable Image" is the
file); its MS-DOS stub, an MZ file's load module and a flat file (.COM,
nasm -f bin) from their start addresses only (their code entered through
far jumps to selectors and interrupt vectors is not reached: the NASM
check below covers their sources). Direct jumps and calls are followed,
and the targets of a "JMP CS:[table+reg]" jump table.

Flagged is every instruction an 80286 with an 80287 does not have:
  - the operand-size, address-size, FS and GS prefixes (66h 67h 64h 65h);
  - two-byte opcodes (0Fh xx) other than the 286's 0F 00-03, 05 and 06
    (SLDT..VERW, SGDT..LMSW but INVLPG's 0F 01 /7, LAR, LSL, LOADALL,
    CLTS): the near Jcc, SETcc, MOVZX/MOVSX, BT*, BSF/BSR, SHLD/SHRD,
    IMUL r,r/m, LFS/LGS/LSS, PUSH/POP FS/GS, MOV CRn/DRn and later ones;
  - MOV to or from the segment registers 4-7 (FS, GS);
  - the 387's own instructions: FPREM1, FSINCOS, FSIN, FCOS, FUCOM(P)(P).
A NASM source given (FILE.asm) must set "cpu 286" (or 186, 8086) before
its first instruction.

Files named with -8 (a file name, any case; repeatable) must run on an
8086 or 8088 as well: WIN.COM (WIN.CNF), which says on an 8086 that
Windows cannot run there, as Windows 3.1's does. In them every 80186 and
80286 instruction is flagged too: PUSHA, POPA, BOUND, ARPL, PUSH
immediate, IMUL immediate, INS, OUTS, shifts and rotates by an immediate
count (C0h, C1h), ENTER, LEAVE and every 0Fh opcode (POP CS on an 8086);
their NASM source must say "cpu 8086".

Code that runs on a 386 only (behind a processor check) is listed in the
allow file (default tools/cpucheck.allow), one rule per line:
    FILE  WHERE  WHAT  reason...
FILE is a file name (no directory, any case). WHERE is "*", "sym:NAME[,
NAME...]" (code after map symbol NAME, before the next symbol),
"seg:N:START-END" (NE segment N, hex offsets, END exclusive) or
"file:START-END" (the load module of an MZ file, or a flat file). WHAT
is "*" or a comma-separated list of instructions, each its bytes in hex,
or O32: any instruction whose only fault is the 66h prefix (32-bit
registers). For a NASM source, any rule naming it lets it go. A rule for
a file that is checked but matches nothing is reported too (what it
named is gone).

usage: cpucheck.py [-a ALLOW] [-m MAPDIR] [-8 NAME]... [-v] FILE...
  -v   also list each part's entry points and the bytes reached
exit status 1 when anything not allowed is flagged
"""
import os
import re
import struct
import sys

PREFIX = {0x26, 0x2E, 0x36, 0x3E, 0xF0, 0xF2, 0xF3, 0x64, 0x65, 0x66, 0x67}
OK0F = {0x00, 0x02, 0x03, 0x05, 0x06}

# one-byte opcodes: (has ModR/M, immediate: 0, 1 byte, 'v' word/dword,
# 'w' word, 'p' far pointer, 'm' moffs, 'e' ENTER's 3 bytes)
OP1 = {}
for _b in range(0x40):
    if _b & 7 < 4:
        OP1[_b] = (1, 0)
    elif _b & 7 == 4:
        OP1[_b] = (0, 1)
    elif _b & 7 == 5:
        OP1[_b] = (0, "v")
    else:
        OP1[_b] = (0, 0)
for _b in range(0x40, 0x62):
    OP1[_b] = (0, 0)
OP1.update({0x62: (1, 0), 0x63: (1, 0), 0x68: (0, "v"), 0x69: (1, "v"),
            0x6A: (0, 1), 0x6B: (1, 1), 0x6C: (0, 0), 0x6D: (0, 0),
            0x6E: (0, 0), 0x6F: (0, 0)})
for _b in range(0x70, 0x80):
    OP1[_b] = (0, 1)
OP1.update({0x80: (1, 1), 0x81: (1, "v"), 0x82: (1, 1), 0x83: (1, 1)})
for _b in range(0x84, 0x90):
    OP1[_b] = (1, 0)
for _b in range(0x90, 0xA0):
    OP1[_b] = (0, 0)
OP1[0x9A] = (0, "p")
for _b in range(0xA0, 0xA4):
    OP1[_b] = (0, "m")
for _b in range(0xA4, 0xB0):
    OP1[_b] = (0, 0)
OP1[0xA8], OP1[0xA9] = (0, 1), (0, "v")
for _b in range(0xB0, 0xB8):
    OP1[_b] = (0, 1)
for _b in range(0xB8, 0xC0):
    OP1[_b] = (0, "v")
OP1.update({0xC0: (1, 1), 0xC1: (1, 1), 0xC2: (0, "w"), 0xC3: (0, 0),
            0xC4: (1, 0), 0xC5: (1, 0), 0xC6: (1, 1), 0xC7: (1, "v"),
            0xC8: (0, "e"), 0xC9: (0, 0), 0xCA: (0, "w"), 0xCB: (0, 0),
            0xCC: (0, 0), 0xCD: (0, 1), 0xCE: (0, 0), 0xCF: (0, 0)})
for _b in range(0xD0, 0xD4):
    OP1[_b] = (1, 0)
OP1.update({0xD4: (0, 1), 0xD5: (0, 1), 0xD6: (0, 0), 0xD7: (0, 0)})
for _b in range(0xD8, 0xE0):
    OP1[_b] = (1, 0)
for _b in range(0xE0, 0xE8):
    OP1[_b] = (0, 1)
OP1.update({0xE8: (0, "v"), 0xE9: (0, "v"), 0xEA: (0, "p"), 0xEB: (0, 1)})
for _b in range(0xEC, 0xF6):
    OP1[_b] = (0, 0)
OP1.update({0xF6: (1, "f6"), 0xF7: (1, "f7")})
for _b in range(0xF8, 0xFE):
    OP1[_b] = (0, 0)
OP1.update({0xFE: (1, 0), 0xFF: (1, 0)})


def op0f(b):
    """two-byte opcode 0F b: (has ModR/M, immediate) or None (unknown)"""
    if b in (0x00, 0x01, 0x02, 0x03) or 0x20 <= b <= 0x26 or 0x40 <= b <= 0x4F \
            or 0x90 <= b <= 0x9F or b in (0xA3, 0xA5, 0xAB, 0xAD, 0xAF, 0xB0, 0xB1,
                                          0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xBB,
                                          0xBC, 0xBD, 0xBE, 0xBF, 0xC0, 0xC1):
        return (1, 0)
    if b in (0xA4, 0xAC, 0xBA):
        return (1, 1)
    if 0x80 <= b <= 0x8F:
        return (0, "v")
    if b in (0x05, 0x06, 0x07, 0x08, 0x09, 0x0B, 0x30, 0x31, 0x32, 0xA0, 0xA1,
             0xA2, 0xA8, 0xA9, 0xAA) or 0xC8 <= b <= 0xCF:
        return (0, 0)
    return None


def decode(d, i):
    """the instruction at d[i]: (length, prefix bytes, opcode, modrm) or None"""
    n = len(d)
    j = i
    osz = asz = False
    while j < n and d[j] in PREFIX:
        osz |= d[j] == 0x66
        asz |= d[j] == 0x67
        j += 1
        if j - i > 6:
            return None
    if j >= n:
        return None
    op = d[j]
    j += 1
    if op == 0x0F:
        if j >= n:
            return None
        ent = op0f(d[j])
        if ent is None:
            return None
        op = 0x0F00 | d[j]
        j += 1
    else:
        ent = OP1[op]
    has_m, imm = ent
    modrm = None
    if has_m:
        if j >= n:
            return None
        modrm = d[j]
        j += 1
        mod, rm = modrm >> 6, modrm & 7
        if mod != 3:
            if asz:
                if rm == 4:
                    if j >= n:
                        return None
                    sib = d[j]
                    j += 1
                    if mod == 0 and sib & 7 == 5:
                        j += 4
                if mod == 0 and rm == 5:
                    j += 4
                j += {0: 0, 1: 1, 2: 4}[mod]
            else:
                if mod == 0 and rm == 6:
                    j += 2
                j += {0: 0, 1: 1, 2: 2}[mod]
    v = 4 if osz else 2
    if imm == 1:
        j += 1
    elif imm == "v":
        j += v
    elif imm == "w":
        j += 2
    elif imm == "p":
        j += v + 2
    elif imm == "m":
        j += 4 if asz else 2
    elif imm == "e":
        j += 3
    elif imm in ("f6", "f7") and (modrm >> 3) & 7 in (0, 1):
        j += 1 if imm == "f6" else v
    if j > n:
        return None
    return j - i, d[i:j], op, modrm


def why286(d, i, ln, op, modrm):
    """the reason an 80286 (with an 80287) cannot run it, or None"""
    k = i
    while d[k] in PREFIX:
        if d[k] in (0x64, 0x65, 0x66, 0x67):
            return "prefix %02X" % d[k]
        k += 1
    if op >= 0x0F00:
        b = op & 0xFF
        if b == 0x01:
            return "0F 01 /7" if (modrm >> 3) & 7 == 7 else None
        return None if b in OK0F else "0F %02X" % b
    if op in (0x8C, 0x8E) and (modrm >> 3) & 7 >= 4:
        return "MOV Sreg %d" % ((modrm >> 3) & 7)
    if op == 0xD9 and modrm in (0xF5, 0xFB, 0xFE, 0xFF):
        return "387 D9 %02X" % modrm
    if op == 0xDD and 0xE0 <= modrm <= 0xEF:
        return "387 FUCOM"
    if op == 0xDA and modrm == 0xE9:
        return "387 FUCOMPP"
    return None


def why86(d, i, ln, op, modrm):
    """the reason an 8086 cannot run it, or None"""
    r = why286(d, i, ln, op, modrm)
    if r:
        return r
    if op >= 0x0F00:
        return "0F %02X (80286)" % (op & 0xFF)
    if 0x60 <= op <= 0x6F or op in (0xC0, 0xC1, 0xC8, 0xC9):
        return "%02X (80186)" % op
    return None


def rel(d, i, ln, size):
    """a relative branch's target"""
    if size == 1:
        r = struct.unpack_from("<b", d, i + ln - 1)[0]
    elif size == 2:
        r = struct.unpack_from("<h", d, i + ln - 2)[0]
    else:
        r = struct.unpack_from("<i", d, i + ln - 4)[0]
    return (i + ln + r) & (0xFFFF if size != 4 else 0xFFFFFFFF)


def walk(d, seeds, why=why286):
    """follow the code from seeds: {offset: (length, reason or None)}"""
    seen = {}
    covered = set()
    todo = [s for s in seeds if 0 <= s < len(d)]
    tables = []
    while todo or tables:
        if not todo:
            # jump tables, once everything else is known: a table runs until
            # it reaches code, or a word that is no offset in the segment or
            # points into an instruction
            for t in tables:
                k = t
                while k + 2 <= len(d) and k not in covered and k - t < 512:
                    tgt = struct.unpack_from("<H", d, k)[0]
                    if tgt >= len(d) or (tgt in covered and tgt not in seen) \
                            or t <= tgt < k + 2:
                        break
                    todo.append(tgt)
                    k += 2
            tables = []
            continue
        i = todo.pop()
        prev = None
        while 0 <= i < len(d) and i not in seen:
            r = decode(d, i)
            if r is None:
                seen[i] = (1, None)
                break
            ln, _, op, modrm = r
            seen[i] = (ln, why(d, i, ln, op, modrm))
            covered.update(range(i, i + ln))
            osz = 0x66 in d[i:i + ln - 1]
            nxt = i + ln
            if 0x70 <= op <= 0x7F or 0xE0 <= op <= 0xE3:
                todo.append(rel(d, i, ln, 1))
            elif 0x0F80 <= op <= 0x0F8F:
                todo.append(rel(d, i, ln, 4 if osz else 2))
            elif op == 0xEB:
                todo.append(rel(d, i, ln, 1))
                break
            elif op == 0xE9:
                todo.append(rel(d, i, ln, 4 if osz else 2))
                break
            elif op == 0xE8:
                todo.append(rel(d, i, ln, 4 if osz else 2))
            elif op in (0xC2, 0xC3, 0xCA, 0xCB, 0xCF, 0xEA):
                break
            elif op == 0xFF and (modrm >> 3) & 7 in (4, 5):
                # JMP CS:[disp16+reg]: a jump table in this segment
                if 0x2E in d[i:i + ln - 2] and modrm >> 6 == 2 and (modrm >> 3) & 7 == 4:
                    tables.append(struct.unpack_from("<H", d, i + ln - 2)[0])
                break
            elif op == 0xCD and (d[i + 1] == 0x20 or (d[i + 1] == 0x21 and prev and
                                 (prev[:2] == b"\xB4\x4C" or
                                  (prev[:1] == b"\xB8" and prev[2:3] == b"\x4C")))):
                break                   # back to DOS
            prev = d[i:i + ln]
            i = nxt
    return seen


def mz_parts(d):
    """an MZ file: (load module start, load module, start IP offset)"""
    cblp, cp = struct.unpack_from("<HH", d, 2)
    hdr = struct.unpack_from("<H", d, 8)[0] * 16
    ip, cs = struct.unpack_from("<HH", d, 0x14)
    size = cp * 512 - (512 - cblp if cblp else 0)
    return hdr, d[hdr:min(size, len(d))], (cs * 16 + ip) & 0xFFFFF


def ne_entries(d, ne):
    """the entry table: [(segment, offset)]"""
    off, ln = struct.unpack_from("<HH", d, ne + 4)
    p, end = ne + off, ne + off + ln
    out = []
    while p < end:
        cnt, typ = d[p], d[p + 1] if p + 1 < len(d) else 0
        p += 2
        if cnt == 0:
            break
        if typ == 0:
            continue
        for _ in range(cnt):
            if typ == 0xFF:
                seg, o = d[p + 3], struct.unpack_from("<H", d, p + 4)[0]
                p += 6
            else:
                seg, o = typ, struct.unpack_from("<H", d, p + 1)[0]
                p += 3
            out.append((seg, o))
    return out


def ne_segments(d, ne):
    """[(number, file offset, length, flags)]"""
    nseg, = struct.unpack_from("<H", d, ne + 0x1C)
    segtab, = struct.unpack_from("<H", d, ne + 0x22)
    shift, = struct.unpack_from("<H", d, ne + 0x32)
    out = []
    for s in range(nseg):
        sec, ln, fl, _ = struct.unpack_from("<HHHH", d, ne + segtab + 8 * s)
        if sec == 0:
            ln = 0
        elif ln == 0:
            ln = 0x10000
        out.append((s + 1, sec << shift, ln, fl))
    return out


def ne_reloc_targets(d, segs, entries):
    """internal references made by far CALLs and JMPs (9Ah, EAh): [(segment,
    offset)] (other far pointers to a code segment may point at data there:
    string literals, tables)"""
    out = []
    for _, off, ln, fl in segs:
        if not fl & 0x100 or not ln:
            continue
        p = off + ln
        cnt, = struct.unpack_from("<H", d, p)
        p += 2
        for _ in range(cnt):
            st, flags, src, a, _, b = struct.unpack_from("<BBHBBH", d, p)
            p += 8
            if flags & 3 != 0 or st != 3:
                continue
            if a == 0xFF:
                if not 1 <= b <= len(entries):
                    continue
                tgt = entries[b - 1]
            else:
                tgt = (a, b)
            # the sources: a chain through the segment's bytes unless additive
            n = 0
            while src < ln and n < 4096:
                if src >= 1 and d[off + src - 1] in (0x9A, 0xEA):
                    out.append(tgt)
                    break
                if flags & 4:
                    break
                src = struct.unpack_from("<H", d, off + src)[0]
                n += 1
    return out


MAPS = None


def find_map(mapdir, path):
    """the newest WLINK map under mapdir naming path as its image"""
    global MAPS
    if MAPS is None:
        MAPS = {}
        for top, _, files in os.walk(mapdir):
            for f in files:
                if not f.endswith(".map"):
                    continue
                p = os.path.join(top, f)
                try:
                    with open(p, encoding="latin-1") as fh:
                        head = fh.read(600)
                except OSError:
                    continue
                m = re.search(r"Executable Image:\s+(\S+)", head)
                if m:
                    k = os.path.basename(m.group(1)).upper()
                    if k not in MAPS or os.path.getmtime(p) > os.path.getmtime(MAPS[k]):
                        MAPS[k] = p
    return MAPS.get(os.path.basename(path).upper())


def read_map(path):
    """WLINK map: {segment: [(offset, name)] sorted}"""
    syms = {}
    for line in open(path, encoding="latin-1"):
        m = re.match(r"^([0-9a-fA-F]{4}):([0-9a-fA-F]{4,8})[*+ ]+(\S+)\s*$", line)
        if m:
            syms.setdefault(int(m.group(1), 16), []).append((int(m.group(2), 16), m.group(3)))
    for v in syms.values():
        v.sort()
    return syms


def sym_at(syms, seg, off):
    best = None
    for o, n in syms.get(seg, []):
        if o > off:
            break
        best = (o, n)
    return best


def units(path, mapdir, verbose):
    """(where, base, bytes, seeds, syms-of-segment or None) for each code part"""
    d = open(path, "rb").read()
    if d[:2] != b"MZ":
        return [("file", 0, d, [0], None)]
    ne = struct.unpack_from("<I", d, 0x3C)[0] if len(d) >= 0x40 else 0
    hdr, mod, start = mz_parts(d)
    isne = ne and struct.unpack_from("<H", d, 0x18)[0] >= 0x40 and d[ne:ne + 2] == b"NE"
    out = [("stub" if isne else "file", 0, mod, [start], None)]
    if not isne:
        return out
    segs = ne_segments(d, ne)
    entries = ne_entries(d, ne)
    seeds = {}
    for s, o in entries + ne_reloc_targets(d, segs, entries):
        seeds.setdefault(s, set()).add(o)
    ip, cs = struct.unpack_from("<HH", d, ne + 0x14)
    if cs:
        seeds.setdefault(cs, set()).add(ip)
    mp = find_map(mapdir, path) if mapdir else None
    syms = read_map(mp) if mp else {}
    if verbose:
        print("%s: map %s" % (os.path.basename(path), mp))
    for s, off, ln, fl in segs:
        if fl & 1 or not ln:            # a data segment, or nothing in the file
            continue
        sd = seeds.get(s, set()) | {o for o, _ in syms.get(s, [])}
        # "__GP", an export of KERNEL, GDI and USER, is a table, not code
        sd -= {o for o, n in syms.get(s, []) if n == "__GP"}
        out.append(("%d" % s, 0, d[off:off + ln], sorted(sd), syms))
    return out


def load_allow(path):
    """[(FILE, WHERE, WHAT, line number)]"""
    rules = []
    if not path or not os.path.exists(path):
        return rules
    for n, line in enumerate(open(path, encoding="utf-8"), 1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        f = line.split(None, 3)
        if len(f) >= 3:
            rules.append((f[0].upper(), f[1], f[2].upper(), n))
    return rules


def where_ok(w, where, off, syms):
    if w == "*":
        return True
    if w.startswith("sym:"):
        if not syms or not where.isdigit():
            return False
        s = sym_at(syms, int(where), off)
        return bool(s) and s[1] in w[4:].split(",")
    m = re.match(r"^seg:(\d+):([0-9a-fA-F]+)-([0-9a-fA-F]+)$", w)
    if m:
        return m.group(1) == where and int(m.group(2), 16) <= off < int(m.group(3), 16)
    m = re.match(r"^file:([0-9a-fA-F]+)-([0-9a-fA-F]+)$", w)
    return bool(m) and where == "file" and int(m.group(1), 16) <= off < int(m.group(2), 16)


def allowed(rules, name, where, off, syms, insn, why, used):
    for k, (fn, w, what, _) in enumerate(rules):
        if fn != name.upper() or not where_ok(w, where, off, syms):
            continue
        items = what.split(",")
        if "*" in items or insn.hex().upper() in items or \
                ("O32" in items and why == "prefix 66"):
            used.add(k)
            return True
    return False


def check_asm(path, rules, used, levels=("8086", "186", "286")):
    """a NASM source: its first cpu directive must come before its first
    instruction and name an 80286 or earlier (one of levels); [(line,
    text)] otherwise"""
    name = os.path.basename(path)
    for n, line in enumerate(open(path, encoding="latin-1"), 1):
        t = line.split(";", 1)[0].strip()
        m = re.match(r"^(?:\[\s*)?cpu\s+(\S+)", t, re.I)
        if m:
            lvl = m.group(1).rstrip("]").lower()
            if lvl in levels:
                return []
            break
        if t and not re.match(r"^(%|\[|bits\b|section\b|segment\b|group\b|global\b|"
                              r"extern\b|default\b|absolute\b|struc\b|endstruc\b|"
                              r"istruc\b|iend\b|org\b|align\b|alignb\b|use16\b|"
                              r"\w+\s+equ\b|\w+:?\s*$)", t, re.I):
            m = None
            break
    for k, (fn, w, what, _) in enumerate(rules):
        if fn == name.upper():
            used.add(k)
            return []
    if levels == ("8086",):
        return [(n, "no 'cpu 8086' before its code: it must run on an 8086")]
    return [(n, "no 'cpu 286' (or lower) before its code: NASM then takes"
                " every 386 instruction, and its near Jcc for a far target")]


def main(argv):
    allow = os.path.join(os.path.dirname(os.path.abspath(__file__)), "cpucheck.allow")
    mapdir = None
    verbose = False
    only86 = set()
    while argv and argv[0].startswith("-"):
        if argv[0] == "-a":
            allow, argv = argv[1], argv[2:]
        elif argv[0] == "-m":
            mapdir, argv = argv[1], argv[2:]
        elif argv[0] == "-v":
            verbose, argv = True, argv[1:]
        elif argv[0] == "-8":
            only86.add(argv[1].upper())
            argv = argv[2:]
        else:
            print(__doc__)
            return 2
    if not argv:
        print(__doc__)
        return 2
    rules = load_allow(allow)
    names = {os.path.basename(p).upper() for p in argv}
    used = set()
    bad = 0
    total = 0
    nasm = 0
    for path in argv:
        name = os.path.basename(path)
        if path.lower().endswith(".asm"):
            nasm += 1
            lv = ("8086",) if name.upper() in only86 else ("8086", "186", "286")
            for n, msg in check_asm(path, rules, used, lv):
                print("%s:%d: %s" % (path, n, msg))
                bad += 1
            continue
        for where, base, data, seeds, syms in units(path, mapdir, verbose):
            seen = walk(data, seeds, why86 if name.upper() in only86 else why286)
            nb = sum(ln for ln, _ in seen.values())
            total += nb
            if verbose:
                print("%s %s: %d entry points, %d of %d bytes reached"
                      % (name, where, len(seeds), nb, len(data)))
            for off in sorted(seen):
                ln, why = seen[off]
                insn = data[off:off + ln]
                if not why or allowed(rules, name, where, base + off, syms, insn, why, used):
                    continue
                s = sym_at(syms, int(where), off) if syms and where.isdigit() else None
                at = " (%s+%X)" % (s[1], off - s[0]) if s else ""
                loc = "seg %s:%04X" % (where, off) if where.isdigit() else "%s:%04X" % (where, base + off)
                print("%s: %s%s: %s [%s]" % (name, loc, at, insn.hex().upper(), why))
                bad += 1
    for k, (fn, w, what, n) in enumerate(rules):
        if fn in names and k not in used:
            print("cpucheck: allow line %d (%s %s %s) matches nothing" % (n, fn, w, what))
            bad += 1
    print("cpucheck: %d binaries (%d bytes of code followed), %d NASM sources: %d problem(s)"
          % (len(argv) - nasm, total, nasm, bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
