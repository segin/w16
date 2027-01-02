/* s8_share_b.c - Process B for two-process sharing and byte-range lock probing.
   Probes INT 21h AX=5C00h across 0x7FFFFF80..0x7FFFFFE2 on C:\S8_SHR.STG while
   Process A holds it open, and tests conflicting StgOpenStorage calls.
   Build: wcl -q -ml -zw -bt=windows -l=windows s8_share_b.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <dos.h>

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\S8_SHARE.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\S8_SHARE.LOG", 0);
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
static void check(LPCSTR name, int cond)
{
    if (cond) { g_pass++; log_fmt("  CHECK %-44s PASS\r\n", name); }
    else      { g_fail++; log_fmt("  CHECK %-44s FAIL\r\n", name); }
}

static int probe_lock_byte(HFILE hf, DWORD off)
{
    union REGS r;
    r.x.ax = 0x5C00;
    r.x.bx = (unsigned int)hf;
    r.x.cx = (unsigned int)(off >> 16);
    r.x.dx = (unsigned int)(off & 0xFFFF);
    r.x.si = 0;
    r.x.di = 1;
    intdos(&r, &r);
    if (r.x.cflag) return 1; /* locked by Process A! */
    /* Unlock immediately */
    r.x.ax = 0x5C01;
    r.x.bx = (unsigned int)hf;
    r.x.cx = (unsigned int)(off >> 16);
    r.x.dx = (unsigned int)(off & 0xFFFF);
    r.x.si = 0;
    r.x.di = 1;
    intdos(&r, &r);
    return 0;
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    HFILE hf;
    DWORD off;
    int nLocked = 0;
    LPSTORAGE stg = NULL;
    HRESULT hr1, hr2, hr3;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    CoInitialize(NULL);
    log_s("=== [B] PROBING LOCKS ON C:\\S8_SHR.STG (held DIR RW SX by A) ===\r\n");
    hf = _lopen("C:\\S8_SHR.STG", OF_READ | OF_SHARE_DENY_NONE);
    log_fmt("  _lopen(DENY_NONE) hf=%d\r\n", (int)hf);
    check("Other process can _lopen(DENY_NONE)", hf != HFILE_ERROR);
    if (hf != HFILE_ERROR) {
        log_s("  Locked bytes:");
        for (off = 0x7FFFFF80UL; off <= 0x7FFFFFE5UL; off++) {
            if (probe_lock_byte(hf, off)) {
                log_fmt(" 0x%08lX", off);
                nLocked++;
            }
        }
        log_fmt(" (total=%d)\r\n", nLocked);
        check("Exactly 4 lock bytes (93,A7,BB,CF)", nLocked == 4);
        _lclose(hf);
    }

    hr1 = StgOpenStorage("C:\\S8_SHR.STG", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, NULL, 0, &stg);
    if (stg) { stg->lpVtbl->Release(stg); stg = NULL; }
    hr2 = StgOpenStorage("C:\\S8_SHR.STG", NULL, STGM_READ | STGM_SHARE_DENY_NONE | STGM_TRANSACTED, NULL, 0, &stg);
    if (stg) { stg->lpVtbl->Release(stg); stg = NULL; }
    hr3 = StgOpenStorage("C:\\S8_SHR.STG", NULL, STGM_READ | STGM_SHARE_DENY_WRITE | STGM_PRIORITY, NULL, 0, &stg);
    if (stg) { stg->lpVtbl->Release(stg); stg = NULL; }
    log_fmt("  Open while A holds SX: R|SX=%08lX TX|R|SDN=%08lX PRI=%08lX\r\n", (DWORD)hr1, (DWORD)hr2, (DWORD)hr3);
    check("Conflicting R|SX -> STG_E_SHAREVIOLATION", (DWORD)hr1 == (DWORD)STG_E_SHAREVIOLATION);
    check("Conflicting TX|R|SDN -> SHAREVIOLATION", (DWORD)hr2 == (DWORD)STG_E_SHAREVIOLATION);

    CoUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
