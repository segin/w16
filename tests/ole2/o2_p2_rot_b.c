/* p2_rot_b.c - Process B for Part 2 ROT cross-task test.
   Queries A's ROT entries (IsRunning, GetObject, GetTimeOfLastChange, ROT32_*),
   registers C:\P2_CRASH.TST, and exits WITHOUT calling Revoke or OleUninitialize.
   Build: wcl -q -ml -zw -bt=windows -l=windows p2_rot_b.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

typedef HRESULT (FAR PASCAL *PFN_ROT32_GETOBJ)(LPCSTR, LPUNKNOWN FAR*);
typedef HRESULT (FAR PASCAL *PFN_ROT32_ISRUN)(LPCSTR);
typedef HRESULT (FAR PASCAL *PFN_ROT32_GETTIME)(LPCSTR, FILETIME FAR*);

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P2_BCROT.LOG", OF_READWRITE);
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

static const GUID II_Unk = {0x0000L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static DWORD g_refs = 1;
static HRESULT STDMETHODCALLTYPE __loadds bu_qi(IUnknown FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r, &II_Unk, 16) == 0) { *pp = p; g_refs++; return NOERROR; }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG STDMETHODCALLTYPE __loadds bu_ar(IUnknown FAR* p) { (void)p; return ++g_refs; }
static ULONG STDMETHODCALLTYPE __loadds bu_rl(IUnknown FAR* p) { (void)p; return --g_refs; }
static IUnknownVtbl g_buv = { bu_qi, bu_ar, bu_rl };
static IUnknown g_bu = { &g_buv };

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    LPRUNNINGOBJECTTABLE prot = NULL;
    LPMONIKER pmk1 = NULL, pmkNo = NULL, pmkCrash = NULL;
    LPUNKNOWN punk = NULL;
    FILETIME ft;
    DWORD regCrash = 0;
    HRESULT hr1, hr2, hr3, hr4;
    HINSTANCE hOle2;
    PFN_ROT32_GETOBJ pR32Get;
    PFN_ROT32_ISRUN  pR32Run;
    PFN_ROT32_GETTIME pR32Time;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    OleInitialize(NULL);
    GetRunningObjectTable(0, &prot);
    CreateFileMoniker("C:\\P2_ROT1.TST", &pmk1);
    CreateFileMoniker("C:\\P2_NOPE.TST", &pmkNo);

    hr1 = prot->lpVtbl->IsRunning(prot, pmk1);
    hr2 = prot->lpVtbl->IsRunning(prot, pmkNo);
    hr3 = prot->lpVtbl->GetObject(prot, pmk1, &punk);
    if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }
    ft.dwLowDateTime = 0; ft.dwHighDateTime = 0;
    hr4 = prot->lpVtbl->GetTimeOfLastChange(prot, pmk1, &ft);
    log_fmt("  [B] IsRunning(ROT1)=%08lX (NOPE)=%08lX GetObject=%08lX GetTime=%08lX(%lu)\r\n",
            (DWORD)hr1, (DWORD)hr2, (DWORD)hr3, (DWORD)hr4, ft.dwLowDateTime);

    /* Test ROT32_* exports (99, 119, 163) */
    hOle2 = GetModuleHandle("OLE2");
    pR32Get  = (PFN_ROT32_GETOBJ)GetProcAddress(hOle2, MAKEINTRESOURCE(99));
    pR32Run  = (PFN_ROT32_ISRUN)GetProcAddress(hOle2, MAKEINTRESOURCE(119));
    pR32Time = (PFN_ROT32_GETTIME)GetProcAddress(hOle2, MAKEINTRESOURCE(163));
    hr1 = pR32Run("C:\\P2_ROT1.TST");
    hr2 = pR32Get("C:\\P2_ROT1.TST", &punk);
    if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }
    ft.dwLowDateTime = 0;
    hr3 = pR32Time("C:\\P2_ROT1.TST", &ft);
    log_fmt("  [B] ROT32 IsRun=%08lX GetObj=%08lX GetTime=%08lX(%lu)\r\n",
            (DWORD)hr1, (DWORD)hr2, (DWORD)hr3, ft.dwLowDateTime);

    /* Register C:\P2_CRASH.TST and exit WITHOUT Revoke or OleUninitialize */
    CreateFileMoniker("C:\\P2_CRASH.TST", &pmkCrash);
    hr1 = prot->lpVtbl->Register(prot, 0, &g_bu, pmkCrash, &regCrash);
    log_fmt("  [B] Registered P2_CRASH hr=%08lX, exiting WITHOUT Revoke\r\n", (DWORD)hr1);
    pmk1->lpVtbl->Release(pmk1);
    pmkNo->lpVtbl->Release(pmkNo);
    pmkCrash->lpVtbl->Release(pmkCrash);
    prot->lpVtbl->Release(prot);

    _lclose(_lcreat("C:\\P2_ROTB.OK", 0));
    return 0; /* intentionally skip Revoke & OleUninitialize */
}
