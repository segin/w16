/**
 * @file smbcli.c
 * @brief SMBCLI.EXE, a test program: DOS and Windows calls on network
 * drives and UNC names, by a script, their results logged, to compare
 * redirectors (Microsoft's VREDIR.386 and w16's; tests/smb/clirun.sh).
 *
 * Reads C:\SMBCLI.TXT (tests/scripts/smbcli), one call a line, numbers in
 * hexadecimal, H a digit that names an open file; writes C:\SMBCLI.LOG,
 * each line with the result: ok or DOS's extended error (code/class), and
 * what came back. At the end Windows ends (unless "stay" was read).
 *
 *   use X: \\SRV\SHARE [PW]   INT 21h 5F03h     unuse X:            5F04h
 *   list                      5F02h, all        dpath PATH          60h
 *   wadd PATH PW X:, wcan X: FORCE, wget X:     WNet*Connection
 *   creat H PATH ATTR, new H PATH ATTR, open H PATH MODE, ext H PATH MODE ACTION ATTR
 *   read H N, write H N SEED, cut H, seek H HOW OFF, close H, commit H
 *   lock H OFF N, unlock H OFF N, ftime H, sftime H DATE TIME, ioctl H, ioctld X
 *   attr PATH, chattr PATH A, del PATH, ren A B, md, rd, cd PATH, pwd X
 *   dir PATTERN ATTR, count PATTERN ATTR, space X
 *   fill PATH TOTAL CHUNK SEED, sum PATH CHUNK  (a whole file; sum: size and sum)
 *   net AX BX CX [S1 [S2]]    INT 21h (2Fh for 11xx, 2Ah for 0 and 3xx) in real mode: DS:SI = S1, ES:DI = DS:DX = a buffer
 *                             (S2 copied to it) of CX bytes, shown; <x>: a far address into it
 *   nse \\SRV LEVEL SIZE      NETAPI.DLL's NetShareEnum; nsv NetServerEnum, nv2 NetServerEnum2 (TYPE, DOMAIN),
 *   nsi NetServerGetInfo, nwi NetWkstaGetInfo, tod NetRemoteTOD, npq DosPrintQEnum ("-": this computer)
 *
 *   pinfo H LEVEL, pstate H, pset H STATE, peek H N, ptrans H N SEED OUT, pwait NAME MS,
 *   pcall NAME N SEED OUT MS  named pipes: INT 21h AX=5F32h to 5F38h
 *   mmake NAME SIZE           a mailslot made (INT 21h AX=5F4Dh); minfo (5F4Fh), mread MS (5F50h), mdel (5F4Eh)
 *   mwrite NAME TEXT CLASS    5F52h
 *   msg NAME LENGTH           NETAPI.DLL's NetMessageBufferSend: a text of that length
 *   ncb CMD LANA NAME KIND    INT 5Ch: the result, the length, an adapter status' names (33h)
 *   logon NAME PW             INT 2Fh AX=1181h, as WFWNET.DRV's logon does
 *   rapc SERVER FN PDESC DDESC AUX ARGS   INT 21h AX=5F3Fh: a remote function by descriptors
 *   ctl NAME DX SIZE KIND     INT 21h AX=5F42h: NetServiceControl
 *   regs AX NAME              a function with a level, a size, a name and a buffer in every register order
 *   svc DL NAME STATUS        INT 2Fh AX=1182h: a service told of (DL 0) or changed (1), its status a byte
 *   nsup FN DEVICE [TEXT]     VNETSUP's API: 0 what a device reported, 1 and 2 the words for errors
 *   doscds X, dossft          what the redirector put in MS-DOS's own tables: the drive's current directory
 *                             structure from 43h on, the open files marked as the network's (MS-DOS 4 and up)
 *   int NN AX BX CX DX [S1 [S2]]   any interrupt in real mode, DS:SI = S1, ES:DI = the buffer (S2 there), CX bytes
 *                             of it shown; DX "-": the buffer
 *   hog N, hogok              N blocks of F000h bytes taken and filled; looked at and given back
 *   uinfo NAME LEVEL SIZE     INT 21h AX=5F49h, NetUseGetInfo
 *   dup H H2, dup2 H H2       handles; pm AX BX CX DX [S1]: INT 21h from protected mode, DS:SI = DS:DX = S1 when DX is "-"
 *   fcbs PATTERN, fcbd PATTERN, fcbr A B, fcbo NAME   file control blocks: search, delete, rename, open and read
 *   temp H PATH               INT 21h 5Ah
 *   run COMMAND               WinExec, and waits until a file C:\\DONE is there (20 s)
 *   crit N                    SetErrorMode (1 at the start: no boxes)
 *   sleep MS, say TEXT, time, stay
 */
#include <windows.h>
#include <string.h>

static unsigned r_ax, r_bx, r_cx, r_dx, r_si, r_di, r_ds, r_es, r_fl;
#define FP_SEG(p) HIWORD((DWORD)(p))
extern UINT WINAPI WNetGetError(UINT FAR *);
static HFILE lf;
static char line[512], word_[12][160], *big;
static char FAR *buf;
static unsigned bufseg;
static char script[20000];
static int nw, h[16] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 }, stay;

/** @brief INT 21h with the registers r_*. */
static void int21(void);
#pragma aux int21 = \
    "push ds" "push es" "push bp" \
    "mov ax, r_ax" "mov bx, r_bx" "mov cx, r_cx" "mov dx, r_dx" \
    "mov si, r_si" "mov di, r_di" "mov es, r_es" "mov ds, r_ds" \
    "int 21h" \
    "mov ss:r_ax, ax" "mov ss:r_bx, bx" "mov ss:r_cx, cx" "mov ss:r_dx, dx" \
    "mov ss:r_si, si" "mov ss:r_di, di" "mov ss:r_es, es" "mov ss:r_ds, ds" \
    "pushf" "pop ax" "mov ss:r_fl, ax" \
    "pop bp" "pop es" "pop ds" \
    modify [ax bx cx dx si di];

/** @brief DPMI 0300h: a real-mode interrupt. */
static void real_int(unsigned n, void *regs);
#pragma aux real_int = "push es" "push ds" "pop es" "xor cx, cx" "mov ax, 0300h" "int 31h" "pop es" \
    parm [bx] [di] modify [ax cx dx];

/** @brief A virtual device's protected-mode entry. */
static DWORD vxd_entry(unsigned id);
#pragma aux vxd_entry = "push di" "push es" "xor di, di" "mov es, di" "mov ax, 1684h" "int 2Fh" "mov ax, di" "mov dx, es" \
    "pop es" "pop di" parm [bx] value [dx ax] modify [bx];
/** @brief VNETSUP's function fn with a block. @return AX */
static unsigned vxd_call(DWORD entry, unsigned fn, void *block);
#pragma aux vxd_call = "push es" "push bp" "push dx" "push ax" "mov bp, sp" "push ds" "pop es" "mov ax, cx" \
    "call dword ptr [bp]" "add sp, 4" "pop bp" "pop es" parm [dx ax] [cx] [bx] value [ax] modify [bx cx dx si di];

static struct { long di, si, bp, z, bx, dx, cx, ax; WORD fl, es, ds, fs, gs, ip, cs, sp, ss; } m;

static void out(const char *s) { _lwrite(lf, s, lstrlen(s)); }
static void outf(const char *f, unsigned long a, unsigned long b, unsigned long c)
{
    char t[120];
    wsprintf(t, f, a, b, c);
    out(t);
}

/** @brief A selector for real-mode memory. @param seg its segment @return it */
static UINT lowsel(unsigned seg)
{
    static UINT sel;
    if (!sel) sel = AllocSelector(HIWORD((DWORD)(void FAR *)&sel));
    SetSelectorBase(sel, (DWORD)seg << 4);
    SetSelectorLimit(sel, 0xFFFFul);
    return sel;
}

/** @brief Bytes of one of DOS's tables, far addresses in it named when
 *         they are the NUL device's header (NUL).
 *  @param p the entry @param from the first @param to past the last
 *  @param nul NUL's header, a real-mode address */
static void table(const BYTE FAR *p, int from, int to, DWORD nul)
{
    for (; from < to; from++) {
        if (from + 4 <= to && *(DWORD FAR *)(p + from) == nul) { outf(" %lx=NUL", from, 0, 0); from += 3; }
        else outf(" %lx=%02lx", from, p[from], 0);
    }
    out("\r\n");
}

/** @brief doscds and dossft. @param drive 0 = A:, -1 = the open files */
static void dostables(int drive)
{
    DWORD nul, t;
    unsigned seg, off, n, i, sft = 0x3B, cds = 0x58;     /* (how long an entry is) */
    const BYTE FAR *p;
    if (HIBYTE(HIWORD(GetVersion())) < 4) { sft = 0x35; cds = 0x51; }    /* MS-DOS 3.30 */
    memset(&m, 0, sizeof(m));
    m.ax = 0x5200;
    real_int(0x21, &m);
    seg = m.es; off = (unsigned)m.bx;
    nul = MAKELONG(off + 0x22, seg);
    /* where IFS$HLP$ is */
    for (t = nul; LOWORD(t) != 0xFFFF; t = *(DWORD FAR *)p) {
        p = MAKELP(lowsel(HIWORD(t)), LOWORD(t));
        if (!_fmemcmp(p + 10, "IFS$HLP$", 8)) { outf("IFS$HLP$ at %04lx:%04lx;", HIWORD(t), LOWORD(t), 0);
            out(" data"); table(p, 0x12, 0x4C, nul); break; }
    }
    p = MAKELP(lowsel(seg), off);
    if (drive >= 0) {
        t = *(DWORD FAR *)(p + 0x16);
        p = MAKELP(lowsel(HIWORD(t)), LOWORD(t));
        table(p + drive * cds, 0x43, cds, nul);
        return;
    }
    t = *(DWORD FAR *)(p + 4);
    while (LOWORD(t) != 0xFFFF) {
        p = MAKELP(lowsel(HIWORD(t)), LOWORD(t));
        n = *(WORD FAR *)(p + 4);
        for (i = 0; i < n && i < 255; i++)
            if (*(WORD FAR *)(p + 6 + i * sft) && (p[6 + i * sft + 6] & 0x80)) table(p + 6 + i * sft, 0, sft, nul);
        t = *(DWORD FAR *)p;
    }
}

/** @brief A hexadecimal word of the line. */
static unsigned long num(int i)
{
    unsigned long v = 0;
    char *p = word_[i];
    if (i >= nw)
        return 0;
    for (; *p; p++)
        v = v * 16 + (*p <= '9' ? *p - '0' : (*p | 0x20) - 'a' + 10);
    return v;
}

static void regs0(unsigned ax)
{
    r_ax = ax;
    r_bx = r_cx = r_dx = r_si = r_di = 0;
    r_ds = r_es = FP_SEG((char FAR *)line);
}

/** @brief The call in r_*; logs an error, DOS's extended one. @return 0 or 1 */
static int dos(void)
{
    unsigned ax;
    int21();
    if (!(r_fl & 1))
        return 0;
    ax = r_ax;
    regs0(0x5900);
    int21();
    outf("error %lu/%lu/%lu", r_ax, r_bx >> 8, r_bx & 0xFF);
    if (ax != r_ax)
        outf(" (ax %lu)", ax, 0, 0);
    return 1;
}

/** @brief A call with DS:DX = a name. */
static int named(unsigned ax, int i)
{
    regs0(ax);
    r_dx = (unsigned)word_[i];
    return dos();
}
static void ok(void) { out("ok"); }

static void pattern(char FAR *p, unsigned n, unsigned long off, unsigned seed)
{
    while (n--) {
        *p++ = (char)((unsigned)off * 7 + (unsigned)(off >> 8) + seed);
        off++;
    }
}
static void show(char FAR *p, unsigned n)
{
    unsigned i, s = 0;
    for (i = 0; i < n; i++)
        s += (BYTE)p[i];
    outf(" %lx bytes, sum %04lx", n, s, 0);
    if (n) out(" ");
    for (i = 0; i < n && i < 16; i++)
        outf("%02lx", (BYTE)p[i], 0, 0);
}

/** @brief FindFirst, FindNext to the end. */
static void dir(int list)
{
    static char dta[44];
    unsigned n = 0;
    unsigned long sum = 0;
    char *p;
    regs0(0x1A00);
    r_dx = (unsigned)dta;
    int21();
    regs0(0x4E00);
    r_dx = (unsigned)word_[1];
    r_cx = (unsigned)num(2);
    for (;;) {
        int21();
        if (r_fl & 1)
            break;
        n++;
        for (p = dta + 21; p < dta + 30; p++)
            sum = sum * 3 + (BYTE)*p;
        for (p = dta + 30; *p; p++)
            sum = sum * 3 + (BYTE)*p;
        if (list) {
            out("\r\n    ");
            out(dta + 30);
            outf(" %02lx %08lx %lx", (BYTE)dta[21], *(unsigned long *)(dta + 22), *(unsigned long *)(dta + 26));
        }
        regs0(0x4F00);
    }
    if (list) out("\r\n   ");
    regs0(0x5900);
    int21();
    outf(" %lu found, sum %08lx, then error %lu", n, sum, r_ax);
}

/** @brief Carries out one line. */
static void step(void)
{
    char *c = word_[0];
    int f = nw > 1 ? word_[1][0] - '0' & 15 : 0;
    unsigned long v;
    unsigned n, i;
#define IS(s) (!lstrcmp(c, s))
    if (IS("use")) {
        regs0(0x5F03);
        r_bx = word_[1][1] == ':' ? 4 : 3;
        r_si = (unsigned)word_[1];
        lstrcpy(big, word_[2]);
        lstrcpy(big + lstrlen(big) + 1, nw > 3 ? word_[3] : "");
        r_di = (unsigned)big;
        if (!dos()) ok();
    } else if (IS("unuse")) {
        regs0(0x5F04);
        r_si = (unsigned)word_[1];
        if (!dos()) ok();
    } else if (IS("list")) {
        for (i = 0; i < 40; i++) {
            regs0(0x5F02);
            r_bx = i;
            r_si = (unsigned)word_[2];
            r_di = (unsigned)big;
            if (dos()) break;
            outf("bx %04lx cx %04lx ", r_bx, r_cx, 0);
            out(word_[2]); out(" = "); out(big); out("; ");
        }
    } else if (IS("dpath")) {
        regs0(0x6000);
        r_si = (unsigned)word_[1];
        r_di = (unsigned)big;
        if (!dos()) out(big);
    } else if (IS("wadd")) {
        n = WNetAddConnection(word_[1], word_[2][0] == '-' ? (LPSTR)"" : (LPSTR)word_[2], word_[3]);
        outf("%lu", n, 0, 0);
        if (n) { UINT e = 0; WNetGetError(&e); outf(" net error %lu", e, 0, 0); }
    } else if (IS("wcan")) {
        n = WNetCancelConnection(word_[1], (BOOL)num(2));
        outf("%lu", n, 0, 0);
        if (n) { UINT e = 0; WNetGetError(&e); outf(" net error %lu", e, 0, 0); }
    } else if (IS("wget")) {
        UINT k = 200;
        big[0] = 0;
        n = WNetGetConnection(word_[1], big, &k);
        outf("%lu ", n, 0, 0);
        out(big);
    } else if (IS("creat") || IS("new")) {
        regs0(c[0] == 'c' ? 0x3C00 : 0x5B00);
        r_dx = (unsigned)word_[2];
        r_cx = (unsigned)num(3);
        if (!dos()) { h[f] = r_ax; ok(); }
    } else if (IS("open")) {
        regs0(0x3D00 | (unsigned)num(3));
        r_dx = (unsigned)word_[2];
        if (!dos()) { h[f] = r_ax; ok(); }
    } else if (IS("ext")) {
        regs0(0x6C00);
        r_bx = (unsigned)num(3);
        r_dx = (unsigned)num(4);
        r_cx = (unsigned)num(5);
        r_si = (unsigned)word_[2];
        if (!dos()) { h[f] = r_ax; outf("ok, action %lx", r_cx, 0, 0); }
    } else if (IS("read")) {
        regs0(0x3F00);
        r_bx = h[f];
        r_cx = (unsigned)num(2);
        r_ds = bufseg;
        if (!dos()) { ok(); show(buf, r_ax); }
    } else if (IS("write") || IS("cut")) {
        regs0(0x4000);
        r_bx = h[f];
        r_cx = c[0] == 'c' ? 0 : (unsigned)num(2);
        r_ds = bufseg;
        pattern(buf, r_cx, 0, (unsigned)num(3));
        if (!dos()) outf("ok %lx", r_ax, 0, 0);
    } else if (IS("seek")) {
        regs0(0x4200 | (unsigned)num(2));
        r_bx = h[f];
        v = num(3);
        r_cx = (unsigned)(v >> 16);
        r_dx = (unsigned)v;
        if (!dos()) outf("ok %lx", (unsigned long)r_dx << 16 | r_ax, 0, 0);
    } else if (IS("close") || IS("commit")) {
        regs0(c[1] == 'l' ? 0x3E00 : 0x6800);
        r_bx = h[f];
        if (!dos()) ok();
    } else if (IS("lock") || IS("unlock")) {
        regs0(c[0] == 'l' ? 0x5C00 : 0x5C01);
        r_bx = h[f];
        v = num(2);
        r_cx = (unsigned)(v >> 16);
        r_dx = (unsigned)v;
        v = num(3);
        r_si = (unsigned)(v >> 16);
        r_di = (unsigned)v;
        if (!dos()) ok();
    } else if (IS("ftime")) {
        regs0(0x5700);
        r_bx = h[f];
        if (!dos()) outf("ok %04lx %04lx", r_dx, r_cx, 0);
    } else if (IS("sftime")) {
        regs0(0x5701);
        r_bx = h[f];
        r_dx = (unsigned)num(2);
        r_cx = (unsigned)num(3);
        if (!dos()) ok();
    } else if (IS("ioctl")) {
        regs0(0x4400);
        r_bx = h[f];
        if (!dos()) outf("ok %04lx", r_dx & 0xFFC0, 0, 0);
    } else if (IS("ioctld")) {
        regs0(0x4409);
        r_bx = word_[1][0] - '@';
        if (!dos()) outf("ok %04lx", r_dx, 0, 0);
    } else if (IS("attr")) {
        if (!named(0x4300, 1)) outf("ok %02lx", r_cx, 0, 0);
    } else if (IS("chattr")) {
        regs0(0x4301);
        r_dx = (unsigned)word_[1];
        r_cx = (unsigned)num(2);
        if (!dos()) ok();
    } else if (IS("del")) { if (!named(0x4100, 1)) ok();
    } else if (IS("md")) { if (!named(0x3900, 1)) ok();
    } else if (IS("rd")) { if (!named(0x3A00, 1)) ok();
    } else if (IS("cd")) { if (!named(0x3B00, 1)) ok();
    } else if (IS("ren")) {
        regs0(0x5600);
        r_dx = (unsigned)word_[1];
        r_di = (unsigned)word_[2];
        if (!dos()) ok();
    } else if (IS("pwd")) {
        regs0(0x4700);
        r_dx = word_[1][0] - '@';
        r_si = (unsigned)big;
        if (!dos()) { out("\\"); out(big); }
    } else if (IS("dir")) dir(1);
    else if (IS("count")) dir(0);
    else if (IS("space")) {
        regs0(0x3600);
        r_dx = word_[1][0] - '@';
        int21();
        outf("%lx %lx %lx", r_ax, r_bx, r_cx);
        outf(" %lx", r_dx, 0, 0);
    } else if (IS("fill") || IS("sum")) {
        unsigned long left = num(2), total = 0, sum = 0;
        int hf, fill = c[0] == 'f';
        n = (unsigned)num(fill ? 3 : 2);
        regs0(fill ? 0x3C00 : 0x3D00);
        r_dx = (unsigned)word_[1];
        if (dos()) return;
        hf = r_ax;
        for (;;) {
            if (fill && left < n) n = (unsigned)left;
            if (!n) break;
            if (fill) pattern(buf, n, total, (unsigned)num(4));
            regs0(fill ? 0x4000 : 0x3F00);
            r_bx = hf; r_cx = n; r_ds = bufseg;
            if (dos()) { outf(" at %lx", total, 0, 0); break; }
            if (!r_ax) break;
            total += r_ax;
            left -= r_ax;
            if (!fill) for (i = 0; i < r_ax; i++) sum = (sum << 1 | sum >> 31) + (BYTE)buf[i];
        }
        regs0(0x3E00);
        r_bx = hf;
        if (!dos()) outf(" %lx bytes, sum %08lx", total, sum, 0);
    } else if (IS("pinfo") || IS("pstate") || IS("pset") || IS("peek") || IS("ptrans") || IS("pwait") || IS("pcall")) {
        DWORD g = GlobalDosAlloc(0x3000);
        BYTE FAR *d = (BYTE FAR *)MAKELP(LOWORD(g), 0);
        WORD seg = HIWORD(g);
        for (i = 0; i < 0x3000; i++) d[i] = 0;
        for (i = 0; i < sizeof m; i++) ((char *)&m)[i] = 0;
        m.ds = m.es = seg;
        m.fl = 0x200;
        m.bx = h[f];
        i = 0;
        if (IS("pinfo")) { m.ax = 0x5F32; m.dx = num(2); m.cx = 0x40; i = 0x20; }
        else if (IS("pstate")) m.ax = 0x5F33;
        else if (IS("pset")) { m.ax = 0x5F34; m.cx = num(2); }
        else if (IS("peek")) { m.ax = 0x5F35; m.cx = num(2); }
        else if (IS("ptrans")) {
            m.ax = 0x5F36; m.cx = num(2); m.dx = num(4); m.di = 0x1800;
            pattern((char FAR *)d, (unsigned)num(2), 0, (unsigned)num(3));
        } else if (IS("pwait")) {
            m.ax = 0x5F38; m.bx = 0; m.cx = num(2);
            lstrcpy((LPSTR)d, word_[1]);
        } else {
            m.ax = 0x5F37; m.bx = 0;
            *(DWORD FAR *)d = num(5);                       /* the time; where the count goes */
            *(DWORD FAR *)(d + 4) = MAKELONG(0x20, seg);
            *(WORD FAR *)(d + 8) = (WORD)num(4);
            *(DWORD FAR *)(d + 10) = MAKELONG(0x1800, seg);
            *(WORD FAR *)(d + 14) = (WORD)num(2);
            *(DWORD FAR *)(d + 16) = MAKELONG(0x100, seg);
            *(DWORD FAR *)(d + 20) = MAKELONG(0x40, seg);
            lstrcpy((LPSTR)d + 0x40, word_[1]);
            pattern((char FAR *)d + 0x100, (unsigned)num(2), 0, (unsigned)num(3));
        }
        real_int(0x21, &m);
        if (m.fl & 1) outf("error %lu", (WORD)m.ax, 0, 0);
        else {
            outf("ok ax %04lx ", (WORD)m.ax, 0, 0);
            outf("bx %04lx cx %04lx dx %04lx", IS("pinfo") || IS("pcall") || IS("pwait") ? 0 : (WORD)m.bx == h[f] ? 1 : 2, (WORD)m.cx, (WORD)m.dx);
            if (IS("peek")) { outf(" si %04lx di %04lx", (WORD)m.si, (WORD)m.di, 0); i = (WORD)m.cx; }
            if (IS("ptrans")) show((char FAR *)d + 0x1800, (WORD)m.cx);
            if (IS("pcall")) show((char FAR *)d + 0x1800, (WORD)m.cx);
            if (i) show((char FAR *)d, i < 0x1000 ? i : 0x1000);
        }
        GlobalDosFree(LOWORD(g));
    } else if (IS("mmake") || IS("minfo") || IS("mread") || IS("mdel") || IS("mwrite")) {
        static DWORD g;
        static WORD slot;
        BYTE FAR *d;
        if (!g) g = GlobalDosAlloc(0x3000);
        d = (BYTE FAR *)MAKELP(LOWORD(g), 0);
        for (i = 0; i < sizeof m; i++) ((char *)&m)[i] = 0;
        m.ds = m.es = HIWORD(g);
        m.fl = 0x200;
        for (i = 0; i < 0x800; i++) d[i] = 0;
        m.bx = slot;
        if (IS("mmake")) {
            m.ax = 0x5F4D; m.bx = num(2) > 0x800 ? 0x700 : 0x80; m.cx = num(2); m.di = 0x1000;
            lstrcpy((LPSTR)d, word_[1]);
        } else if (IS("minfo")) m.ax = 0x5F4F;
        else if (IS("mread")) { m.ax = 0x5F50; m.cx = num(1); m.di = 0x400; }
        else if (IS("mdel")) m.ax = 0x5F4E;
        else {
            m.ax = 0x5F52; m.bx = num(3); m.cx = lstrlen(word_[2]) + 1; m.dx = 1; m.di = 0x200;
            lstrcpy((LPSTR)d, word_[1]);
            *(DWORD FAR *)(d + 0x200) = 2000;
            *(DWORD FAR *)(d + 0x204) = MAKELONG(0x300, HIWORD(g));
            lstrcpy((LPSTR)d + 0x300, word_[2]);
        }
        real_int(0x21, &m);
        if (m.fl & 1) outf("error %lu", (WORD)m.ax, 0, 0);
        else {
            out("ok");
            if (IS("mmake")) slot = (WORD)m.ax;
            if (IS("minfo")) { outf(" %lx %lx %lx", (WORD)m.ax, (WORD)m.bx, (WORD)m.cx); outf(" %lx %lx", (WORD)m.dx, (WORD)m.si, 0); }
            if (IS("mread")) show((char FAR *)d + 0x400, (WORD)m.ax);
        }
    } else if (IS("msg")) {
        FARPROC p = GetProcAddress(LoadLibrary("NETAPI.DLL"), "NETMESSAGEBUFFERSEND");
        n = (unsigned)num(2);
        for (i = 0; i < n; i++) buf[i] = (char)('a' + i % 26);
        buf[n] = 0;
        outf("%lu", p ? ((WORD (FAR PASCAL *)(LPSTR, LPSTR, LPSTR, WORD))p)(NULL, word_[1], buf, n + 1) : 9999, 0, 0);
    } else if (IS("ncb")) {
        DWORD g = GlobalDosAlloc(0x500);
        BYTE FAR *d = (BYTE FAR *)MAKELP(LOWORD(g), 0);
        for (i = 0; i < 0x500; i++) d[i] = 0;
        for (i = 0; i < sizeof m; i++) ((char *)&m)[i] = 0;
        d[0] = (BYTE)num(1); d[0x30] = (BYTE)num(2);
        *(DWORD FAR *)(d + 4) = MAKELONG(0x40, HIWORD(g));
        *(WORD FAR *)(d + 8) = 0x400;
        for (i = 0; i < 16; i++) d[10 + i] = d[26 + i] = ' ';
        for (i = 0; word_[3][i] && i < 15; i++) d[10 + i] = d[26 + i] = word_[3][i];
        d[25] = d[41] = nw > 4 ? (BYTE)num(4) : ' ';
        d[42] = d[43] = 10;
        m.es = m.ds = HIWORD(g);
        m.fl = 0x200;
        real_int(0x5C, &m);
        outf("%02lx lsn %02lx num %02lx", d[1], d[2], d[3]);
        outf(" len %lx", *(WORD FAR *)(d + 8), 0, 0);
        if (d[0] == 0x33 && !d[1])
            for (n = 0; n < *(WORD FAR *)(d + 0x40 + 58) && n < 20; n++) {
                BYTE FAR *q = d + 0x40 + 60 + 18 * n;
                out(" ");
                for (i = 0; i < 15 && q[i] > ' '; i++) outf("%c", q[i], 0, 0);
                outf("<%02lx>%02lx/%02lx", q[15], q[16], q[17]);
            }
        GlobalDosFree(LOWORD(g));
    } else if (IS("logon")) {
        DWORD g = GlobalDosAlloc(0x100);
        LPSTR d = (LPSTR)MAKELP(LOWORD(g), 0);
        for (i = 0; i < 0x100; i++) d[i] = 0;
        lstrcpy(d, word_[1]);
        lstrcpy(d + lstrlen(d) + 1, word_[2]);
        for (i = 0; i < sizeof m; i++) ((char *)&m)[i] = 0;
        m.ax = 0x1181;
        m.ds = m.es = HIWORD(g);
        m.fl = 0x200;
        real_int(0x2F, &m);
        outf(m.fl & 1 ? "error %lx" : "ok %lx", (WORD)m.ax, 0, 0);
        GlobalDosFree(LOWORD(g));
    } else if (IS("svc")) {
        DWORD g = GlobalDosAlloc(0x100);
        BYTE FAR *d = (BYTE FAR *)MAKELP(LOWORD(g), 0);
        for (i = 0; i < 0x100; i++) d[i] = 0;
        lstrcpy((LPSTR)d, word_[2]);
        d[16] = (BYTE)num(3);
        lstrcpy((LPSTR)d + 24, "a service");
        for (i = 0; i < sizeof m; i++) ((char *)&m)[i] = 0;
        m.ax = 0x1182; m.dx = num(1);
        m.si = 0x80;
        m.ds = m.es = HIWORD(g);
        m.fl = 0x200;
        real_int(0x2F, &m);
        outf(m.fl & 1 ? "error %lx" : "ok %lx", (WORD)m.ax, 0, 0);
        GlobalDosFree(LOWORD(g));
    } else if (IS("net")) {
        DWORD g = GlobalDosAlloc(0x1100);
        BYTE FAR *d = (BYTE FAR *)MAKELP(LOWORD(g), 0);
        for (i = 0; i < 0x1100; i++) d[i] = 0;
        lstrcpy((LPSTR)d, word_[4]);
        for (i = 0; i < sizeof m; i++) ((char *)&m)[i] = 0;
        m.ax = num(1); m.bx = num(2); m.cx = num(3);
        m.di = m.dx = 0x100;
        m.es = m.ds = HIWORD(g);
        m.fl = 0x200;
        if (nw > 5) lstrcpy((LPSTR)d + 0x100, word_[5]);
        real_int(!m.ax || (unsigned)m.ax >> 8 == 3 ? 0x2A : (unsigned)m.ax >> 8 == 0x11 ? 0x2F : 0x21, &m);
        if (m.fl & 1) out("error ");
        outf("ax %04lx bx %04lx cx %04lx ", (WORD)m.ax, (WORD)m.bx, (WORD)m.cx);
        outf("dx %04lx: ", (WORD)m.dx == 0x100 ? 0 : (WORD)m.dx, 0, 0);
        i = (unsigned)num(3);
        if (i > 0x400) i = 0x400;
        while (i && !d[0x0FF + i]) i--;         /* (up to the last byte that is not 0) */
        for (n = 0; n < i; n++) {
            WORD FAR *w = (WORD FAR *)(d + 0x100 + n);
            if (n + 3 < i && w[1] == HIWORD(g)) {       /* a far address of ours */
                outf("<%lx>", w[0] - 0x100, 0, 0);
                n += 3;
            } else outf("%02lx", d[0x100 + n], 0, 0);
        }
        GlobalDosFree(LOWORD(g));
    } else if (IS("regs")) {
        /* a call whose registers are not known: a level or function, a size, a
           name and a buffer in every way in five registers. A line for each
           place of level and name, each answer with how often it came, and
           what was written into the buffer */
        DWORD g = GlobalDosAlloc(0x1100);
        BYTE FAR *d = (BYTE FAR *)MAKELP(LOWORD(g), 0);
        static const char rn[] = "bcdSD";
        int lev, a, b, c, e;
        for (lev = 0; lev < 6; lev++)
        for (a = 0; a < 5; a++) for (c = 0; c < 5; c++) {
            static char t[] = "\r\n level 0 in b, name in b:";
            if (a == c) continue;
            t[9] = (char)('0' + lev); t[14] = rn[a]; t[25] = rn[c];
            out(t);
            for (b = 0; b < 5; b++) for (e = 0; e < 5; e++) {
                DWORD *reg[5];
                WORD was;
                if (a == b || a == e || b == c || b == e || c == e) continue;
                for (i = 0; i < 0x1100; i++) d[i] = 0xEE;
                lstrcpy((LPSTR)d + 0x200, word_[2]);
                for (i = 0; i < sizeof m; i++) ((char *)&m)[i] = 0;
                reg[0] = (DWORD *)&m.bx; reg[1] = (DWORD *)&m.cx; reg[2] = (DWORD *)&m.dx;
                reg[3] = (DWORD *)&m.si; reg[4] = (DWORD *)&m.di;
                m.ax = num(1);
                *reg[a] = lev; *reg[b] = 0x100; *reg[c] = 0x200; *reg[e] = 0x400;
                m.es = m.ds = HIWORD(g);
                m.fl = 0x200;
                real_int((unsigned)num(1) >> 8 == 0x11 ? 0x2F : 0x21, &m);
                for (was = 0; was < 0x300 && d[0x400 + was] == 0xEE; was++) ;
                outf(m.fl & 1 ? " %lx" : " ok%lx", (WORD)m.ax, 0, 0);
                if (was < 0x300) {
                    out("[");
                    for (n = 0; n < 0x60; n++) outf("%02lx", d[0x400 + n], 0, 0);
                    out("]");
                }
            }
        }
        GlobalDosFree(LOWORD(g));
    } else if (IS("ctl")) {
        /* INT 21h AX=5F42h: DL a control, DH its argument, BX a packet: the
           name's address, the buffer's size (a word), the buffer's address.
           KIND 1: with ES 0, 2: with DS 0 */
        DWORD g = GlobalDosAlloc(0x1100);
        BYTE FAR *d = (BYTE FAR *)MAKELP(LOWORD(g), 0);
        WORD kind = (WORD)num(4), seg = HIWORD(g);
        for (i = 0; i < 0x1100; i++) d[i] = 0xEE;
        for (i = 0; i < 0x20; i++) d[0x200 + i] = 0;
        lstrcpy((LPSTR)d + 0x300, word_[1]);
        *(WORD FAR *)(d + 0x204) = (WORD)num(3);
        *(DWORD FAR *)(d + 0x200) = MAKELONG(0x300, seg);
        *(DWORD FAR *)(d + 0x206) = MAKELONG(0x400, seg);
        for (i = 0; i < sizeof m; i++) ((char *)&m)[i] = 0;
        m.ax = 0x5F42; m.bx = 0x200; m.dx = num(2);
        m.es = kind & 1 ? 0 : seg;
        m.ds = kind & 2 ? 0 : seg;
        m.fl = 0x200;
        real_int(0x21, &m);
        outf(m.fl & 1 ? "error %lx" : "ok %lx", (WORD)m.ax, 0, 0);
        outf(" bx %lx cx %lx dx %lx", (WORD)m.bx, (WORD)m.cx, (WORD)m.dx);
        outf(" si %lx di %lx ", (WORD)m.si, (WORD)m.di, 0);
        for (i = 0x1000; i > 0x400 && d[i - 1] == 0xEE; i--) ;
        for (n = 0x400; n < i && n < 0x480; n++) outf("%02lx", d[n], 0, 0);
        GlobalDosFree(LOWORD(g));
    } else if (IS("rapc")) {
        /* INT 21h AX=5F3Fh: remote function CX of \\SERVER, the parameters as
           a Pascal call pushes them: DS:BX the server's address, the others
           below it; ES:SI, ES:DI, ES:DX what they, the data and the auxiliary
           data are. ARGS, by the descriptor's letters: W a number, z a name,
           r the buffer, L its size, e, h, i, g a word each for answers */
        DWORD g = GlobalDosAlloc(0x1100);
        BYTE FAR *d = (BYTE FAR *)MAKELP(LOWORD(g), 0);
        WORD seg = HIWORD(g), at = 0x100, cb = 0x100, nstr = 0x180, w = 0x1C0;
        LPSTR ds = (LPSTR)word_[3];
        int k = 6;
        for (i = 0; i < 0x1100; i++) d[i] = i < 0x200 ? 0 : 0xEE;
        lstrcpy((LPSTR)d, word_[1]);
        lstrcpy((LPSTR)d + 0x40, word_[3]);
        lstrcpy((LPSTR)d + 0x60, word_[4][0] == '-' ? (LPSTR)"" : (LPSTR)word_[4]);
        lstrcpy((LPSTR)d + 0xA0, word_[5][0] == '-' ? (LPSTR)"" : (LPSTR)word_[5]);
        *(DWORD FAR *)(d + at) = word_[1][0] == '-' ? 0 : MAKELONG(0, seg);
        for (i = 0; ds[i]; i++)
            switch (ds[i]) {
            case 'W': at -= 2; *(WORD FAR *)(d + at) = (WORD)num(k++); break;
            case 'D': at -= 4; *(DWORD FAR *)(d + at) = num(k++); break;
            case 'z': lstrcpy((LPSTR)d + nstr, word_[k++]); at -= 4; *(DWORD FAR *)(d + at) = MAKELONG(nstr, seg);
                nstr += 0x18; break;
            case 'r': at -= 4; *(DWORD FAR *)(d + at) = MAKELONG(0x400, seg); break;
            case 's': at -= 4; *(DWORD FAR *)(d + at) = MAKELONG(0x400, seg);
                for (n = 0; n < 0x40; n++) d[0x400 + n] = 0;    /* (a share_info_1: B13BWz) */
                lstrcpy((LPSTR)d + 0x400, word_[k++]);
                d[0x40E] = 1;
                *(DWORD FAR *)(d + 0x410) = MAKELONG(0x420, seg);
                lstrcpy((LPSTR)d + 0x420, "a remark");
                break;
            case 'L': case 'T': at -= 2; *(WORD FAR *)(d + at) = cb = (WORD)num(k++); break;
            case 'e': case 'h': case 'i': case 'g': at -= 4; *(DWORD FAR *)(d + at) = MAKELONG(w, seg); w += 4; break;
            }
        for (i = 0; i < sizeof m; i++) ((char *)&m)[i] = 0;
        m.ax = 0x5F3F; m.bx = 0x100; m.cx = num(2); m.si = 0x40; m.di = 0x60; m.dx = 0xA0;
        m.es = m.ds = seg;
        m.fl = 0x200;
        real_int(0x21, &m);
        outf(m.fl & 1 ? "error %lx" : "ok %lx", (WORD)m.ax, 0, 0);
        outf(" bx %lx cx %lx dx %lx words", (WORD)m.bx, (WORD)m.cx, (WORD)m.dx);
        for (i = 0x1C0; i < w; i += 4) outf(" %lx/%lx", *(WORD FAR *)(d + i), *(WORD FAR *)(d + i + 2), 0);
        out(": ");
        for (i = 0x1000; i > 0x400 && d[i - 1] == 0xEE; i--) ;
        for (n = 0x400; n < i && n < 0x500; n++)
            if (n + 3 < i && *(WORD FAR *)(d + n + 2) == seg) {
                outf("<%lx>", *(WORD FAR *)(d + n), 0, 0);
                n += 3;
            } else outf("%02lx", d[n], 0, 0);
        GlobalDosFree(LOWORD(g));
    } else if (IS("nsup")) {
        static DWORD api;
        static BYTE b[300];
        for (i = 0; i < sizeof b; i++) b[i] = 0;
        if (num(1) == 0) *(DWORD *)(b + 12) = num(2);
        else lstrcpy((LPSTR)b, word_[3]);
        r_ax = 0x1684; r_bx = 0x480;
        api = vxd_entry(0x480);
        if (!api) { out("no API"); return; }
        n = vxd_call(api, (WORD)num(1), b);
        outf("ax %04lx:", n, 0, 0);
        for (i = sizeof b; i && !b[i - 1]; i--) ;
        if (num(1) == 0) for (n = 0; n < i; n++) outf("%02lx", b[n], 0, 0);
    } else if (IS("nse") || IS("nsv") || IS("nv2") || IS("nsi") || IS("nwi") || IS("tod") || IS("npq")) {
        static HINSTANCE lib;
        LPCSTR fn = IS("nse") ? "NETSHAREENUM" : IS("nsv") ? "NETSERVERENUM" : IS("nv2") ? "NETSERVERENUM2"
            : IS("nsi") ? "NETSERVERGETINFO" : IS("nwi") ? "NETWKSTAGETINFO" : IS("npq") ? "DOSPRINTQENUM" : "NETREMOTETOD";
        FARPROC p;
        LPSTR srv = word_[1][0] == '-' ? NULL : (LPSTR)word_[1];
        WORD a = 0, t = 0, r, lv = (WORD)num(2), cb = (WORD)num(3), k;
        if (!lib) lib = LoadLibrary("NETAPI.DLL");
        p = lib > (HINSTANCE)32 ? GetProcAddress(lib, fn) : NULL;
        if (!p) { out("no such function"); return; }
        for (n = 0; n < 4096; n++) buf[n] = 0;
        if (IS("nse") || IS("nsv") || IS("npq"))
            r = ((WORD (FAR PASCAL *)(LPSTR, WORD, LPSTR, WORD, WORD FAR *, WORD FAR *))p)(srv, lv, buf, cb, &a, &t);
        else if (IS("nv2"))
            r = ((WORD (FAR PASCAL *)(LPSTR, WORD, LPSTR, WORD, WORD FAR *, WORD FAR *, DWORD, LPSTR))p)
                (srv, lv, buf, cb, &a, &t, num(4), nw > 5 ? (LPSTR)word_[5] : NULL);
        else if (IS("tod"))
            r = ((WORD (FAR PASCAL *)(LPSTR, LPSTR, WORD))p)(srv, buf, cb);
        else
            r = ((WORD (FAR PASCAL *)(LPSTR, WORD, LPSTR, WORD, WORD FAR *))p)(srv, lv, buf, cb, &t);
        outf("%lu read %lu total %lu:", r, a, t);
        if (r && r != 234 && r != 2123) return;     /* (left over from something else) */
        if (IS("nsv") || IS("nv2")) {
            for (i = 0; i < a && i < 40; i++) {
                LPSTR e = buf + i * (lv ? 26 : 16);
                wsprintf(big, " %s", e);
                out(big);
                if (lv) {
                    wsprintf(big, " %u.%u %08lx \"%s\"", (BYTE)e[16], (BYTE)e[17], *(DWORD FAR *)(e + 18), *(LPSTR FAR *)(e + 22));
                    out(big);
                }
            }
            return;
        }
        for (k = 4096; k && !buf[k - 1]; k--) ;
        for (n = 0; n < k; n++) {
            WORD FAR *w = (WORD FAR *)(buf + n);
            if (n + 3 < k && w[1] == bufseg) { outf("<%lx>", w[0], 0, 0); n += 3; }
            else if (buf[n] >= ' ' && buf[n] < 127) { char c[2]; c[0] = buf[n]; c[1] = 0; out(c); }
            else outf("\\%02lx", (BYTE)buf[n], 0, 0);
        }
    } else if (IS("enum")) {
        regs0(0x5F4C);
        r_bx = (unsigned)num(1);
        r_cx = 1000;
        r_di = (unsigned)big;
        if (!dos()) {
            unsigned step_ = num(1) ? 26 : 16;
            outf("%lu of %lu:", r_bx, r_cx, 0);
            n = r_bx;
            for (i = 0; i < n && i < 20; i++) { out(" "); out(big + i * step_); }
        }
    } else if (IS("int")) {
        DWORD g = GlobalDosAlloc(0x1100);
        BYTE FAR *d = (BYTE FAR *)MAKELP(LOWORD(g), 0);
        for (i = 0; i < 0x1100; i++) d[i] = 0;
        lstrcpy((LPSTR)d, word_[6][0] == '"' ? "" : word_[6]);     /* ("": none) */
        for (i = 0; i < sizeof m; i++) ((char *)&m)[i] = 0;
        m.ax = num(2); m.bx = num(3); m.cx = num(4);
        m.di = 0x100;
        m.dx = word_[5][0] == '-' ? 0x100 : num(5);
        m.es = m.ds = HIWORD(g);
        m.fl = 0x200;
        if (nw > 7) lstrcpy((LPSTR)d + 0x100, word_[7]);
        real_int((unsigned)num(1), &m);
        if (m.fl & 1) out("error ");
        outf("ax %04lx bx %04lx cx %04lx ", (WORD)m.ax, (WORD)m.bx, (WORD)m.cx);
        outf("dx %04lx si %04lx di %04lx", (WORD)m.dx, (WORD)m.si, (WORD)m.di);
        outf(" bp %04lx \"", (WORD)m.bp, 0, 0);
        _lwrite(lf, (LPSTR)d, lstrlen((LPSTR)d)); out("\": ");
        i = (unsigned)num(4);
        if (i > 0x400) i = 0x400;
        while (i && !d[0x0FF + i]) i--;
        for (n = 0; n < i; n++) {
            WORD FAR *w = (WORD FAR *)(d + 0x100 + n);
            if (n + 3 < i && w[1] == HIWORD(g)) { outf("<%lx>", w[0] - 0x100, 0, 0); n += 3; }
            else outf("%02lx", d[0x100 + n], 0, 0);
        }
        GlobalDosFree(LOWORD(g));
    } else if (IS("hog") || IS("hogok")) {  /* memory taken and filled; looked at and given back */
        static HGLOBAL hog[256];
        static int hogs;
        long bad = 0;
        if (IS("hog"))
            for (hogs = 0; hogs < 256 && hogs < (int)num(1); hogs++) {
                WORD FAR *w;
                hog[hogs] = GlobalAlloc(GMEM_MOVEABLE, 0xF000);
                w = hog[hogs] ? (WORD FAR *)GlobalLock(hog[hogs]) : NULL;
                if (!w) break;
                for (i = 0; i < 0x7800; i++) w[i] = (WORD)(i * 31 + hogs * 257);
            }
        outf("%ld blocks", hogs, 0, 0);
        if (IS("hogok")) {
            for (n = 0; n < hogs; n++) {
                WORD FAR *w = (WORD FAR *)GlobalLock(hog[n]);
                for (i = 0; i < 0x7800; i++) bad += w[i] != (WORD)(i * 31 + n * 257);
                GlobalUnlock(hog[n]);
                GlobalUnlock(hog[n]);
                GlobalFree(hog[n]);
            }
            outf(", %ld words wrong", bad, 0, 0);
        }
    } else if (IS("uinfo")) {               /* NAME LEVEL SIZE: NetUseGetInfo in real mode */
        DWORD g = GlobalDosAlloc(0x400);
        BYTE FAR *d = (BYTE FAR *)MAKELP(LOWORD(g), 0);
        for (i = 0; i < 0x400; i++) d[i] = 0;
        lstrcpy((LPSTR)d + 0x20, word_[1]);
        *(DWORD FAR *)d = MAKELONG(0x20, HIWORD(g));
        *(WORD FAR *)(d + 4) = (WORD)num(2);
        *(DWORD FAR *)(d + 6) = MAKELONG(0x100, HIWORD(g));
        *(WORD FAR *)(d + 10) = (WORD)num(3);
        memset(&m, 0, sizeof m);
        m.ax = 0x5F49;
        m.ds = HIWORD(g);
        m.es = HIWORD(g);
        m.fl = 0x200;
        real_int(0x21, &m);
        outf(m.fl & 1 ? "error ax %04lx bx %04lx dx %04lx: " : "ax %04lx bx %04lx dx %04lx: ", (WORD)m.ax, (WORD)m.bx, (WORD)m.dx);
        for (i = 0x200; i && !d[0xFF + i]; i--) ;
        for (n = 0; n < i; n++) {
            WORD FAR *w = (WORD FAR *)(d + 0x100 + n);
            if (n + 3 < i && w[1] == HIWORD(g)) { outf("<%lx>", w[0] - 0x100, 0, 0); n += 3; }
            else outf("%02lx", d[0x100 + n], 0, 0);
        }
        GlobalDosFree(LOWORD(g));
    } else if (IS("pm")) {
        regs0((unsigned)num(1));
        r_bx = (unsigned)num(2); r_cx = (unsigned)num(3);
        r_dx = word_[4][0] == '-' ? (unsigned)word_[5] : (unsigned)num(4);
        r_si = (unsigned)word_[5]; r_di = (unsigned)big;
        big[0] = 0;
        if (!dos()) { outf("ok ax %04lx bx %04lx cx %04lx", r_ax, r_bx, r_cx); outf(" dx %04lx ", r_dx, 0, 0); out(word_[5]); out(" "); out(big); }
    } else if (IS("dup") || IS("dup2")) {
        regs0(c[3] ? 0x4600 : 0x4500);
        r_bx = h[f];
        r_cx = h[word_[2][0] - '0' & 15];
        if (!dos()) { if (!c[3]) h[word_[2][0] - '0' & 15] = r_ax; ok(); }
    } else if (IS("temp")) {
        lstrcpy(big, word_[2]);
        regs0(0x5A00);
        r_dx = (unsigned)big;
        if (!dos()) { h[f] = r_ax; big[lstrlen(word_[2])] = 0; out("ok "); out(big); }
    } else if (IS("fcbs") || IS("fcbd") || IS("fcbr") || IS("fcbo")) {
        static BYTE fcb[48], tr[128];
        for (i = 0; i < sizeof fcb; i++) fcb[i] = 0;
        regs0(0x1A00); r_dx = (unsigned)tr; int21();
        regs0(0x2900); r_si = (unsigned)word_[1]; r_di = (unsigned)fcb; int21();
        if (IS("fcbr")) {
            regs0(0x2900); r_si = (unsigned)word_[2]; r_di = (unsigned)(fcb + 16); int21();
        }
        regs0(IS("fcbs") ? 0x1100 : IS("fcbd") ? 0x1300 : IS("fcbr") ? 0x1700 : 0x0F00);
        r_dx = (unsigned)fcb;
        int21();
        n = r_ax & 0xFF;
        outf("%02lx", n, 0, 0);
        if (IS("fcbs"))
            while (n != 0xFF) {
                out(" "); tr[12] = 0; out((char *)tr + 1);
                regs0(0x1200); r_dx = (unsigned)fcb; int21();
                n = r_ax & 0xFF;
            }
        if (IS("fcbo") && !n) {
            *(WORD *)(fcb + 14) = 8;
            outf(" size %lx", *(DWORD *)(fcb + 16), 0, 0);
            regs0(0x1400); r_dx = (unsigned)fcb; int21();
            outf(" read %02lx: ", r_ax & 0xFF, 0, 0);
            for (i = 0; i < 8; i++) outf("%02lx", tr[i], 0, 0);
            regs0(0x1000); r_dx = (unsigned)fcb; int21();
            outf(" close %02lx", r_ax & 0xFF, 0, 0);
        }
        if (n == 0xFF) { regs0(0x5900); int21(); outf(" then error %lu", r_ax, 0, 0); }
    } else if (IS("run")) {
        char *a = line + 4;
        OFSTRUCT of;
        OpenFile("C:\\DONE", &of, OF_DELETE);
        outf("%lu", WinExec(a, SW_SHOWMINNOACTIVE) > 31, 0, 0);
        v = GetTickCount() + 90000;     /* (without KVM, on a busy machine) */
        while ((LONG)(GetTickCount() - v) < 0 && OpenFile("C:\\DONE", &of, OF_EXIST) == HFILE_ERROR) {
            MSG m;
            DWORD t = GetTickCount() + 200;
            while (GetTickCount() < t) if (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
        }
        if (OpenFile("C:\\DONE", &of, OF_EXIST) == HFILE_ERROR) out(" not done");
    } else if (IS("crit")) SetErrorMode((UINT)num(1));
    else if (IS("sleep")) {
        v = GetTickCount() + num(1);
        while ((LONG)(GetTickCount() - v) < 0) {
            MSG m;
            while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) DispatchMessage(&m);
        }
    } else if (IS("time")) outf("%lu", GetTickCount(), 0, 0);
    else if (IS("doscds")) dostables(word_[1][0] - 'A');
    else if (IS("dossft")) dostables(-1);
    else if (IS("stay")) stay = 1;
    else if (!IS("say")) out("?");
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    static char bigbuf[2048];
    HFILE s = _lopen("C:\\SMBCLI.TXT", 0);
    char *p = script, *q;
    MSG msg;
    int i;
    (void)inst; (void)prev; (void)cmd; (void)show;
    big = bigbuf;
    SetErrorMode(1);                    /* (no boxes for sharing violations) */
    script[_lread(s, script, sizeof script - 1)] = 0;
    _lclose(s);
    i = GlobalAlloc(GMEM_MOVEABLE, 0xFFF0);
    buf = GlobalLock((HGLOBAL)i);
    bufseg = FP_SEG(buf);
    _lclose(_lcreat("C:\\SMBCLI.LOG", 0));
    regs0(0x3300);
    while (*p) {
        for (q = line; *p && *p != '\n'; p++)
            if (*p != '\r' && q < line + sizeof line - 1) *q++ = *p;
        if (*p) p++;
        *q = 0;
        if (!line[0] || line[0] == '#') continue;
        for (i = 0; i < 12; i++) word_[i][0] = 0;
        for (nw = 0, q = line; nw < 12; nw++) {
            char *w = word_[nw];
            while (*q == ' ') q++;
            if (!*q) break;
            while (*q && *q != ' ') *w++ = *q++;
            *w = 0;
        }
        /* (the log is closed after each line: a crash leaves it) */
        lf = _lopen("C:\\SMBCLI.LOG", OF_WRITE);
        _llseek(lf, 0, 2);
        out(line);
        out(": ");
        _lclose(lf);
        lf = _lopen("C:\\SMBCLI.LOG", OF_WRITE);
        _llseek(lf, 0, 2);
        step();
        out("\r\n");
        _lclose(lf);
        while (PeekMessage(&msg, 0, 0, 0, PM_REMOVE)) DispatchMessage(&msg);
    }
    if (!stay) ExitWindows(0, 0);
    while (GetMessage(&msg, 0, 0, 0)) DispatchMessage(&msg);
    return 0;
}
