/*
 * tk86.c - the second KERNEL audit (docs/notes/kernel-audit-triage.md, in git history):
 * its findings as regressions where w16 faulted or corrupted data, and
 * the behaviour its other findings would change, observed on Windows 3.1
 * (tests/tk86ref.sh) before w16 changes it. Sections ("== name"):
 *  - "lcompact" (H1): LocalCompact in a heap of its own with a locked
 *    moveable block between a moveable block and the free space above:
 *    does the block below move past the locked one? And the same with
 *    nothing locked.
 *  - "dta" (C1): TK86A (tk86a.c) puts its DTA in a global block of its
 *    own, yields, this task makes a DOS call, and TK86A ends with no DOS
 *    call between: w16 set the ending task's DTA from its freed block
 *    (a fault in KERNEL).
 *  - "cdrprof" (H4): a FileCdr callback that writes a private profile
 *    while KERNEL writes another (the profile cache was shared: the
 *    first file got the second's text); how many calls profile writes
 *    make, for a new file and for one that is there.
 *  - "cdrof" (H4): a FileCdr callback that calls OpenFile while
 *    OpenFile(OF_CREATE) runs: the outer OFSTRUCT's path.
 *  - "dscs" (medium 3): AllocDStoCSAlias twice on a moveable block: its
 *    lock count.
 *  - "pagelock" (medium 2): GlobalPageLock past 255.
 *  - "glock" (low 4): GlobalLock(-1), GlobalUnlock(-1).
 *  - "nehdr" (low 7): LoadModule of a compressed file ("SZDD") and of
 *    TK86A copies whose NE header says "errors in the image" (flag
 *    2000h) or a linker version below 4.
 *  - "hmemcpy" (medium 11): a copy that runs past its source's or its
 *    destination's limit: how much of it is done.
 *  - "winexec" (low 5): WinExec(NULL) (last: it may fault).
 *
 * Runs in make test beside TK62 (tests/run-tests.sh); the reference run:
 * tests/tk86ref.sh.
 */
#include <windows.h>

#define TK_REF "tk86ref.h"
#define TK_REF286 "tk86ref286.h"
#include "tklog.h"
#include "tk86.h"

extern WORD __cdecl cur_ds(void);
extern WORD __cdecl get_drive(void);
extern void FAR PASCAL CDR_ENTRY(WORD code, LPSTR path);
extern DWORD FAR PASCAL FileCdr(FARPROC proc);           /* KERNEL.130 */
extern DWORD __cdecl call_ds(WORD ds, void FAR *fn, WORD nargs, WORD a1, WORD a2, WORD a3);

static tk86sh sh;
static char helper[160];

static void step(const char *name)
{
    out("== ");
    out(name);
    out("\r\n");
}

static void hex4(char *p, WORD v)
{
    int i;
    for (i = 3; i >= 0; i--) {
        p[i] = "0123456789ABCDEF"[v & 15];
        v >>= 4;
    }
}

/* helper := this program's directory and name */
static void path_of(const char *name)
{
    WORD n, i;
    n = GetModuleFileName((HINSTANCE)(entry_regs[E_DS] & ~1u), helper, sizeof helper - 12);
    for (i = n; i && helper[i - 1] != '\\'; i--)
        ;
    lstrcpy(helper + i, name);
}

/* ---- H1: local compaction past a locked block ---- */

static WORD lh_sel;

static WORD la(WORD flags, WORD n)
{
    return (WORD)call_ds(lh_sel, (void FAR *)LocalAlloc, 2, flags, n, 0);
}

static WORD addr(WORD h)
{
    return *w_at(lh_sel, h);            /* a moveable handle's entry */
}

static void lcompact_case(const char *tag, int lock)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 0x800);
    WORD m1, lk, m3, before, r;
    char nm[48];
    WORD n;
    if (!g)
        return;
    lh_sel = SELECTOROF(GlobalLock(g));
    LocalInit(lh_sel, 16, 0x7FF);
    m1 = la(LMEM_MOVEABLE, 200);
    lk = la(LMEM_MOVEABLE, 200);
    m3 = la(LMEM_MOVEABLE, 200);
    lstrcpy(nm, tag);
    n = lstrlen(nm);
    lstrcpy(nm + n, ": allocated");
    obs(nm, m1 && lk && m3);
    if (m1 && lk && m3) {
        lstrcpy(nm + n, ": m1 > lk > m3");
        obs(nm, addr(m1) > addr(lk) && addr(lk) > addr(m3));
        if (lock)
            call_ds(lh_sel, (void FAR *)LocalLock, 1, lk, 0, 0);
        call_ds(lh_sel, (void FAR *)LocalFree, 1, m1, 0, 0);
        before = addr(m3);
        r = (WORD)call_ds(lh_sel, (void FAR *)LocalCompact, 1, 0, 0, 0);
        lstrcpy(nm + n, ": m3 moved");
        obs(nm, addr(m3) != before);
        lstrcpy(nm + n, ": m3 above lk");
        obs(nm, addr(m3) > addr(lk));
        lstrcpy(nm + n, ": m3 moved by");
        obs(nm, addr(m3) - before);
        lstrcpy(nm + n, ": LocalCompact");
        obs_env(nm, r);
        /* a fixed block of the largest free size: fits */
        lstrcpy(nm + n, ": fixed of that size");
        obs(nm, la(LMEM_FIXED, r) != 0);
    }
    GlobalUnlock(g);
    GlobalFree(g);
}

static void lcompact(void)
{
    step("lcompact");
    lcompact_case("lcompact locked", 1);
    lcompact_case("lcompact unlocked", 0);
}

/* ---- C1: a task's DTA in its own block when it ends ---- */

static void dta(void)
{
    WORD n, i, t;
    char cmd[200];
    step("dta");
    path_of("TK86A.EXE");
    lstrcpy(cmd, helper);
    n = lstrlen(cmd);
    cmd[n++] = ' ';
    hex4(cmd + n, cur_ds());
    cmd[n + 4] = ' ';
    hex4(cmd + n + 5, (WORD)(void NEAR *)&sh);
    cmd[n + 9] = ' ';
    cmd[n + 10] = 'D';
    cmd[n + 11] = 0;
    t = WinExec(cmd, SW_SHOWNORMAL);
    obs("dta: WinExec ok", t > 32);
    if (t <= 32)
        return;
    for (i = 0; i < 2000 && !sh.dta; i++)
        Yield();
    obs("dta: set", sh.dta);
    get_drive();                        /* DOS's context is this task's */
    for (i = 0; i < 2000 && IsTask((HTASK)sh.task); i++)
        Yield();
    obs("dta: ran", sh.done);
    obs("dta: ended", !IsTask((HTASK)sh.task));
    obs("dta: drive", get_drive() < 26);
}

/* ---- H4: FileCdr's callback writing profiles ---- */

static WORD cdr_mode, cdr_calls, cdr_ah;
static OFSTRUCT cdr_of;

void __cdecl __far cdr_c(WORD code, char FAR *path)
{
    (void)path;
    if (!cdr_calls++)
        cdr_ah = code >> 8;
    if (cdr_mode == 1) {
        cdr_mode = 0;
        WritePrivateProfileString("y", "k", "callback", "C:\\TK86Y.INI");
    } else if (cdr_mode == 2) {
        cdr_mode = 0;
        OpenFile("C:\\TK86Y.INI", &cdr_of, OF_EXIST);
    }
}

/* (no USER in make test: its lstrcmp and lstrcmpi are not there) */
static int ends_with(const char FAR *s, const char *t)
{
    WORD n = lstrlen(s), m = lstrlen(t), i;
    if (n < m)
        return 0;
    for (i = 0; i < m; i++) {
        char a = s[n - m + i], b = t[i];
        if (a >= 'a' && a <= 'z')
            a -= 32;
        if (b >= 'a' && b <= 'z')
            b -= 32;
        if (a != b)
            return 0;
    }
    return 1;
}

static void cdrprof(void)
{
    OFSTRUCT of;
    char b[64];
    HFILE f;
    step("cdrprof");
    OpenFile("C:\\TK86X.INI", &of, OF_DELETE);
    OpenFile("C:\\TK86Y.INI", &of, OF_DELETE);
    OpenFile("C:\\TK86Z.TXT", &of, OF_DELETE);
    FileCdr((FARPROC)CDR_ENTRY);
    /* a new file, the callback writing another one */
    cdr_calls = cdr_ah = 0;
    cdr_mode = 1;
    obs("cdrprof: write", WritePrivateProfileString("x", "k", "main", "C:\\TK86X.INI"));
    cdr_mode = 0;
    obs("cdrprof: new calls", cdr_calls);
    obs("cdrprof: new ah", cdr_ah);
    GetPrivateProfileString("x", "k", "", b, sizeof b, "C:\\TK86X.INI");
    /* (not compared: 3.1 lost both writes here, the file it wrote and
       the one its callback wrote were empty; w16 writes both) */
    obs_str("cdrprof: x.k", b);
    obs_env("cdrprof: x.k main", same(b, "main"));
    GetPrivateProfileString("y", "k", "", b, sizeof b, "C:\\TK86X.INI");
    obs_env("cdrprof: x has y", b[0] != 0);
    GetPrivateProfileString("y", "k", "", b, sizeof b, "C:\\TK86Y.INI");
    obs_str("cdrprof: y.k", b);
    obs_env("cdrprof: y.k callback", same(b, "callback"));
    /* a file that is there */
    cdr_calls = cdr_ah = 0;
    WritePrivateProfileString("x", "k2", "v2", "C:\\TK86X.INI");
    obs("cdrprof: existing calls", cdr_calls);
    obs("cdrprof: existing ah", cdr_ah);
    /* OpenFile with a callback that calls OpenFile */
    step("cdrof");
    cdr_calls = 0;
    cdr_mode = 2;
    f = OpenFile("C:\\TK86Z.TXT", &of, OF_CREATE);
    cdr_mode = 0;
    obs("cdrof: created", f != HFILE_ERROR);
    obs("cdrof: calls", cdr_calls);
    obs_str("cdrof: path", of.szPathName);
    obs("cdrof: path is Z", ends_with(of.szPathName, "TK86Z.TXT"));
    obs("cdrof: inner path is Y", ends_with(cdr_of.szPathName, "TK86Y.INI"));
    if (f != HFILE_ERROR)
        _lclose(f);
    FileCdr(NULL);
    OpenFile("C:\\TK86X.INI", &of, OF_DELETE);
    OpenFile("C:\\TK86Y.INI", &of, OF_DELETE);
    OpenFile("C:\\TK86Z.TXT", &of, OF_DELETE);
}

/* ---- medium 3, medium 2, low 4: lock counts ---- */

static void dscs(void)
{
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, 0x100);
    WORD sel, a1, a2;
    step("dscs");
    if (!h)
        return;
    sel = SELECTOROF(GlobalLock(h));
    GlobalUnlock(h);
    obs("dscs: count before", GlobalFlags(h) & 0xFF);
    a1 = AllocDStoCSAlias(sel);
    obs("dscs: count after one", GlobalFlags(h) & 0xFF);
    a2 = AllocDStoCSAlias(sel);
    obs("dscs: count after two", GlobalFlags(h) & 0xFF);
    if (a1)
        FreeSelector(a1);
    if (a2)
        FreeSelector(a2);
    obs("dscs: count after FreeSelector", GlobalFlags(h) & 0xFF);
    GlobalUnfix(h);
    GlobalUnfix(h);
    GlobalFree(h);
}

static void pagelock(void)
{
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, 0x100);
    WORD i, r, r254 = 0, r255 = 0, r256 = 0, r257 = 0, n = 0;
    step("pagelock");
    if (!h)
        return;
    for (i = 1; i <= 260; i++) {
        r = GlobalPageLock(h);
        if (r)
            n++;
        if (i == 254) r254 = r;
        if (i == 255) r255 = r;
        if (i == 256) r256 = r;
        if (i == 257) r257 = r;
    }
    obs("pagelock: 254th", r254);
    obs("pagelock: 255th", r255);
    obs("pagelock: 256th", r256);
    obs("pagelock: 257th", r257);
    obs("pagelock: nonzero", n);
    obs("pagelock: count", GlobalFlags(h) & 0xFF);
    for (i = 0; i < 300 && GlobalPageUnlock(h); i++)
        ;
    obs("pagelock: unlocks", i);
    obs("pagelock: count after", GlobalFlags(h) & 0xFF);
    GlobalFree(h);
}

static void glock(void)
{
    void FAR *p;
    step("glock");
    p = GlobalLock((HGLOBAL)-1);
    obs("glock: -1 is DS", p != NULL && (SELECTOROF(p) | 1) == (cur_ds() | 1));
    obs("glock: -1 offset", OFFSETOF(p));
    obs("glock: unlock -1", GlobalUnlock((HGLOBAL)-1));
}

/* ---- low 7: NE headers that 3.1 turns down ---- */

typedef struct { WORD env; LPSTR cmd; LPWORD show; DWORD res; } lparms;

static WORD load(const char *name)
{
    static WORD show[2] = { 2, SW_HIDE };
    lparms lp;
    WORD r, i;
    path_of(name);
    lp.env = 0;
    lp.cmd = "\0\r";
    lp.show = show;
    lp.res = 0;
    r = (WORD)LoadModule(helper, &lp);
    /* a copy of TK86A that loaded ends at once (its module, TK86A, goes
       before the next copy loads) */
    for (i = 0; i < 2000 && GetModuleHandle("TK86A"); i++)
        Yield();
    return r;
}

static int put_file(const char *name, const void FAR *p, WORD n)
{
    HFILE f;
    path_of(name);
    f = _lcreat(helper, 0);
    if (f == HFILE_ERROR)
        return 0;
    _lwrite(f, p, n);
    _lclose(f);
    return 1;
}

static void nehdr(void)
{
    static const BYTE szdd[] = { 'S', 'Z', 'D', 'D', 0x88, 0xF0, 0x27, 0x33,
                                 'A', 0, 0x10, 0, 0, 0, 0xFF, 'M', 'Z', 0, 0 };
    HGLOBAL g;
    BYTE FAR *p;
    HFILE f;
    WORD n, ne;
    OFSTRUCT of;
    step("nehdr");
    if (put_file("TK86Z.EXE", szdd, sizeof szdd))
        obs("nehdr: SZDD", load("TK86Z.EXE"));
    path_of("TK86A.EXE");
    f = _lopen(helper, OF_READ);
    if (f == HFILE_ERROR)
        return;
    g = GlobalAlloc(GMEM_MOVEABLE, 0x8000);
    p = (BYTE FAR *)GlobalLock(g);
    n = p ? _lread(f, p, 0x8000) : 0;
    _lclose(f);
    if (n > 0x40 && (ne = *(WORD FAR *)(p + 0x3C)) != 0 && ne + 0x40 <= n) {
        obs("nehdr: linker version", p[ne + 2]);
        p[ne + 2] = 3;                  /* linker version 3 */
        if (put_file("TK86L.EXE", p, n))
            obs("nehdr: linker 3", load("TK86L.EXE"));
        p[ne + 2] = 5;
        p[ne + 0x0D] |= 0x20;           /* flags 2000h: errors in the image */
        if (put_file("TK86E.EXE", p, n))
            obs("nehdr: errors flag", load("TK86E.EXE"));
    }
    GlobalUnlock(g);
    GlobalFree(g);
    path_of("TK86Z.EXE");
    OpenFile(helper, &of, OF_DELETE);
    path_of("TK86E.EXE");
    OpenFile(helper, &of, OF_DELETE);
    path_of("TK86L.EXE");
    OpenFile(helper, &of, OF_DELETE);
}

/* ---- medium 11: hmemcpy past a limit ---- */

static BYTE hm_src[64], hm_dst[64];

static WORD changed(void)
{
    WORD i, n = 0;
    for (i = 0; i < sizeof hm_dst; i++)
        if (hm_dst[i] != 0xAA)
            n++;
    return n;
}

static void hmem(void)
{
    WORD s = AllocSelector(cur_ds()), i;
    DWORD base = GetSelectorBase(cur_ds());
    step("hmemcpy");
    if (!s)
        return;
    for (i = 0; i < sizeof hm_src; i++)
        hm_src[i] = (BYTE)(i + 1);
    /* the source's selector ends 16 bytes into hm_src */
    SetSelectorBase(s, base + (WORD)(void NEAR *)hm_src);
    SetSelectorLimit(s, 15);
    for (i = 0; i < sizeof hm_dst; i++)
        hm_dst[i] = 0xAA;
    /* (not compared: DOSBox checks no limits, and 3.1 copied all 32
       bytes there; a processor that checks faults at the limit, where
       3.1 recovers through its "__GP" table and w16 stops first) */
    hmemcpy(hm_dst, MAKELP(s, 0), 32);
    obs_env("hmemcpy: source past its limit, bytes", changed());
    /* the destination's ends 16 bytes into hm_dst */
    SetSelectorBase(s, base + (WORD)(void NEAR *)hm_dst);
    for (i = 0; i < sizeof hm_dst; i++)
        hm_dst[i] = 0xAA;
    hmemcpy(MAKELP(s, 0), hm_src, 32);
    obs_env("hmemcpy: destination past its limit, bytes", changed());
    /* both inside: a control */
    for (i = 0; i < sizeof hm_dst; i++)
        hm_dst[i] = 0xAA;
    hmemcpy(MAKELP(s, 0), hm_src, 16);
    obs("hmemcpy: inside, bytes", changed());
    FreeSelector(s);
}

int __cdecl tmain(void)
{
    out("TK86 start\r\n");
    lcompact();
    dta();
    cdrprof();
    dscs();
    pagelock();
    glock();
    hmem();
    nehdr();
    step("winexec");
    obs("winexec: NULL", WinExec(NULL, SW_HIDE));
    out("TK86 done\r\n");
    return failures;
}
