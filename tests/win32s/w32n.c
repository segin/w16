/*
 * w32n.c - W32N.EXE, a Win32 probe of which names a DLL exports, found
 * at run time (ARCHITECTURE.md 12.23a): for each line "DLL NAME" of
 * C:\W32N.TXT, GetProcAddress, nothing called; C:\W32N.LOG gets "DLL NAME
 * present" or "absent" (or "noload" for a DLL that does not load), and
 * "W32N end". For the DLLs with no import library to list them (Win32s's
 * CRTDLL): the candidates are the documented names of the API.
 */
#include <windows.h>

static HANDLE out;

static void put(const char *s)
{
    DWORD n;
    WriteFile(out, s, lstrlenA(s), &n, NULL);
}

void w32nmain(void)
{
    HANDLE in = CreateFileA("C:\\W32N.TXT", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    static char buf[65536];
    char dll[64], name[128], last[64];
    HMODULE h = 0;
    DWORD n = 0;
    char *p, *e;
    out = CreateFileA("C:\\W32N.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (in == INVALID_HANDLE_VALUE) {
        put("no C:\\W32N.TXT\r\n");
        CloseHandle(out);
        return;
    }
    ReadFile(in, buf, sizeof buf - 1, &n, NULL);
    CloseHandle(in);
    buf[n] = 0;
    last[0] = 0;
    for (p = buf; *p; p = e) {
        int k = 0, j = 0;
        for (e = p; *e && *e != '\n'; e++)
            ;
        if (*e)
            *e++ = 0;
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p || *p == '#' || *p == '\r')
            continue;
        while (*p && *p != ' ' && *p != '\t' && k < 63)
            dll[k++] = *p++;
        dll[k] = 0;
        while (*p == ' ' || *p == '\t')
            p++;
        while (*p && *p != '\r' && *p != ' ' && j < 127)
            name[j++] = *p++;
        name[j] = 0;
        if (!name[0])
            continue;
        if (lstrcmpiA(dll, last)) {
            lstrcpyA(last, dll);
            h = LoadLibraryA(dll);
        }
        put(dll);
        put(" ");
        put(name);
        put(!h ? " noload\r\n" : GetProcAddress(h, name) ? " present\r\n" : " absent\r\n");
    }
    put("W32N end\r\n");
    CloseHandle(out);
}
