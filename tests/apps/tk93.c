/*
 * tk93.c - KERNEL behaviour that fixes to w16's KERNEL could change,
 * observed on Windows 3.1 (tests/tk93ref.sh) first. Sections
 * ("== name"):
 *  - "alias": AllocCStoDSAlias of a 128K block: the alias's limit, and
 *    whether FreeSelector of such an alias frees the selector after it
 *    too (one taken by another alias).
 *  - "nullsel": selector 0 in GetSelectorBase, GetSelectorLimit,
 *    SetSelectorBase and SetSelectorLimit: do they reach LDT slot 0
 *    (selector 0007h), as other selectors' TI and RPL bits are ignored?
 *    (Each change is put back at once.)
 *  - "tdb": GetAppCompatFlags and SetTaskSignalProc given a global block
 *    that is not a task: is its word 4Eh read, its 2Ah written?
 *  - "atomlong": AddAtom of "#" and digits longer than 255 characters,
 *    and of such a string with a letter at its end.
 *  - "atomcount": one atom added 65537 times and deleted once: is it
 *    still there (the use count wrapped at 16 bits, or not)?
 * Runs in make test (tests/run-tests.sh); the reference run:
 * tests/tk93ref.sh.
 */
#include <windows.h>

#define TK_REF "tk93ref.h"
#define TK_REF286 "tk93ref286.h"
#include "tklog.h"

/* not in win16.h (tk93.lnk imports the last two by ordinal) */
UINT WINAPI AllocCStoDSAlias(UINT);
DWORD WINAPI GetAppCompatFlags(HTASK);                  /* KERNEL.354 */
DWORD WINAPI SetTaskSignalProc(HTASK, DWORD);           /* KERNEL.38 */

static WORD lar_ok(WORD sel);
#pragma aux lar_ok = "xor ax, ax" "lar ax, dx" "jz l1" "xor ax, ax" "jmp l2" \
    "l1: mov ax, 1" "l2:" parm [dx] value [ax] modify exact [ax];

static void cli(void);
#pragma aux cli = "cli";
static void sti(void);
#pragma aux sti = "sti";

static void step(const char *name)
{
    out("== ");
    out(name);
    out("\r\n");
}

#define NALIAS 24

static void alias_case(void)
{
    WORD s, a[NALIAS], i, j, n = 0, found = 0;
    DWORD lim;
    HGLOBAL h;
    step("alias");
    h = GlobalAlloc(GMEM_FIXED, 0x20000L);
    s = (WORD)HIWORD(GlobalHandle(h));
    if (!s) {
        obs("alias block", 0);
        return;
    }
    a[0] = AllocCStoDSAlias(s);
    n = a[0] ? 1 : 0;
    lim = a[0] ? GetSelectorLimit(a[0]) : 0;
    obs("alias limit high", HIWORD(lim));
    obs("alias limit low", LOWORD(lim));
    while (n < NALIAS && (a[n] = AllocCStoDSAlias(s)) != 0)
        n++;
    /* an alias with another alias right after it (8 apart) */
    for (i = 0; i < n && !found; i++)
        for (j = 0; j < n; j++)
            if (a[j] == a[i] + 8) {
                FreeSelector(a[i]);
                obs("alias freed: the next one still there", lar_ok(a[j]));
                a[i] = 0;
                found = 1;
                break;
            }
    if (!found)
        obs_env("alias no neighbours", n);
    for (i = 0; i < n; i++)
        if (a[i] && (found ? lar_ok(a[i]) : 1))
            FreeSelector(a[i]);
    GlobalFree(h);
}

static void nullsel_case(void)
{
    DWORD b7, b0, l7, l0;
    step("nullsel");
    b7 = GetSelectorBase(7);
    b0 = GetSelectorBase(0);
    l7 = GetSelectorLimit(7);
    l0 = GetSelectorLimit(0);
    obs("slot 0 readable", lar_ok(7));
    obs("GetSelectorBase(0) = GetSelectorBase(7)", b0 == b7);
    obs("GetSelectorLimit(0) = GetSelectorLimit(7)", l0 == l7);
    obs("GetSelectorLimit(0) high", HIWORD(l0));
    obs("GetSelectorLimit(0) low", LOWORD(l0));
    cli();
    /* (whether 0007h changes is the DPMI host's to allow: HDPMI16
       refuses, 3.1's DOSX and WIN386 let it; not compared) */
    obs("SetSelectorBase(0)", SetSelectorBase(0, b7 + 0x100));
    l0 = GetSelectorBase(7);
    SetSelectorBase(7, b7);
    sti();
    obs_env("SetSelectorBase(0) moved 0007h", l0 != b7);
    cli();
    SetSelectorLimit(0, l7 ^ 0x10);
    l0 = GetSelectorLimit(7);
    SetSelectorLimit(7, l7);
    sti();
    obs_env("SetSelectorLimit(0) changed 0007h", l0 != l7);
}

static void tdb_case(void)
{
    HGLOBAL h = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, 0x100);
    WORD s = (WORD)HIWORD(GlobalHandle(h));
    DWORD r;
    step("tdb");
    if (!s)
        return;
    *(DWORD FAR *)MAKELP(s, 0x4E) = 0x56781234L;
    *(DWORD FAR *)MAKELP(s, 0x2A) = 0x22221111L;
    r = GetAppCompatFlags((HTASK)s);
    obs("GetAppCompatFlags(block) low", LOWORD(r));
    obs("GetAppCompatFlags(block) high", HIWORD(r));
    r = SetTaskSignalProc((HTASK)s, 0xAABBCCDDL);
    obs("SetTaskSignalProc(block) low", LOWORD(r));
    obs("SetTaskSignalProc(block) high", HIWORD(r));
    obs("SetTaskSignalProc(block) 2Ah", *(WORD FAR *)MAKELP(s, 0x2A));
    obs("SetTaskSignalProc(block) 2Ch", *(WORD FAR *)MAKELP(s, 0x2C));
    GlobalFree(h);
}

static char lng[320];

static WORD atom_of(WORD zeros, const char *tail)
{
    WORD n = 0, i;
    lng[n++] = '#';
    for (i = 0; i < zeros; i++)
        lng[n++] = '0';
    while (*tail)
        lng[n++] = *tail++;
    lng[n] = 0;
    return AddAtom(lng);
}

static void atomlong_case(void)
{
    step("atomlong");
    obs("AddAtom # 300 zeros 5", atom_of(300, "5"));
    obs("AddAtom # 255 zeros 5", atom_of(255, "5"));
    obs("AddAtom # 254 zeros 5", atom_of(254, "5"));
    obs("AddAtom # 254 zeros 5X", atom_of(254, "5X"));
    obs("AddAtom # 300 zeros 5X", atom_of(300, "5X"));
}

static void atomcount_case(void)
{
    ATOM a;
    DWORD i;
    step("atomcount");
    a = AddAtom("TK93CNT");
    for (i = 0; i < 65536L; i++)
        AddAtom("TK93CNT");
    DeleteAtom(a);
    obs("65537 adds, 1 delete: still there", FindAtom("TK93CNT") != 0);
    for (i = 0; i < 70000L && FindAtom("TK93CNT"); i++)
        DeleteAtom(a);
}

int __cdecl tmain(void)
{
    out("TK93 start\r\n");
    alias_case();
    nullsel_case();
    tdb_case();
    atomlong_case();
    atomcount_case();
    out("TK93 done\r\n");
    return failures;
}
