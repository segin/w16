/* p3_nole.c - Non-OLE program using ONLY USER's clipboard APIs.
   Enumerates formats put on clipboard by p3_clip.exe, triggers delayed rendering
   with GetClipboardData, saves "DataObject" bytes to C:\P3_DOBJ.BIN, then puts
   plain CF_TEXT "FROM_USER" on the clipboard.
   Build: wcl -q -ml -zw -bt=windows -l=windows p3_nole.c
*/
#include <windows.h>

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P3_CLIP.LOG", OF_READWRITE | OF_SHARE_DENY_NONE);
    if (hf == HFILE_ERROR) return;
    _llseek(hf, 0, 2);
    _lwrite(hf, s, lstrlen(s));
    _lclose(hf);
}
static void log_fmt(LPCSTR fmt, ...)
{
    static char buf[256];
    wvsprintf(buf, fmt, (LPCSTR)(&fmt + 1));
    log_s(buf);
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    UINT cf = 0, cfDO;
    char nm[64];
    HANDLE h;
    HGLOBAL hg;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    cfDO = RegisterClipboardFormat("DataObject");
    if (OpenClipboard(NULL)) {
        log_s("  [NOLE] EnumClipboardFormats:\r\n");
        while ((cf = EnumClipboardFormats(cf)) != 0) {
            nm[0] = 0;
            if (cf >= 0xC000) GetClipboardFormatName(cf, nm, sizeof(nm));
            else wsprintf(nm, "STD_%u", cf);
            h = GetClipboardData(cf);
            log_fmt("    cf=%u (%s) h=(VAR)%04X", cf, (LPSTR)nm, (UINT)h);
            if (h && cf == CF_TEXT) {
                log_fmt(" val='%s'", (LPSTR)GlobalLock(h));
                GlobalUnlock(h);
            } else if (h && cf == cfDO) {
                DWORD sz = GlobalSize(h);
                LPBYTE pb = (LPBYTE)GlobalLock(h);
                HFILE hf = _lcreat("C:\\P3_DOBJ.BIN", 0);
                if (hf != HFILE_ERROR) { _lwrite(hf, pb, (UINT)sz); _lclose(hf); }
                log_fmt(" saved %lu B to P3_DOBJ.BIN", sz);
                GlobalUnlock(h);
            }
            log_s("\r\n");
        }
        /* Replace clipboard with plain USER CF_TEXT */
        EmptyClipboard();
        hg = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, 16);
        lstrcpy(GlobalLock(hg), "FROM_USER");
        GlobalUnlock(hg);
        SetClipboardData(CF_TEXT, hg);
        CloseClipboard();
    }
    _lclose(_lcreat("C:\\P3_NOLE.OK", 0));
    return 0;
}
