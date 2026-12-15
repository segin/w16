/**
 * @file tk101.c
 * @brief TK101: a metafile played into another metafile DC, record by
 *        record (16-bit GDI).
 *
 * W32RO found RICHED32's RTF picture of a static object one record longer
 * on w16 than on 3.1: OLE 2 plays the picture's metafile into RICHEDIT's
 * metafile DC, and 3.1's copy lacks the picture's first SetWindowOrg(0,0).
 * The playing is 16-bit GDI's, so this asks it directly: a metafile A
 * (SetWindowOrg 0,0; SetWindowExt 100,50; Rectangle) played into a new
 * metafile DC with PlayMetaFile, and with EnumMetaFile calling
 * PlayMetaFileRecord for each record, also after SaveDC and
 * IntersectClipRect as OLE's drawing does; each result's records logged
 * (function, parameters). Output: TK.LOG lines "TK101 <case> <records>".
 */
#include <windows.h>

extern void __cdecl log_write(const char FAR *buf, WORD len);

static void out(const char FAR *s)
{
    WORD n = 0;
    while (s[n])
        n++;
    log_write(s, n);
}

extern WORD __cdecl init_regs[7];
extern WORD FAR PASCAL K_WAITEVENT(WORD htask);
extern int FAR PASCAL U_INITAPP(WORD hinst);

/**
 * @brief A metafile's records logged and the metafile deleted.
 * @param what the case's name
 * @param h    the metafile
 */
static void mfdump(const char *what, HMETAFILE h)
{
    HGLOBAL g = GetMetaFileBits(h);
    const WORD FAR *p = (const WORD FAR *)GlobalLock(g);
    char b[40];
    DWORD at, size;
    out("TK101 ");
    out(what);
    if (!p) {
        out(" none\r\n");
        return;
    }
    size = *(const DWORD FAR *)(p + 3);
    at = p[1];                          /* (the header's words) */
    while (at + 3 <= size) {
        DWORD n = *(const DWORD FAR *)(p + at);
        WORD f = p[at + 2], i;
        wsprintf(b, " %X", f);
        out(b);
        for (i = 3; i < n && i < 8; i++) {
            wsprintf(b, ":%d", (int)p[at + i]);
            out(b);
        }
        if (!f || n < 3)
            break;
        at += n;
    }
    out("\r\n");
    GlobalUnlock(g);
    GlobalFree(g);
}

/** EnumMetaFile's procedure: every record played into the target DC. */
int FAR PASCAL __export __loadds enumproc(HDC dc, HANDLETABLE FAR *ht, METARECORD FAR *mr, int n, LPARAM l)
{
    (void)l;
    PlayMetaFileRecord(dc, ht, mr, n);
    return 1;
}

static HMETAFILE source(void)
{
    HDC d = CreateMetaFile(NULL);
    SetWindowOrg(d, 0, 0);
    SetWindowExt(d, 100, 50);
    Rectangle(d, 0, 0, 100, 50);
    return CloseMetaFile(d);
}

int __cdecl __far tmain(void)
{
    HINSTANCE inst = (HINSTANCE)init_regs[5];
    FARPROC proc;
    HMETAFILE a;
    HDC d;
    K_WAITEVENT(0);
    U_INITAPP((WORD)inst);
    proc = MakeProcInstance((FARPROC)enumproc, inst);
    a = source();
    {
        /* what a metafile DC answers (OLE 2 chooses how to play a picture
           by such answers) */
        char t[120];
        HDC m = CreateMetaFile(NULL);
        HDC s = GetDC(NULL);
        wsprintf(t, "TK101 mdc tech=%d mm=%d org=%lX ext=%lX bits=%d caps=%X screen tech=%d\r\n",
                 GetDeviceCaps(m, TECHNOLOGY), GetMapMode(m), GetWindowOrg(m), GetWindowExt(m),
                 GetDeviceCaps(m, BITSPIXEL), GetDeviceCaps(m, RASTERCAPS), GetDeviceCaps(s, TECHNOLOGY));
        out(t);
        ReleaseDC(NULL, s);
        /* what the calls OLE's drawing makes answer on a metafile DC */
        wsprintf(t, "TK101 mret org=%lX ext=%lX save=%d clip=%d mm=%d vorg=%lX vext=%lX\r\n",
                 SetWindowOrg(m, 0, 0), SetWindowExt(m, 1000, 500), SaveDC(m),
                 IntersectClipRect(m, 0, 0, 1000, 500), SetMapMode(m, MM_ANISOTROPIC),
                 SetViewportOrg(m, 0, 0), SetViewportExt(m, 100, 50));
        out(t);
        wsprintf(t, "TK101 mret2 restore=%d org2=%lX ext2=%lX worgex=%d sel=%X\r\n", RestoreDC(m, -1),
                 SetWindowOrg(m, 5, 6), SetWindowExt(m, 7, 8), (int)GetWindowOrg(m),
                 (UINT)SelectObject(m, GetStockObject(BLACK_PEN)));
        out(t);
        DeleteMetaFile(CloseMetaFile(m));
    }
    {
        HMETAFILE c = CopyMetaFile(a, NULL);
        mfdump("source", c);
    }
    d = CreateMetaFile(NULL);
    PlayMetaFile(d, a);
    mfdump("play", CloseMetaFile(d));
    d = CreateMetaFile(NULL);
    EnumMetaFile(d, a, (MFENUMPROC)proc, 0);
    mfdump("enum", CloseMetaFile(d));
    d = CreateMetaFile(NULL);
    SetWindowOrg(d, 0, 0);
    SetWindowExt(d, 1000, 500);
    SaveDC(d);
    IntersectClipRect(d, 0, 0, 1000, 500);
    EnumMetaFile(d, a, (MFENUMPROC)proc, 0);
    RestoreDC(d, -1);
    mfdump("ole", CloseMetaFile(d));
    d = CreateMetaFile(NULL);
    SetWindowOrg(d, 0, 0);
    SetWindowExt(d, 1000, 500);
    SaveDC(d);
    IntersectClipRect(d, 0, 0, 1000, 500);
    PlayMetaFile(d, a);
    RestoreDC(d, -1);
    mfdump("oleplay", CloseMetaFile(d));
    DeleteMetaFile(a);
    out("TK101 end\r\n");
    return 0;
}
