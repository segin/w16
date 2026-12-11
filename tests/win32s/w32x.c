/*
 * w32x.c - W32X.EXE, a Win32 probe of Win32s's DLLs beyond KERNEL32,
 * USER32 and GDI32 (ARCHITECTURE.md 12.23a), called with real arguments:
 * LZ32 (a file read through LZOpenFile, LZRead, LZSeek; GetExpandedName),
 * VERSION (a 16-bit DLL's version information), ADVAPI32 (a key made,
 * given a value, read, deleted), WINMM (timeGetTime, the devices,
 * timeGetDevCaps, a one-shot timeSetEvent, mmioStringToFOURCC), COMDLG32
 * (GetOpenFileName's error for a wrong size), SHELL32 (FindExecutable).
 * C:\W32X.LOG gets a line each; C:\W32X.END when done. Values that differ
 * between machines (times, handles) are logged as "ok"/"bad".
 * Built by tests/win32s/w32xrun.sh.
 */
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <lzexpand.h>
#include <mmsystem.h>
#include <winver.h>

UINT WINAPI mmsystemGetVersion(void);

static HANDLE lf;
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

    put("W32X end\r\n");
    CloseHandle(lf);
    CloseHandle(CreateFileA("C:\\W32X.END", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    ExitProcess(0);
}
