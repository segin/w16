/**
 * @file tk102.c
 * @brief TK102, a probe of KERNEL behaviour a review questioned (the kernel
 *        audit of 2026-12-09): run as the shell on Windows 3.1 (KRNL386 and
 *        KRNL286) and on w16, its TK.LOG lines (OBS name=value) compared.
 *   ini.*      GetPrivateProfileString with no section (and no key) on
 *              C:\TK102.INI ([one] a=1, [two] b=2, [three]), the answer and
 *              the buffer ('|' for each NUL); GetProfileString likewise
 *   gflags.*   GlobalFlags of 0, of 1234h, of a freed handle
 *   lock.*     a moveable block locked 300 times: GlobalFlags' count, then
 *              after one GlobalUnlock, after 299 more
 *   realloc.*  GlobalReAlloc of a locked moveable block to 100000 bytes,
 *              with GMEM_MOVEABLE and without
 *   gfree.*    GlobalFree of 1234h and of a freed handle
 *   winexec.*  WinExec("") and WinExec("   ")
 */
#include <windows.h>
#define TK_REF "tk102ref.h"
#include "tklog.h"

/**
 * @brief A buffer's first bytes as text, '|' for NUL.
 * @param name the observation's name @param b the buffer @param n bytes
 */
static void obs_buf(const char *name, const char *b, int n)
{
    char t[200];
    int i;
    for (i = 0; i < n && i < (int)sizeof t - 1; i++)
        t[i] = b[i] ? b[i] : '|';
    t[i] = 0;
    obs_str(name, t);
}

int __cdecl tmain(void)
{
    char buf[128];
    int r, i;
    HGLOBAL h, h2;
    {
        HFILE f = _lcreat("C:\\TK102.INI", 0);
        static const char ini[] = "[one]\r\na=1\r\n[two]\r\nb=2\r\n[three]\r\n";
        _lwrite(f, ini, sizeof ini - 1);
        _lclose(f);
    }
    for (i = 0; i < (int)sizeof buf; i++)
        buf[i] = 'x';
    r = GetPrivateProfileString(NULL, NULL, "dflt", buf, 64, "C:\\TK102.INI");
    obs("ini.nosec.ret", r);
    obs_buf("ini.nosec.buf", buf, 24);
    for (i = 0; i < (int)sizeof buf; i++)
        buf[i] = 'x';
    r = GetPrivateProfileString(NULL, "a", "dflt", buf, 64, "C:\\TK102.INI");
    obs("ini.nosec.key.ret", r);
    obs_buf("ini.nosec.key.buf", buf, 12);
    for (i = 0; i < (int)sizeof buf; i++)
        buf[i] = 'x';
    r = GetPrivateProfileString(NULL, NULL, "dflt", buf, 8, "C:\\TK102.INI");
    obs("ini.nosec.small.ret", r);
    obs_buf("ini.nosec.small.buf", buf, 10);
    for (i = 0; i < (int)sizeof buf; i++)
        buf[i] = 'x';
    r = GetProfileString(NULL, NULL, "dflt", buf, 16);
    obs("ini.win.nosec.ret", r);
    obs_buf("ini.win.nosec.buf", buf, 18);

    obs("gflags.zero", GlobalFlags(0));
    obs("gflags.1234", GlobalFlags((HGLOBAL)0x1234));
    h = GlobalAlloc(GMEM_MOVEABLE, 64);
    GlobalFree(h);
    obs("gflags.freed", GlobalFlags(h));
    obs("gfree.1234", (WORD)GlobalFree((HGLOBAL)0x1234));
    obs("gfree.freed", (WORD)GlobalFree(h) == (WORD)h ? 1 : (WORD)GlobalFree(h) == 0 ? 0 : 2);

    h = GlobalAlloc(GMEM_MOVEABLE, 64);
    for (i = 0; i < 300; i++)
        GlobalLock(h);
    obs("lock.300", GlobalFlags(h) & 0xFF);
    GlobalUnlock(h);
    obs("lock.299", GlobalFlags(h) & 0xFF);
    for (i = 0; i < 299; i++)
        GlobalUnlock(h);
    obs("lock.0", GlobalFlags(h) & 0xFF);
    GlobalFree(h);

    h = GlobalAlloc(GMEM_MOVEABLE, 64);
    GlobalLock(h);
    h2 = GlobalReAlloc(h, 100000L, GMEM_MOVEABLE);
    obs("realloc.locked.moveable", h2 ? (h2 == h ? 1 : 2) : 0);
    obs("realloc.locked.moveable.size", h2 ? (WORD)(GlobalSize(h2) >> 4) : 0);
    h2 = GlobalReAlloc(h, 200000L, 0);
    obs("realloc.locked.plain", h2 ? (h2 == h ? 1 : 2) : 0);
    GlobalUnlock(h);
    GlobalFree(h);

    obs("winexec.empty", WinExec("", SW_SHOWNORMAL));
    obs("winexec.blanks", WinExec("   ", SW_SHOWNORMAL));
    out("TK102 done\r\n");
    return 0;
}
