/* s8_share_a.c - Process A for two-process sharing and byte-range lock probing.
   Opens C:\S8_SHR.STG in SHARE_EXCLUSIVE (then PRIORITY), launches s8_share_b.exe
   to probe INT 21h AX=5C00h locks across 0x7FFFFF80..0x7FFFFFE2 and test opens.
   Build: wcl -q -ml -zw -bt=windows -l=windows s8_share_a.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\S8_SHARE.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\S8_SHARE.LOG", 0);
    if (hf == HFILE_ERROR) return;
    _llseek(hf, 0, 2);
    _lwrite(hf, s, lstrlen(s));
    _lclose(hf);
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    LPSTORAGE stg = NULL;
    DWORD t0;
    MSG msg;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    _lclose(_lcreat("C:\\S8_SHARE.LOG", 0));
    CoInitialize(NULL);

    /* Create and hold C:\S8_SHR.STG open in DIRECT RW SHARE_EXCLUSIVE */
    if (StgCreateDocfile("C:\\S8_SHR.STG", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_DIRECT, 0, &stg) == 0 && stg) {
        log_s("[A] Holding C:\\S8_SHR.STG open (DIR RW SX)\r\n");
        WinExec("C:\\S8_SHRB.EXE", SW_SHOWNORMAL);
        t0 = GetTickCount();
        while ((GetTickCount() - t0) < 4000UL) {
            if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessage(&msg); }
            else Yield();
        }
        stg->lpVtbl->Release(stg);
        stg = NULL;
        log_s("[A] Released SX\r\n");
    }

    CoUninitialize();
    return 0;
}
