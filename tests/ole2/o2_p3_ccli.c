/* p3_ccli.c - Second OLE task calling OleGetClipboard while p3_clip.exe owns it.
   Build: wcl -q -ml -zw -bt=windows -l=windows p3_ccli.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>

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
    LPDATAOBJECT pdo = NULL;
    FORMATETC fe = { CF_TEXT, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM med;
    HRESULT hr;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    SetMessageQueue(96);
    OleInitialize(NULL);
    hr = OleGetClipboard(&pdo);
    log_fmt("  [CCLI] OleGetClipboard hr=%08lX ptr=(VAR)%08lX\r\n", (DWORD)hr, (DWORD)pdo);
    if (hr == 0 && pdo) {
        med.tymed = 0;
        hr = pdo->lpVtbl->GetData(pdo, &fe, &med);
        if (hr == 0 && med.tymed == TYMED_HGLOBAL) {
            log_fmt("  [CCLI] GetData(CF_TEXT)='%s'\r\n", (LPSTR)GlobalLock(med.hGlobal));
            GlobalUnlock(med.hGlobal);
            GlobalFree(med.hGlobal);
        }
        pdo->lpVtbl->Release(pdo);
    }
    OleUninitialize();
    _lclose(_lcreat("C:\\P3_CCLI.OK", 0));
    return 0;
}
