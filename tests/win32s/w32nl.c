/*
 * w32nl.c - W32NL.EXE, a Win32 probe of Win32s's locales (KERNEL32's NLS;
 * ARCHITECTURE.md 12.23a): which LCIDs IsValidLocale takes (every
 * primary and sub-language of 0400h..2FFFh), the defaults, and for each
 * valid one every value GetLocaleInfoA gives with LOCALE_NOUSEROVERRIDE
 * (types 1..7Fh and 1000h..101Fh), and dates and times formatted in it.
 * C:\W32NL.LOG: "valid LCID", then "LCID TYPE [value]" lines.
 */
#include <windows.h>

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

static HANDLE out;
static char ob[8192];
static int on;

static void flush(void)
{
    DWORD n;
    WriteFile(out, ob, on, &n, NULL);
    on = 0;
}

static void put(const char *s)
{
    int n = lstrlenA(s);
    if (on + n > (int)sizeof ob)
        flush();
    CopyMemory(ob + on, s, n);
    on += n;
}

/* a value with its bytes above 126 and below 32 shown \xNN */
static void val(DWORD lcid, DWORD type, const char *s, int n)
{
    char b[600];
    int k = wsprintfA(b, "%04lX %04lX [", lcid, type), i;
    for (i = 0; i < n && k < 560; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 32 || c > 126 || c == '\\')
            k += wsprintfA(b + k, "\\x%02X", c);
        else
            b[k++] = (char)c;
    }
    b[k++] = ']';
    b[k++] = '\r';
    b[k++] = '\n';
    b[k] = 0;
    put(b);
}

void w32nlmain(void)
{
    DWORD lcid, type;
    static DWORD valid[400];
    int nv = 0, i;
    char b[300];
    SYSTEMTIME st = { 1994, 12, 4, 15, 13, 4, 5, 0 };
    out = CreateFileA("C:\\W32NL.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    wsprintfA(b, "defaults sys=%04lX user=%04lX thread=%04lX syslang=%04X userlang=%04X acp=%u oemcp=%u\r\n",
              GetSystemDefaultLCID(), GetUserDefaultLCID(), GetThreadLocale(), GetSystemDefaultLangID(),
              GetUserDefaultLangID(), GetACP(), GetOEMCP());
    put(b);
    for (lcid = 0x400; lcid < 0x3000 && nv < 400; lcid++)
        if (IsValidLocale(lcid, LCID_SUPPORTED)) {
            valid[nv++] = lcid;
            wsprintfA(b, "valid %04lX installed=%d\r\n", lcid, IsValidLocale(lcid, LCID_INSTALLED));
            put(b);
        }
    flush();
    for (i = 0; i < nv; i++) {
        lcid = valid[i];
        for (type = 1; type < 0x1020; type++) {
            char v[512];
            int n;
            if (type == 0x80)
                type = 0x1000;
            SetLastError(0);
            n = GetLocaleInfoA(lcid, type | LOCALE_NOUSEROVERRIDE, v, sizeof v);
            if (n > 0)
                val(lcid, type, v, n - 1);
            else if (GetLastError() != ERROR_INVALID_FLAGS) {
                wsprintfA(b, "%04lX %04lX err %lu\r\n", lcid, type, GetLastError());
                put(b);
            }
        }
        {
            char v[200];
            int n = GetDateFormatA(lcid, DATE_LONGDATE, &st, NULL, v, sizeof v);
            val(lcid, 0xD001, v, n > 0 ? n - 1 : 0);
            n = GetDateFormatA(lcid, DATE_SHORTDATE, &st, NULL, v, sizeof v);
            val(lcid, 0xD002, v, n > 0 ? n - 1 : 0);
            n = GetTimeFormatA(lcid, 0, &st, NULL, v, sizeof v);
            val(lcid, 0xD003, v, n > 0 ? n - 1 : 0);
            n = GetNumberFormatA(lcid, 0, "-1234567.891", NULL, v, sizeof v);
            val(lcid, 0xD004, v, n > 0 ? n - 1 : 0);
            n = GetCurrencyFormatA(lcid, 0, "-1234567.891", NULL, v, sizeof v);
            val(lcid, 0xD005, v, n > 0 ? n - 1 : 0);
        }
        {
            /* each month in "d MMMM", "MMMM d" and "MMMM yyyy" (a month's
               form after a day: some locales' genitive) */
            static const char *const pics[3] = { "d MMMM", "MMMM d", "MMMM yyyy" };
            int m, k;
            for (k = 0; k < 3; k++)
                for (m = 1; m <= 12; m++) {
                    char v[100];
                    SYSTEMTIME d = { 1994, 0, 0, 15, 0, 0, 0, 0 };
                    int n;
                    d.wMonth = (WORD)m;
                    n = GetDateFormatA(lcid, 0, &d, pics[k], v, sizeof v);
                    val(lcid, 0xE000 + k * 0x100 + m, v, n > 0 ? n - 1 : 0);
                }
        }
        flush();
    }
    put("W32NL end\r\n");
    flush();
    CloseHandle(out);
    ExitProcess(0);
}
