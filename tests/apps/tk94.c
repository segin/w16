/*
 * tk94.c - probe TK94: KERNEL's functions given a bad pointer, and
 * GetSetKernelDOSProc(0), observed on Windows 3.1 before w16's KERNEL
 * changes (or keeps) what it does.
 *
 * The kinds of bad pointer are US27's (tests/apps/us27.c):
 *   N  NULL (0:0)
 *   F  a freed selector (a block's, GlobalFree), offset 0
 *   P  a not-present selector (a discardable block, discarded), offset 0
 *   L  an offset past the limit of a small block
 *   E  the edge of that block: 4 good bytes ("abcd") and then the limit
 *   R  for output buffers: a code alias (not writable)
 * and G, a case with no bad pointer (an odd argument instead). For each
 * function and kind ("Name.K") the OBS lines say whether the call came
 * back (.ok; 0: the fault it caused would have ended the task) and what
 * it returned; a fault gives a FLT line (not compared). The fault hooks
 * are US27's (us27s.asm), linked in as they are.
 *
 * Functions: FindResource (name, type), GetPrivateProfileString (the
 * buffer, the section, a size of -1), WritePrivateProfileString (the
 * value), OpenFile (the name, the OFSTRUCT), LoadLibrary (the name; "" in
 * a code segment and in the last byte of a segment, where a failed load
 * writes the error), KERNEL's AnsiNext (KERNEL.77), GetCodeInfo (the
 * SEGINFO), OpenPathname and DeletePathname (KERNEL.75, 76; and the
 * result of DeletePathname of a file that is there), and
 * GetSetKernelDOSProc(0) (KERNEL.311: is 0 taken? It is put back at once,
 * before any DOS call). GetTempDrive's answer and the TEMP it read are
 * logged too: tests/tk94run.sh runs the probe once more with TEMP set to
 * a directory without a drive letter.
 *
 * Run it as the shell: tests/tk94run.sh (3.1's runs and w16's, through
 * tests/us27run.sh with US27_PROBE=TK94), boot-test case gpkernel (w16);
 * WIN.INI [TK94] keys as US27's. tk94ref.h holds 3.1's values
 * (tools/obsref.py; tests/tk94run.sh says what is left out). Results
 * (2026-12-08, 3.1 under KRNL286 and KRNL386 alike): a freed or
 * not-present pointer is recovered and gives the function's error value
 * (the profile functions 0, OpenFile HFILE_ERROR, LoadLibrary 0); one
 * past a limit mostly ends the task (left out); DeletePathname FFFFh on
 * failure, 4100h (DOS's AX) after a deletion; LoadLibrary of a name with
 * control characters 2 with no "Cannot find" box; GetSetKernelDOSProc(0)
 * takes 0 (putting the old procedure back then returns 0; w16 alike);
 * GetTempDrive with TEMP=\TMP the current drive.
 */
#include <windows.h>
#include <toolhelp.h>

#define TK_REF "tk94ref.h"
#include "tklog.h"

extern WORD __cdecl flt_n, flt_int, flt_cs, flt_ip, flt_rec, armed;
extern WORD __cdecl np_sel;
extern void __cdecl __far flt_install(void);
extern void __cdecl __far flt_remove(void);
extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

/* KERNEL's, by ordinal (tk94.lnk) */
LPSTR WINAPI KAnsiNext(LPCSTR);                         /* KERNEL.77 */
HFILE WINAPI OpenPathname(LPCSTR, int);                 /* KERNEL.75 */
int WINAPI DeletePathname(LPCSTR);                      /* KERNEL.76 */
DWORD WINAPI GetSetKernelDOSProc(DWORD);                /* KERNEL.311 */
BYTE WINAPI GetTempDrive(char);                         /* KERNEL.92 */

static HINSTANCE hinst;
static char buf[300];
static CATCHBUF cb;
static char ini[] = "TK94.INI";

enum { KN, KF, KP, KL, KE, KR, KG, NKIND };
static LPSTR bad[NKIND];
static WORD esel, eoff, endsel, rsel;      /* rsel: R's block, writable */

static BOOL (WINAPI *p_GlobalEntryHandle)(LPGLOBALENTRY, HGLOBAL);
static HMODULE (WINAPI *p_ModuleFindHandle)(LPMODULEENTRY, HMODULE);

static WORD lar_ah(WORD sel);
#pragma aux lar_ah = \
    "xor ax, ax" \
    "lar ax, dx" \
    "jnz no" \
    "mov al, ah" \
    "xor ah, ah" \
    "jmp done" \
    "no: mov ax, 0FFFFh" \
    "done:" \
    parm [dx] value [ax];
static WORD lsl_(WORD sel);
#pragma aux lsl_ = \
    "xor ax, ax" \
    "lsl ax, dx" \
    parm [dx] value [ax];

/* us27s.asm throws back here through this name */
void __cdecl __far us27_throw(void)
{
    Throw(cb, 1);
}

/* ---- naming ---- */
static char nm[48], nm2[56];
static void name_case(const char *n, int k)
{
    int i = 0;
    while (*n)
        nm[i++] = *n++;
    nm[i++] = '.';
    nm[i++] = "NFPLERG"[k];
    nm[i] = 0;
}
static void side(const char *suffix, WORD v)
{
    int i = 0, j = 0;
    while (nm[j])
        nm2[i++] = nm[j++];
    nm2[i++] = '.';
    while (*suffix)
        nm2[i++] = *suffix++;
    nm2[i] = 0;
    obs(nm2, v);
}

/* ---- the cases ---- */
static int ck;
static WORD flar;
static LPSTR B(void)
{
    if (ck == KF) {
        HGLOBAL h = GlobalAlloc(GMEM_FIXED, 64);
        WORD s = SELECTOROF(GlobalLock(h));
        GlobalUnlock(h);
        GlobalFree(h);
        bad[KF] = (LPSTR)MAKELP(s, 0);
        flar = lar_ah(s);
    }
    return bad[ck];
}

static DWORD c_FindResourceN(void) { return FindResource(hinst, B(), RT_RCDATA) != 0; }
static DWORD c_FindResourceT(void) { return FindResource(hinst, "X", B()) != 0; }
static DWORD c_ProfBuf(void)
{
    return GetPrivateProfileString("s", "k", "default", B(), 10, ini);
}
static DWORD c_ProfSec(void)
{
    DWORD v = GetPrivateProfileString(B(), "k", "default", buf, 10, ini);
    side("b0", (BYTE)buf[0]);
    return v;
}
static DWORD c_ProfNeg(void)
{
    DWORD v;
    buf[0] = 'Z', buf[1] = 0;
    v = GetPrivateProfileString("s", "k", "default", buf, -1, ini);
    side("b0", (BYTE)buf[0]);
    return v;
}
static DWORD c_ProfWrite(void)
{
    DWORD v = WritePrivateProfileString("s", "w", B(), ini);
    side("back", GetPrivateProfileString("s", "w", "none", buf, sizeof buf, ini));
    return v;
}
static DWORD c_OpenFileN(void) { OFSTRUCT of; return OpenFile(B(), &of, OF_EXIST); }
static DWORD c_OpenFileO(void) { return OpenFile("TK94.INI", (OFSTRUCT FAR *)B(), OF_EXIST); }
static DWORD c_OpenFileP(void) { return OpenFile("TK94.INI", (OFSTRUCT FAR *)B(), OF_PARSE); }
static DWORD c_LoadLibrary(void) { return (WORD)LoadLibrary(B()); }
/* "" where a failed load writes its error after the name: in a code
   segment (R) and in a segment's last byte (G) */
static DWORD c_LoadLibraryEmpty(void)
{
    if (ck == KG)
        return (WORD)LoadLibrary((LPSTR)MAKELP(endsel, lsl_(endsel)));
    return (WORD)LoadLibrary(B());
}
/* a name with control characters (what OpenFile leaves in an OFSTRUCT's
   first bytes): 3.1 returned 2 with no "Cannot find" box */
static DWORD c_LoadLibraryCtl(void) { return (WORD)LoadLibrary("\x1B\x01"); }
static DWORD c_KAnsiNext(void) { return (DWORD)KAnsiNext(B()); }
static DWORD c_GetCodeInfo(void)
{
    GetCodeInfo((FARPROC)c_GetCodeInfo, (SEGINFO FAR *)B());
    return 1;
}
static DWORD c_OpenPathname(void) { return (WORD)OpenPathname(B(), OF_READ); }
static DWORD c_DeletePathname(void) { return (WORD)DeletePathname(B()); }
/* a file that is there: the result of a deletion, and whether it went */
static DWORD c_DeletePathnameOk(void)
{
    OFSTRUCT of;
    HFILE f = _lcreat("TK94DEL.TMP", 0);
    DWORD v;
    _lclose(f);
    v = (WORD)DeletePathname("TK94DEL.TMP");
    side("gone", OpenFile("TK94DEL.TMP", &of, OF_EXIST) == HFILE_ERROR);
    return v;
}
/* 0 taken or not: the old procedure, then it put back at once (no DOS
   call between: with 0 taken one would fault) */
static DWORD c_KernelDOSProc0(void)
{
    DWORD old = GetSetKernelDOSProc(0);
    DWORD back = GetSetKernelDOSProc(old);
    side("old set", old != 0);
    return back == old ? 1 : back == 0 ? 0 : 2;
}

#define KI 0x1F                         /* N F P L E: input */
#define KO 0x3F                         /* and R: output */
#define KGO 0x40                        /* G alone */
enum { RW, RD, RB, RP, RV };
static const struct {
    const char *name;
    DWORD (*fn)(void);
    BYTE kinds, ret;
} cases[] = {
    { "FindResourceN", c_FindResourceN, KI & ~1, RB },
    { "FindResourceT", c_FindResourceT, KI & ~1, RB },
    { "ProfBuf", c_ProfBuf, KO, RW },
    { "ProfSec", c_ProfSec, KI, RW },
    { "ProfNeg", c_ProfNeg, KGO, RW },
    { "ProfWrite", c_ProfWrite, KI, RW },
    { "OpenFileN", c_OpenFileN, KI, RW },
    { "OpenFileO", c_OpenFileO, KO, RW },
    { "OpenFileP", c_OpenFileP, KO, RW },
    { "LoadLibrary", c_LoadLibrary, KI, RW },
    { "LoadLibraryEmpty", c_LoadLibraryEmpty, 0x60, RW },
    { "LoadLibraryCtl", c_LoadLibraryCtl, KGO, RW },
    { "KAnsiNext", c_KAnsiNext, KI, RP },
    { "GetCodeInfo", c_GetCodeInfo, KO, RW },
    { "OpenPathname", c_OpenPathname, KI, RW },
    { "DeletePathname", c_DeletePathname, KI, RW },
    { "DeletePathnameOk", c_DeletePathnameOk, KGO, RW },
    { "KernelDOSProc0", c_KernelDOSProc0, KGO, RW },
    { 0 }
};

/* where a fault happened: "MODULE:segment", from TOOLHELP */
static void flt_line(void)
{
    GLOBALENTRY ge;
    MODULEENTRY me;
    out("FLT ");
    out(nm);
    out(" int ");
    outhex(flt_int);
    out(" in ");
    ge.dwSize = sizeof ge;
    me.dwSize = sizeof me;
    if (p_GlobalEntryHandle && p_GlobalEntryHandle(&ge, (HGLOBAL)LOWORD(GlobalHandle(flt_cs)))
        && p_ModuleFindHandle && p_ModuleFindHandle(&me, (HMODULE)ge.hOwner)) {
        out(me.szModule);
        out(":");
        outhex(ge.wData);
    } else {
        out("?");
        outhex(flt_cs);
        out(":");
        outhex(flt_ip);
    }
    out(flt_rec ? " recovered" : " not recovered");
    out(flt_n > 1 ? " (more than one)\r\n" : "\r\n");
}

static long refof(const char *name)
{
    WORD i;
    for (i = 0; ref[i].name; i++)
        if (same(ref[i].name, name))
            return ref[i].value;
    return -1;
}

/* WIN.INI [TK94] skip=: case names ("Name.K") separated by commas */
static char skip[2048], from[48];
static int explore, started;
static int listed(const char *list, const char *n)
{
    const char *p = list;
    while (*p) {
        int i = 0;
        while (n[i] && p[i] == n[i])
            i++;
        if (!n[i] && (p[i] == ',' || !p[i]))
            return 1;
        while (*p && *p != ',')
            p++;
        if (*p)
            p++;
    }
    return 0;
}

static int ci;
static HGLOBAL hdisc;

/* the real-mode interrupt table at linear 0, which the emulators let a
   NULL pointer reach (US27): saved, and put back after each N case */
static BYTE ivt[1024];
static BYTE FAR *ivt0;

static void ivt_check(void)
{
    WORD i, n = 0;
    for (i = 0; i < sizeof ivt; i++)
        if (ivt0[i] != ivt[i]) {
            ivt0[i] = ivt[i];
            n++;
        }
    if (n) {
        out("NULL ");
        out(nm);
        out(" wrote ");
        outhex(n);
        out(" bytes at 0:0\r\n");
    }
}
static DWORD rv;

static void run_case(void)
{
    char ok[56];
    WORD i;
    name_case(cases[ci].name, ck);
    for (i = 0; nm[i]; i++)
        ok[i] = nm[i];
    ok[i] = '.', ok[i + 1] = 'o', ok[i + 2] = 'k', ok[i + 3] = 0;
    if (!started) {
        if (!same(nm, from))
            return;
        started = 1;
    }
    if (listed(skip, nm) || (!explore && refof(ok) == 0)) {
        out("SKIP ");
        out(nm);
        out("\r\n");
        return;
    }
    out("RUN ");
    out(nm);
    out("\r\n");
    if (ck == KP) {
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DISCARDABLE, 64);
        WORD s = SELECTOROF(GlobalLock(h));
        GlobalUnlock(h);
        GlobalDiscard(h);
        hdisc = h;
        np_sel = s | 7;
        bad[KP] = (LPSTR)MAKELP(s, 0);
        side("lar", lar_ah(s));
    }
    /* R's block empty again: an earlier case may have written there (the
       emulators let a write through a code alias go; GetPrivateProfileString
       left "value", OpenFile an OFSTRUCT, for LoadLibraryEmpty.R to find) */
    if (ck == KR)
        for (i = 0; i < 0x200; i++)
            ((LPSTR)MAKELP(rsel, 0))[i] = 0;
    if (ck == KE)
        for (i = 0; i < 4; i++)         /* "abcd", no NUL in the block */
            ((LPSTR)MAKELP(esel, eoff))[i] = (char)('a' + i);
    flt_n = 0;
    armed = 1;
    if (Catch(cb) == 0) {
        rv = cases[ci].fn();
        armed = 0;
        obs(ok, 1);
        switch (cases[ci].ret) {
        case RW: obs(nm, LOWORD(rv)); break;
        case RB: obs(nm, rv != 0); break;
        case RD: obs(nm, LOWORD(rv)); side("hi", HIWORD(rv)); break;
        case RP:
            side("off", LOWORD(rv) - OFFSETOF(bad[ck]));
            side("sel", HIWORD(rv) == SELECTOROF(bad[ck]) ? 1 : HIWORD(rv) ? 2 : 0);
            break;
        }
    } else {
        armed = 0;
        obs(ok, 0);
    }
    if (ck == KN)
        ivt_check();
    if (ck == KF)
        side("lar", flar);
    if (flt_n)
        flt_line();
    if (hdisc) {
        np_sel = 0;
        GlobalFree(hdisc);
        hdisc = 0;
    }
    if (ck == KE) {
        side("e0", *(WORD FAR *)MAKELP(esel, eoff));
        side("e1", *(WORD FAR *)MAKELP(esel, eoff + 2));
    }
    if (ck == KG && cases[ci].fn == c_LoadLibraryEmpty)
        side("after", *(BYTE FAR *)MAKELP(endsel, lsl_(endsel)));
}

int __cdecl tmain(void)
{
    HGLOBAL he;
    HINSTANCE th = 0;
    OFSTRUCT of;
    WORD i;
    LPSTR env;

    hinst = (HINSTANCE)init_regs[5];
    WaitEvent(0);
    InitApp(hinst);
    out("TK94 start\r\n");

    /* GetTempDrive and the TEMP of the environment it read (logged, not
       compared: tests/tk94run.sh sets TEMP for one run) */
    {
        BYTE d = GetTempDrive(0);
        out("TEMPDRIVE ");
        outhex(d);
        out(" TEMP=");
        env = GetDOSEnvironment();
        while (env && *env) {
            if (env[0] == 'T' && env[1] == 'E' && env[2] == 'M' && env[3] == 'P' && env[4] == '=')
                out(env + 5);
            while (*env)
                env++;
            env++;
        }
        out("\r\n");
        obs("GetTempDrive is a letter", (d >= 'A' && d <= 'Z') || (d >= 'a' && d <= 'z'));
    }

    if (OpenFile("TOOLHELP.DLL", &of, OF_EXIST) != HFILE_ERROR)
        th = LoadLibrary("TOOLHELP.DLL");
    if (th > HINSTANCE_ERROR) {
        p_GlobalEntryHandle = (void FAR *)GetProcAddress(th, "GlobalEntryHandle");
        p_ModuleFindHandle = (void FAR *)GetProcAddress(th, "ModuleFindHandle");
    }
    flt_install();
    ivt0 = (BYTE FAR *)MAKELP((WORD)(DWORD)GetProcAddress(GetModuleHandle("KERNEL"), "__0000H"), 0);
    for (i = 0; i < sizeof ivt; i++)
        ivt[i] = ivt0[i];

    /* the bad pointers, as US27's */
    bad[KN] = NULL;
    he = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, 0x2000);
    esel = AllocSelector(SELECTOROF(GlobalLock(he)));
    SetSelectorLimit(esel, 0x1F);
    eoff = lsl_(esel) - 3;
    bad[KL] = (LPSTR)MAKELP(esel, 0x1000);
    bad[KE] = (LPSTR)MAKELP(esel, eoff);
    he = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, 0x400);
    rsel = SELECTOROF(GlobalLock(he));
    bad[KR] = (LPSTR)MAKELP(AllocDStoCSAlias(rsel), 0x10);
    /* a segment whose last byte is a NUL: "" at its end */
    he = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, 0x400);
    endsel = AllocSelector(SELECTOROF(GlobalLock(he)));
    SetSelectorLimit(endsel, 0x2F);
    obs("E limit ok", eoff + 3 < 0x1000);
    WritePrivateProfileString("s", "k", "value", ini);

    GetProfileString("TK94", "skip", "", skip, sizeof skip);
    explore = GetProfileInt("TK94", "explore", 0);
    GetProfileString("TK94", "from", "", from, sizeof from);
    started = !from[0];
    {
        int first = GetProfileInt("TK94", "first", 0);
        int last = GetProfileInt("TK94", "last", 32767);
        int kinds = GetProfileInt("TK94", "kinds", 127);
        for (ci = 0; cases[ci].name; ci++)
            if (ci >= first && ci <= last)
                for (ck = 0; ck < NKIND; ck++)
                    if (cases[ci].kinds & kinds & (1 << ck))
                        run_case();
    }

    flt_remove();
    out(failures ? "TK94 end, failures\r\n" : "TK94 end\r\n");
    return 0;
}
