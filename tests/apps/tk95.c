/*
 * tk95.c - what Win32s's W32SYS.DLL hands the task it starts for a Win32
 * program (ARCHITECTURE.md 12.20, 12.24): started from WIN.INI load= with
 * a Win32 program in run= (tests/win32s/w32sysobs.sh), it waits for a
 * task other than the shell's and its own (WIN32S.EXE's, module
 * W32SXXXX, which Win32s renames after the program: W32FW), then writes
 * C:\TK95.LOG:
 *   task HTASK hModule hInst name, and the module's file (as KERNEL has it)
 *   pdb5c: the 8 words at the task's PDB 5Ch (LoadModule's lpCmdShow
 *     block as KERNEL copies it: 2, nCmdShow, six words of Win32s's own)
 *   tail: the command tail at PDB 80h (its length, then the text)
 *   env: the environment's strings (PDB 2Ch)
 *   sel62: for the word at PDB 62h, a selector: its block's size and
 *     its first 64 bytes
 *   w32sys: W32SYS's usage and file
 * and ends. Values only, read from memory and with KERNEL's and TOOLHELP's
 * own calls; nothing of Win32s's code is looked at.
 */
#include <windows.h>
#include <toolhelp.h>

typedef BOOL (FAR PASCAL *P1)(void FAR *);

static HFILE lf;

static void put(LPCSTR s)
{
    _lwrite(lf, s, lstrlen(s));
}

static void hex(WORD v, int digits)
{
    char b[6];
    int i;
    for (i = digits - 1; i >= 0; i--) {
        b[i] = "0123456789ABCDEF"[v & 15];
        v >>= 4;
    }
    b[digits] = ' ';
    b[digits + 1] = 0;
    put(b);
}

/* LAR: whether sel is a usable selector */
static WORD sel_ok(WORD sel);
#pragma aux sel_ok = "xor ax, ax" "lar ax, dx" "jz l1" "xor ax, ax" "jmp l2" \
    "l1: mov ax, 1" "l2:" parm [dx] value [ax] modify exact [ax];

/* every task name seen while waiting (each once) */
static char seen[1024];
static void note(LPCSTR n)
{
    LPSTR p = seen;
    int l = lstrlen(n);
    while (*p) {
        if (!lstrcmp(p, n))
            return;
        p += lstrlen(p) + 1;
    }
    if ((p - seen) + l + 2 < (int)sizeof seen) {
        lstrcpy(p, n);
        p[l + 1] = 0;
    }
}

static BOOL dump(P1 tf, P1 tn)
{
    TASKENTRY te;
    BOOL more;
    int n;
    char path[144];
    te.dwSize = sizeof te;
    for (more = tf(&te), n = 0; more && n < 64; more = tn(&te), n++) {
        WORD pdb, i, s62;
        BYTE FAR *p;
        note(te.szModule);
        /* the Win32 program's task: WIN32S.EXE's module W32SXXXX, which
           Win32s names after the program once it has started (W32FW) */
        if (!lstrcmp(te.szModule, "PROGMAN") || !lstrcmp(te.szModule, "TK95"))
            continue;
        put("task ");
        hex((WORD)te.hTask, 4);
        hex((WORD)te.hModule, 4);
        hex((WORD)te.hInst, 4);
        put(te.szModule);
        put("\r\nfile ");
        if (GetModuleFileName((HINSTANCE)te.hInst, path, sizeof path))
            put(path);
        put("\r\n");
        pdb = *(WORD FAR *)MAKELP((WORD)te.hTask, 0x60);
        put("pdb ");
        hex(pdb, 4);
        put("\r\npdb5c: ");
        p = (BYTE FAR *)MAKELP(pdb, 0);
        for (i = 0; i < 8; i++)
            hex(*(WORD FAR *)(p + 0x5C + 2 * i), 4);
        put("\r\ntail: ");
        hex(p[0x80], 2);
        for (i = 0; i < p[0x80] && i < 127; i++) {
            char c[2];
            c[0] = p[0x81 + i] >= ' ' && p[0x81 + i] < 127 ? p[0x81 + i] : '.';
            c[1] = 0;
            put(c);
        }
        put("|\r\nenv:");
        {
            WORD es = *(WORD FAR *)(p + 0x2C);
            if (es && sel_ok(es)) {
                LPSTR e = (LPSTR)MAKELP(es, 0);
                for (i = 0; *e && i < 32; i++) {
                    put(" [");
                    put(e);
                    put("]");
                    e += lstrlen(e) + 1;
                }
            }
        }
        s62 = *(WORD FAR *)(p + 0x62);
        put("\r\nsel62: ");
        hex(s62, 4);
        if (s62 && sel_ok(s62)) {
            DWORD sz = GlobalSize((HGLOBAL)LOWORD(GlobalHandle(s62)));
            BYTE FAR *q = (BYTE FAR *)MAKELP(s62, 0);
            put("size ");
            hex(HIWORD(sz), 4);
            hex(LOWORD(sz), 4);
            put("\r\n  ");
            for (i = 0; i < 64; i++) {
                hex(q[i], 2);
                if ((i & 15) == 15)
                    put("\r\n  ");
            }
        }
        put("\r\n");
        return TRUE;
    }
    return FALSE;
}

int __cdecl __far tmain(void)
{
    DWORD t = GetTickCount();
    HINSTANCE th = LoadLibrary("TOOLHELP.DLL");
    OFSTRUCT of;
    P1 tf, tn;
    BOOL found = FALSE;

    lf = OpenFile("C:\\TK95.LOG", &of, OF_CREATE | OF_WRITE);
    if (lf == HFILE_ERROR)
        return 0;
    if ((UINT)th < 32) {
        put("no TOOLHELP\r\nend\r\n");
        _lclose(lf);
        return 0;
    }
    tf = (P1)GetProcAddress(th, "TaskFirst");
    tn = (P1)GetProcAddress(th, "TaskNext");
    /* up to 60 seconds for the Win32 program's task */
    while (!found && GetTickCount() - t < 60000) {
        found = dump(tf, tn);
        if (!found)
            Yield();
    }
    if (!found) {
        LPSTR p = seen;
        put("no Win32 task; seen:");
        for (; *p; p += lstrlen(p) + 1) {
            put(" ");
            put(p);
        }
        put("\r\n");
    }
    {
        HMODULE h = GetModuleHandle("W32SYS");
        char path[144];
        put("w32sys: ");
        if (h) {
            hex(GetModuleUsage(h), 4);
            if (GetModuleFileName(h, path, sizeof path))
                put(path);
        } else
            put("not loaded");
        put("\r\n");
    }
    put("end\r\n");
    _lclose(lf);
    return 0;
}
