/**
 * @file o2_p2_weak.c
 * @brief When an object that is registered weakly is let go: this program
 *        registers one, a second copy of it gets it four times, and the count
 *        of references is logged as it changes. Then the same with a strong
 *        registration.
 */
#include "o2_mk.h"

typedef struct OBJ { IUnknownVtbl FAR *v; DWORD refs; } OBJ;
static HRESULT STDMETHODCALLTYPE __loadds obj_query(IUnknown FAR *p, REFIID r, LPVOID FAR *pp)
{
    *pp = NULL;
    if (_fmemcmp(r, &I_unk, 16)) return ResultFromScode(E_NOINTERFACE);
    ((OBJ FAR *)p)->refs++;
    *pp = p;
    return NOERROR;
}
static ULONG STDMETHODCALLTYPE __loadds obj_addref(IUnknown FAR *p) { return ++((OBJ FAR *)p)->refs; }
static ULONG STDMETHODCALLTYPE __loadds obj_release(IUnknown FAR *p) { return --((OBJ FAR *)p)->refs; }
static IUnknownVtbl obj_v = { obj_query, obj_addref, obj_release };
static OBJ one = { &obj_v, 1 };

/** @brief Handles messages for a while, and logs the object's count when it changes. */
static void wait(DWORD ms)
{
    static DWORD last = 99;
    DWORD t = GetTickCount();
    MSG msg;
    while (GetTickCount() - t < ms) {
        if (one.refs != last && log_name[6] == 'W') { last = one.refs; out(" %ld", last); }
        if (PeekMessage(&msg, 0, 0, 0, PM_REMOVE)) DispatchMessage(&msg);
    }
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    LPRUNNINGOBJECTTABLE rot;
    LPMONIKER m;
    LPUNKNOWN u;
    DWORD reg;
    int i;
    (void)inst, (void)prev, (void)show;
    OleInitialize(NULL);
    GetRunningObjectTable(0, &rot);
    m = make("FC:\\WEAK");
    if (*cmd) {                         /* the copy */
        log_name = "C:\\P2_COPY.LOG";
        for (i = 0; i < 4; i++) {
            u = NULL;
            out("get %lx\r\n", GetScode(rot->lpVtbl->GetObject(rot, m, &u)));
            wait(300);
            if (u) u->lpVtbl->Release(u);
            wait(300);
        }
        flush();
        OleUninitialize();
        return 0;
    }
    log_name = "C:\\P2_WEAK.LOG";
    for (i = 0; i < 2; i++) {
        out("flags %d refs", i);
        rot->lpVtbl->Register(rot, i, (LPUNKNOWN)&one, m, &reg);
        WinExec("C:\\T.EXE copy", SW_SHOWNOACTIVATE);
        wait(5000);
        out("\r\nrunning %lx", GetScode(rot->lpVtbl->IsRunning(rot, m)));
        u = NULL;
        out(" get %lx", GetScode(rot->lpVtbl->GetObject(rot, m, &u)));
        out(" refs %ld", one.refs);
        if (u) u->lpVtbl->Release(u);
        rot->lpVtbl->Revoke(rot, reg);
        out(" revoked %ld\r\n", one.refs);
        flush();
    }
    out("DONE\r\n");
    flush();
    OleUninitialize();
    return 0;
}
