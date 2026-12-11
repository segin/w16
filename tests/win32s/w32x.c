/*
 * w32x.c - W32X.EXE, a Win32 probe of Win32s's DLLs beyond KERNEL32,
 * USER32 and GDI32 (ARCHITECTURE.md 12.23a), called with real arguments:
 * LZ32 (a file read through LZOpenFile, LZRead, LZSeek; GetExpandedName),
 * VERSION (a 16-bit DLL's version information), ADVAPI32 (a key made,
 * given a value, read, deleted), WINMM (timeGetTime, the devices,
 * timeGetDevCaps, a one-shot timeSetEvent, mmioStringToFOURCC), COMDLG32
 * (GetOpenFileName's error for a wrong size), SHELL32 (FindExecutable),
 * OLECLI32 (a client document registered, renamed, saved, revoked) and
 * OLESVR32 (a server and a document registered and revoked, OLESVR
 * calling their Release methods).
 * C:\W32X.LOG gets a line each; C:\W32X.END when done. Values that differ
 * between machines (times, handles) are logged as "ok"/"bad".
 * Built by tests/win32s/w32xrun.sh.
 */
#define WIN32_LEAN_AND_MEAN               /* (OLE 1 here, not OLE 2) */
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <lzexpand.h>
#include <mmsystem.h>
#include <winver.h>
#include <ole.h>

UINT WINAPI mmsystemGetVersion(void);

static HANDLE lf;

/* OLESVR32's server and document: every method fails but Release, which
   counts (the argument counts are the methods', for __stdcall) */
static volatile LONG srv_rel, doc_rel;
static LONG CALLBACK m1(LPVOID a) { (void)a; return OLE_ERROR_GENERIC; }
static LONG CALLBACK m2(LPVOID a, LPVOID b) { (void)a; (void)b; return OLE_ERROR_GENERIC; }
static LONG CALLBACK m3(LPVOID a, LPVOID b, LPVOID c) { (void)a; (void)b; (void)c; return OLE_ERROR_GENERIC; }
static LONG CALLBACK m4(LPVOID a, LPVOID b, LPVOID c, LPVOID d) { (void)a; (void)b; (void)c; (void)d; return OLE_ERROR_GENERIC; }
static LONG CALLBACK m5(LPVOID a, LPVOID b, LPVOID c, LPVOID d, LPVOID e) { (void)a; (void)b; (void)c; (void)d; (void)e; return OLE_ERROR_GENERIC; }
static LONG CALLBACK m6(LPVOID a, LPVOID b, LPVOID c, LPVOID d, LPVOID e, LPVOID f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return OLE_ERROR_GENERIC; }
static LONG CALLBACK srv_release(LPVOID a) { (void)a; srv_rel++; return OLE_OK; }
static LONG CALLBACK doc_release(LPVOID a) { (void)a; doc_rel++; return OLE_OK; }
static FARPROC srv_vtbl[7] = { (FARPROC)m4, (FARPROC)m5, (FARPROC)m6, (FARPROC)m5,
                               (FARPROC)m1, (FARPROC)srv_release, (FARPROC)m2 };
static FARPROC doc_vtbl[8] = { (FARPROC)m1, (FARPROC)m1, (FARPROC)m3, (FARPROC)m2,
                               (FARPROC)m4, (FARPROC)doc_release, (FARPROC)m2, (FARPROC)m2 };
static FARPROC *srv_obj = srv_vtbl, *doc_obj = doc_vtbl;

static void pump_until(volatile LONG *v)
{
    DWORD t0 = GetTickCount();
    MSG m;
    while (!*v && GetTickCount() - t0 < 3000) {
        if (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
            DispatchMessageA(&m);
        else
            Sleep(10);
    }
}
static volatile LONG fired;

static void put(const char *s)
{
    DWORD n;
    WriteFile(lf, s, lstrlenA(s), &n, NULL);
}

static void line(const char *what, DWORD v)
{
    char b[96];
    wsprintfA(b, "%s %08lX\r\n", what, v);
    put(b);
}

static void text(const char *what, const char *s)
{
    put(what);
    put(" ");
    put(s);
    put("\r\n");
}

static void CALLBACK tick(UINT id, UINT msg, DWORD user, DWORD a, DWORD b)
{
    (void)id, (void)msg, (void)a, (void)b;
    fired = (LONG)user;
}

void w32xmain(void)
{
    char buf[260], name[260];
    DWORD n;
    HANDLE h;
    OFSTRUCT of;
    INT lz;

    lf = CreateFileA("C:\\W32X.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    put("W32X start\r\n");

#ifndef W32X_NOLZ
    /* LZ32: a file that is not compressed */
    h = CreateFileA("C:\\W32X.TXT", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    WriteFile(h, "hello, world", 12, &n, NULL);
    CloseHandle(h);
    lz = LZOpenFileA("C:\\W32X.TXT", &of, OF_READ);
    line("lz.open", lz >= 0);
    n = LZRead(lz, buf, 5);
    buf[5] = 0;
    line("lz.read", n);
    text("lz.data", buf);
    line("lz.seek", LZSeek(lz, 7, 0));
    n = LZRead(lz, buf, 5);
    buf[n < 6 ? n : 5] = 0;
    text("lz.data2", buf);
    LZClose(lz);
    line("lz.expname", GetExpandedNameA("C:\\W32X.TXT", name));
    text("lz.expname.name", name);
#endif

#ifndef W32X_NOVER
    /* VERSION: VER.DLL's own version information (16 bits) */
    GetSystemDirectoryA(buf, sizeof buf);
    lstrcatA(buf, "\\VER.DLL");
    {
        DWORD hnd = 0, size = GetFileVersionInfoSizeA(buf, &hnd);
        line("ver.size.nonzero", size != 0);
        if (size) {
            void *data = HeapAlloc(GetProcessHeap(), 0, size);
            VS_FIXEDFILEINFO *ffi;
            UINT len = 0;
            line("ver.info", GetFileVersionInfoA(buf, hnd, size, data));
            line("ver.query", VerQueryValueA(data, "\\", (void **)&ffi, &len));
            line("ver.signature", len ? ffi->dwSignature : 0);
        }
    }
#endif

    /* ADVAPI32: the registry */
    {
        HKEY k = 0;
        LONG cb = sizeof buf;
        line("reg.create", RegCreateKeyA(HKEY_CLASSES_ROOT, "W32XTest", &k));
        line("reg.set", RegSetValueA(k, NULL, REG_SZ, "hello", 5));
        line("reg.query", RegQueryValueA(k, NULL, buf, &cb));
        text("reg.value", buf);
        line("reg.close", RegCloseKey(k));
        line("reg.delete", RegDeleteKeyA(HKEY_CLASSES_ROOT, "W32XTest"));
        cb = sizeof buf;
        line("reg.gone", RegQueryValueA(HKEY_CLASSES_ROOT, "W32XTest", buf, &cb) != 0);
    }

    /* WINMM (W32X_NOMM: without it) */
#ifndef W32X_NOMM
    {
        DWORD t0 = timeGetTime();
        TIMECAPS tc;
        MSG m;
        UINT id;
        line("mm.time.ok", t0 != 0);
        line("mm.version", mmsystemGetVersion());
        line("mm.devcaps", timeGetDevCaps(&tc, sizeof tc));
        line("mm.devcaps.min.ok", tc.wPeriodMin >= 1 && tc.wPeriodMin <= 100);
        id = timeSetEvent(100, 10, tick, 0x1234, TIME_ONESHOT);
        line("mm.event.ok", id != 0);
        while (!fired && timeGetTime() - t0 < 3000) {
            if (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
                DispatchMessageA(&m);
            else
                Sleep(10);
        }
        line("mm.event.fired", (DWORD)fired);
        line("mm.fourcc", mmioStringToFOURCCA("WAVE", 0));
        line("mm.waveout.devs.ok", waveOutGetNumDevs() < 16);
    }
    {   /* the wide-character functions with real arguments */
        WCHAR wb[64];
        char ab[64];
        MMIOINFO mi;
        line("mmw.fourcc", mmioStringToFOURCCW(L"WAVE", 0));
        wb[0] = 0;
        line("mmw.errstr", mciGetErrorStringW(MCIERR_INVALID_DEVICE_ID, wb, 64));
        line("mmw.errstr.0", wb[0]);
        ab[0] = 0;
        line("mma.errstr", mciGetErrorStringA(MCIERR_INVALID_DEVICE_ID, ab, 64));
        line("mma.errstr.0", (BYTE)ab[0]);
        wb[0] = 0;
        line("mmw.string", mciSendStringW(L"sysinfo all quantity", wb, 64, NULL));
        line("mmw.string.0", wb[0]);
        ab[0] = 0;
        line("mma.string", mciSendStringA("sysinfo all quantity", ab, 64, NULL));
        line("mma.string.digit", ab[0] >= '0' && ab[0] <= '9');   /* (the count: each install's [mci]) */
        line("mmw.wavetext", waveOutGetErrorTextW(MMSYSERR_BADDEVICEID, wb, 64));
        {
            BYTE *q = (BYTE *)&mi;
            UINT k;
            for (k = 0; k < sizeof mi; k++)
                q[k] = 0;
        }
        line("mmw.open", (DWORD)(mmioOpenW(L"NOFILE.WAV", &mi, MMIO_READ) != 0));
        line("mmw.open.err", mi.wErrorRet);
        line("mmw.rename", mmioRenameW(L"NOFILE1.WAV", L"NOFILE2.WAV", NULL, 0));
    }
#endif

#ifndef W32X_NOCD
    /* COMDLG32: a wrong structure size */
    {
        OPENFILENAMEA o;
        BYTE *z = (BYTE *)&o;
        UINT i;
        for (i = 0; i < sizeof o; i++)  /* (no C library: no memset) */
            z[i] = 0;
        o.lStructSize = 1;
        line("cd.open", GetOpenFileNameA(&o));
        line("cd.error", CommDlgExtendedError());
    }
#endif

#ifndef W32X_NOSH
    /* SHELL32: the program for a .TXT file */
    line("sh.findexe.ok", (DWORD)FindExecutableA("C:\\W32X.TXT", NULL, buf) > 32);
#endif

#ifndef W32X_NOOLE
    {
        LHCLIENTDOC cd = 0;
        LHSERVER sv = 0;
        LHSERVERDOC sd = 0;
        LPOLEOBJECT ob = NULL;
        /* 1001h: 3.1's OLECLI; 2001h: OLE 2's, which the reference install has */
        line("ole.cli.version.ok", OleQueryClientVersion() == 0x1001 || OleQueryClientVersion() == 0x2001);
        line("ole.svr.version", OleQueryServerVersion());
        line("ole.cli.register", OleRegisterClientDoc("W32X", "W32X.DOC", 0, &cd));
        line("ole.cli.doc.ok", cd != 0);
        line("ole.cli.enum", OleEnumObjects(cd, &ob));
        line("ole.cli.enum.none", ob == NULL);
        line("ole.cli.rename", OleRenameClientDoc(cd, "W32X2.DOC"));
        line("ole.cli.saved", OleSavedClientDoc(cd));
        line("ole.cli.revoke", OleRevokeClientDoc(cd));
        line("ole.cli.revoke2", OleRevokeClientDoc(cd));
        line("ole.cli.fromclip", OleQueryCreateFromClip("StdFileEditing", olerender_draw, 0));
        /* the class must be in the registration database (3.1: else
           OLE_ERROR_CLASS, and a server handle of 0 hangs later calls) */
        line("ole.svr.class", RegSetValueA(HKEY_CLASSES_ROOT, "W32XSRV", REG_SZ, "W32X server", 11));
        line("ole.svr.class.server", RegSetValueA(HKEY_CLASSES_ROOT,
                                                  "W32XSRV\\protocol\\StdFileEditing\\server",
                                                  REG_SZ, "C:\\W32X.EXE", 11));
        line("ole.svr.register", OleRegisterServer("W32XSRV", (LPOLESERVER)&srv_obj, &sv,
                                                   GetModuleHandleA(NULL), OLE_SERVER_MULTI));
        line("ole.svr.ok", sv != 0);
        if (sv) {
            line("ole.svr.doc", OleRegisterServerDoc(sv, "W32XDOC", (LPOLESERVERDOC)&doc_obj, &sd));
            line("ole.svr.doc.ok", sd != 0);
            if (sd) {
                line("ole.svr.doc.revoke", OleRevokeServerDoc(sd));
                pump_until(&doc_rel);
                line("ole.svr.doc.released", (DWORD)doc_rel);
            }
            line("ole.svr.revoke", OleRevokeServer(sv));
            pump_until(&srv_rel);
            line("ole.svr.released", (DWORD)srv_rel);
        }
        line("ole.svr.class.del", RegDeleteKeyA(HKEY_CLASSES_ROOT, "W32XSRV"));
    }
#endif

    put("W32X end\r\n");
    CloseHandle(lf);
    CloseHandle(CreateFileA("C:\\W32X.END", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    ExitProcess(0);
}
