/*
 * w32crt.c - W32CRT.EXE, a Win32 probe of Win32s's CRTDLL (ARCHITECTURE.md
 * 12.23a), through GetProcAddress (no import library: the DLL's names were
 * found at run time, win32s/crtdll/crtdll.exports). C:\W32CRT.LOG gets,
 * line by line, what each call answers: the data exports' shapes (a value
 * or a pointer to one), the standard streams' FILE fields, the character
 * classes, and the functions' results for ordinary arguments (formatting,
 * conversions, strings, memory, time, files). Compared with w16's own CRTDLL
 * (tests/win32s/w32crtrun.sh).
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
static HMODULE crt;

static void put(const char *s)
{
    DWORD n;
    WriteFile(out, s, lstrlenA(s), &n, NULL);
}

static void line(const char *what, DWORD v)
{
    char b[160];
    wsprintfA(b, "%s %08lX\r\n", what, v);
    put(b);
}

static void sline(const char *what, const char *s)
{
    put(what);
    put(" [");
    put(s ? s : "(null)");
    put("]\r\n");
}

static void *fn(const char *name)
{
    void *f = GetProcAddress(crt, name);
    if (!f) {
        put("missing ");
        put(name);
        put("\r\n");
    }
    return f;
}

typedef int (__cdecl *SPRINTF)(char *, const char *, ...);
typedef int (__cdecl *SSCANF)(const char *, const char *, ...);
typedef double (__cdecl *D_S)(const char *);
typedef double (__cdecl *D_D)(double);
typedef double (__cdecl *D_DD)(double, double);
typedef long (__cdecl *L_SPI)(const char *, char **, int);
typedef unsigned long (__cdecl *UL_SPI)(const char *, char **, int);
typedef int (__cdecl *I_I)(int);
typedef size_t (__cdecl *SZ_S)(const char *);
typedef int (__cdecl *I_SS)(const char *, const char *);
typedef int (__cdecl *I_SSN)(const char *, const char *, size_t);
typedef char *(__cdecl *S_SS)(char *, const char *);
typedef char *(__cdecl *S_SI)(const char *, int);
typedef char *(__cdecl *S_IBI)(int, char *, int);
typedef char *(__cdecl *S_DIPP)(double, int, int *, int *);
typedef char *(__cdecl *S_DIS)(double, int, char *);
typedef void *(__cdecl *P_N)(size_t);
typedef void (__cdecl *V_P)(void *);
typedef void *(__cdecl *P_PN)(void *, size_t);
typedef size_t (__cdecl *N_P)(void *);
typedef int *(__cdecl *IP_V)(void);
typedef void *(__cdecl *F_SS)(const char *, const char *);
typedef int (__cdecl *I_F)(void *);
typedef size_t (__cdecl *N_PNNF)(const void *, size_t, size_t, void *);
typedef char *(__cdecl *S_SIF)(char *, int, void *);
typedef long (__cdecl *L_F)(void *);
typedef int (__cdecl *I_FLI)(void *, long, int);
typedef int (__cdecl *I_SI)(const char *, int);
typedef int (__cdecl *I_IPU)(int, void *, unsigned);
typedef long (__cdecl *L_ILI)(int, long, int);
typedef long (__cdecl *T_P)(long *);
typedef void *(__cdecl *P_P)(const long *);
typedef long (__cdecl *L_P)(void *);
typedef size_t (__cdecl *N_SNSP)(char *, size_t, const char *, const void *);

static void hexdump(const char *what, const void *p, int n)
{
    char b[16];
    const BYTE *q = (const BYTE *)p;
    int i;
    put(what);
    for (i = 0; i < n; i++) {
        wsprintfA(b, " %02X", q[i]);
        put(b);
    }
    put("\r\n");
}

int __cdecl cmp1(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

void w32crtmain(void)
{
    char b[256], *e;
    int i;
    DWORD base, size;
    out = CreateFileA("C:\\W32CRT.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    crt = LoadLibraryA("CRTDLL");
    line("crt.load", crt != 0);
    if (!crt) {
        CloseHandle(out);
        return;
    }
    /* "in the DLL": within 256 KB below or above one of its functions (an
       HMODULE on Win32s is not the image's address) */
    base = (DWORD)GetProcAddress(crt, "abort") - 0x40000UL;
    size = 0x80000UL;

    /* ---- the data: a value, or a pointer into the DLL (then what it points at) ---- */
    {
        static const char *const dn[] = { "_HUGE_dll", "_acmdln_dll", "_aexit_rtn_dll", "_basemajor_dll",
            "_baseminor_dll", "_baseversion_dll", "_commode_dll", "_cpumode_dll", "_fileinfo_dll", "_fmode_dll",
            "_osmode_dll", "_osver_dll", "_osversion_dll", "_pctype_dll", "_sys_nerr_dll", "_timezone_dll",
            "_daylight_dll", "_winmajor_dll", "_winminor_dll", "_winver_dll", "__mb_cur_max_dll", "_ctype",
            "_iob", "_sys_errlist", "_mbctype", "_tzname", 0 };
        for (i = 0; dn[i]; i++) {
            DWORD *a = (DWORD *)GetProcAddress(crt, dn[i]);
            DWORD v;
            if (!a) {
                wsprintfA(b, "data.%s absent", dn[i]);
                put(b);
                put("\r\n");
                continue;
            }
            v = *a;
            if (v - base < size) {
                DWORD w = *(DWORD *)v;
                wsprintfA(b, "data.%s ptr-in-dll -> %s %08lX", dn[i], w - base < size ? "ptr-in-dll" : "value",
                          w - base < size ? 0 : w);
            } else
                wsprintfA(b, "data.%s value %08lX", dn[i], v);
            put(b);
            put("\r\n");
        }
    }
    /* the standard streams: _iob's first three FILEs, as 8 DWORDs each */
    {
        DWORD *iob = (DWORD *)GetProcAddress(crt, "_iob");
        if (iob)
            for (i = 0; i < 3; i++) {
                int k;
                wsprintfA(b, "iob%d", i);
                put(b);
                for (k = 0; k < 8; k++) {
                    DWORD v = iob[i * 8 + k];
                    wsprintfA(b, " %08lX", v - base < size ? 0xDDDDDDDDUL : v);
                    put(b);
                }
                put("\r\n");
            }
    }
    {
        BYTE *iob = (BYTE *)GetProcAddress(crt, "_iob");
        I_F fileno_ = (I_F)GetProcAddress(crt, "_fileno");
        char **tz = (char **)GetProcAddress(crt, "_tzname");
        if (iob && fileno_) {
            for (i = 0; i < 3; i++) {
                wsprintfA(b, "fileno.iob%d", i);
                line(b, fileno_(iob + 32 * i));
            }
        }
        if (tz) {
            sline("tzname0", tz[0]);
            sline("tzname1", tz[1]);
        }
    }
    /* the character classes: _ctype[1 + c] and (*_pctype_dll)[c] */
    {
        unsigned short *ct = (unsigned short *)GetProcAddress(crt, "_ctype");
        unsigned short **pp = (unsigned short **)GetProcAddress(crt, "_pctype_dll");
        if (ct) {
            put("ctype");
            for (i = 0; i < 257; i++) {
                wsprintfA(b, " %X", ct[i]);
                put(b);
            }
            put("\r\n");
        }
        if (pp) {
            line("pctype.is_ctype1", *pp == ct + 1);
        }
    }

    /* ---- formatting ---- */
    {
        SPRINTF sp = (SPRINTF)fn("sprintf");
        if (sp) {
            static const char *const fmts[] = { "%d|%5d|%-5d|%05d|%+d|% d", "%x|%X|%#x|%o|%#o|%u",
                "%s|%10s|%-10s|%.2s", "%c|%%|%5c", "%ld|%hd|%lu", "%p", 0 };
            sp(b, fmts[0], 42, 42, 42, 42, 42, 42); sline("sprintf0", b);
            sp(b, fmts[1], 255, 255, 255, 8, 8, -1); sline("sprintf1", b);
            sp(b, fmts[2], "abc", "abc", "abc", "abc"); sline("sprintf2", b);
            sp(b, fmts[3], 'x', 'y'); sline("sprintf3", b);
            sp(b, fmts[4], -70000L, (short)-5, 4000000000UL); sline("sprintf4", b);
            sp(b, "%f|%.2f|%e|%E|%g|%G", 3.14159, 2.5, 12345.678, 0.000123, 0.0001, 1e20); sline("sprintf5", b);
            sp(b, "%10.3f|%-10.1e|%#g|%g|%.0f|%.0e", -1.5, 1e-10, 1.0, 100000.0, 0.5, 1.5); sline("sprintf6", b);
            sp(b, "%s", (char *)0); sline("sprintf7", b);
            sp(b, "%*d|%-*d|%.*f", 6, 7, 6, 7, 3, 1.0 / 3); sline("sprintf8", b);
            sp(b, "%g|%g|%g|%f", 1e100, 1e-5, 123456789.0, 1e15); sline("sprintf9", b);
            line("sprintf.ret", sp(b, "%d", 12345));
        }
    }
    {
        SSCANF ss = (SSCANF)fn("sscanf");
        if (ss) {
            int a = 0, c = 0;
            double d = 0;
            char s1[32];
            long r = ss("12 abc 3.5 0x1f", "%d %s %lf %x", &a, s1, &d, &c);
            wsprintfA(b, "sscanf %ld %d %s %d %d", r, a, s1, (int)(d * 10), c);
            sline("sscanf", b);
        }
    }
    /* ---- conversions ---- */
    {
        D_S atof_ = (D_S)fn("atof");
        L_SPI strtol_ = (L_SPI)fn("strtol");
        UL_SPI strtoul_ = (UL_SPI)fn("strtoul");
        S_IBI itoa_ = (S_IBI)fn("_itoa");
        S_DIPP ecvt_ = (S_DIPP)fn("_ecvt"), fcvt_ = (S_DIPP)fn("_fcvt");
        S_DIS gcvt_ = (S_DIS)fn("_gcvt");
        if (atof_) {
            line("atof", (DWORD)(atof_("  -12.75e2xyz") * 100));
        }
        if (strtol_) {
            line("strtol", strtol_("  -0x1Fz", &e, 0));
            line("strtol.end", *e);
            line("strtol8", strtol_("0777", &e, 0));
            line("strtol.over", strtol_("99999999999", &e, 10));
        }
        if (strtoul_)
            line("strtoul", strtoul_("4294967295", &e, 10));
        if (itoa_) {
            sline("itoa", itoa_(-255, b, 16));
            sline("itoa2", itoa_(255, b, 2));
        }
        if (ecvt_) {
            int dec, sign;
            char *r = ecvt_(3.14159, 5, &dec, &sign);
            wsprintfA(b, "%s %d %d", r, dec, sign);
            sline("ecvt", b);
        }
        if (fcvt_) {
            int dec, sign;
            char *r = fcvt_(-0.00123, 4, &dec, &sign);
            wsprintfA(b, "%s %d %d", r, dec, sign);
            sline("fcvt", b);
        }
        if (gcvt_)
            sline("gcvt", gcvt_(1234.5678, 6, b));
    }
    /* ---- maths: results as integers (x 1e6) ---- */
    {
        static const char *const n1[] = { "sqrt", "sin", "cos", "tan", "atan", "exp", "log", "log10", "floor",
            "ceil", "fabs", "asin", "acos", "sinh", "cosh", "tanh", 0 };
        for (i = 0; n1[i]; i++) {
            D_D f = (D_D)fn(n1[i]);
            if (f) {
                double r = f(0.5);
                wsprintfA(b, "math.%s", n1[i]);
                line(b, (DWORD)(long)(r * 1000000.0));
            }
        }
        {
            D_DD pw = (D_DD)fn("pow"), fm = (D_DD)fn("fmod"), a2 = (D_DD)fn("atan2");
            if (pw)
                line("math.pow", (DWORD)(long)pw(2.0, 10.5));
            if (fm)
                line("math.fmod", (DWORD)(long)(fm(10.5, 3.0) * 1000));
            if (a2)
                line("math.atan2", (DWORD)(long)(a2(1.0, -1.0) * 1000000));
        }
    }
    /* ---- strings and memory ---- */
    {
        SZ_S len = (SZ_S)fn("strlen");
        I_SS cmp = (I_SS)fn("strcmp"), icmp = (I_SS)fn("_stricmp");
        S_SS cpy = (S_SS)fn("strcpy"), cat = (S_SS)fn("strcat");
        S_SI chr = (S_SI)fn("strchr"), rchr = (S_SI)fn("strrchr");
        F_SS tok = (F_SS)fn("strtok");
        if (len)
            line("strlen", len("hello"));
        if (cmp)
            line("strcmp", cmp("abc", "abd"));
        if (icmp)
            line("stricmp", icmp("ABC", "abc"));
        if (cpy && cat) {
            cpy(b, "foo");
            cat(b, "bar");
            sline("strcat", b);
        }
        if (chr)
            sline("strchr", chr("hello", 'l'));
        if (rchr)
            sline("strrchr", rchr("hello", 'l'));
        if (tok) {
            char t[32];
            lstrcpyA(t, "a,b,,c");
            sline("strtok1", tok(t, ","));
            sline("strtok2", tok(0, ","));
            sline("strtok3", tok(0, ","));
            sline("strtok4", tok(0, ","));
        }
    }
    {
        P_N mal = (P_N)fn("malloc");
        V_P fre = (V_P)fn("free");
        P_PN rea = (P_PN)fn("realloc");
        N_P msz = (N_P)fn("_msize");
        if (mal && fre && rea && msz) {
            void *p = mal(100);
            line("malloc", p != 0);
            line("msize", msz(p));
            p = rea(p, 1000);
            line("realloc.msize", msz(p));
            fre(p);
            line("malloc0", mal(0) != 0);
        }
    }
    /* ---- errno, files ---- */
    {
        IP_V errno_ = (IP_V)fn("_errno"), doserrno = (IP_V)fn("__doserrno");
        F_SS fopen_ = (F_SS)fn("fopen");
        I_F fclose_ = (I_F)fn("fclose");
        N_PNNF fwrite_ = (N_PNNF)fn("fwrite"), fread_ = (N_PNNF)fn("fread");
        S_SIF fgets_ = (S_SIF)fn("fgets");
        L_F ftell_ = (L_F)fn("ftell");
        I_FLI fseek_ = (I_FLI)fn("fseek");
        SPRINTF fprintf_ = (SPRINTF)fn("fprintf");
        if (fopen_ && errno_) {
            void *f = fopen_("C:\\NOSUCH\\X.TXT", "r");
            line("fopen.missing", f != 0);
            line("errno", *errno_());
            if (doserrno)
                line("doserrno", *doserrno());
        }
        if (fopen_ && fclose_ && fwrite_ && fread_ && fgets_ && ftell_ && fseek_ && fprintf_) {
            void *f = fopen_("C:\\W32CRT.TMP", "w");
            line("fopen.w", f != 0);
            if (f) {
                ((int (__cdecl *)(void *, const char *, ...))fprintf_)(f, "line one\nline %d\n", 2);
                line("ftell.w", ftell_(f));
                fclose_(f);
            }
            f = fopen_("C:\\W32CRT.TMP", "rb");
            if (f) {
                char r[64];
                size_t n = fread_(r, 1, 63, f);
                line("fread.n", n);
                hexdump("fread", r, (int)n);
                fseek_(f, 0, 0);
                fgets_(r, 64, f);
                sline("fgets", r);
                line("ftell.r", ftell_(f));
                fclose_(f);
            }
            f = fopen_("C:\\W32CRT.TMP", "r");
            if (f) {
                char r[64];
                size_t n = fread_(r, 1, 63, f);
                line("fread.text.n", n);
                fclose_(f);
            }
        }
    }
    /* ---- time ---- */
    {
        P_P gm = (P_P)fn("gmtime");
        L_P mk = (L_P)fn("mktime");
        N_SNSP sft = (N_SNSP)fn("strftime");
        if (gm) {
            long t = 86400L * 365 + 3600 * 5 + 61;
            int *tm = (int *)gm(&t);
            wsprintfA(b, "%d %d %d %d %d %d %d %d %d", tm[0], tm[1], tm[2], tm[3], tm[4], tm[5], tm[6], tm[7],
                      tm[8]);
            sline("gmtime", b);
            if (sft) {
                char s[64];
                sft(s, sizeof s, "%Y-%m-%d %H:%M:%S %a %b %j %p", tm);
                sline("strftime", s);
            }
        }
        (void)mk;
    }
    /* ---- the character class functions on each byte ---- */
    {
        static const char *const cn[] = { "isalpha", "isdigit", "isspace", "ispunct", "isupper", "islower",
            "isxdigit", "iscntrl", "isprint", "isgraph", "isalnum", "toupper", "tolower", 0 };
        int k;
        for (k = 0; cn[k]; k++) {
            I_I f = (I_I)fn(cn[k]);
            if (!f)
                continue;
            put(cn[k]);
            for (i = 0; i < 256; i += 1) {
                wsprintfA(b, " %X", f(i));
                put(b);
            }
            put("\r\n");
        }
    }
    {
        /* _iob again, stdio having been used */
        DWORD *iob = (DWORD *)GetProcAddress(crt, "_iob");
        I_F fileno_ = (I_F)GetProcAddress(crt, "_fileno");
        if (iob) {
            line("iob.after0", iob[0] - base < size ? 0xDDDDDDDDUL : iob[0]);
            line("iob.after1", iob[1] - base < size ? 0xDDDDDDDDUL : iob[1]);
            line("iob.after4", iob[4]);
            line("iob.after12", iob[12]);
            line("iob.after20", iob[20]);
            if (fileno_)
                for (i = 0; i < 3; i++) {
                    wsprintfA(b, "fileno.after%d", i);
                    line(b, fileno_((BYTE *)iob + 32 * i));
                }
        }
    }
    /* ---- errors' texts, rand, locale, the console, processes, time zone ---- */
    {
        typedef char *(__cdecl *S_I)(int);
        typedef char *(__cdecl *S_S)(const char *);
        typedef int (__cdecl *I_V)(void);
        typedef void (__cdecl *V_U)(unsigned);
        typedef char *(__cdecl *S_IS)(int, const char *);
        typedef void *(__cdecl *P_V)(void);
        typedef int (__cdecl *I_S)(const char *);
        typedef int (__cdecl *I_ISS)(int, const char *, const char *, ...);
        S_I se = (S_I)fn("strerror");
        S_S _se = (S_S)fn("_strerror");
        I_V rnd = (I_V)fn("rand");
        V_U srnd = (V_U)fn("srand");
        S_IS sl = (S_IS)fn("setlocale");
        P_V lc = (P_V)fn("localeconv");
        I_V kb = (I_V)fn("_kbhit");
        I_S sys = (I_S)fn("system");
        I_S cputs_ = (I_S)fn("_cputs");
        I_V gpid = (I_V)fn("_getpid");
        I_ISS spl = (I_ISS)fn("_spawnl");
        if (se)
            for (i = 0; i <= 44; i++) {
                wsprintfA(b, "strerror%d", i);
                sline(b, se(i));
            }
        if (_se)
            sline("_strerror", _se("pre"));
        if (rnd && srnd) {
            put("rand");
            for (i = 0; i < 5; i++) {
                wsprintfA(b, " %d", rnd());
                put(b);
            }
            srnd(7);
            for (i = 0; i < 3; i++) {
                wsprintfA(b, " %d", rnd());
                put(b);
            }
            put("\r\n");
        }
        if (sl) {
            sline("setlocale.q", sl(0, 0));
            sline("setlocale.C", sl(0, "C"));
            sline("setlocale.empty", sl(0, ""));
            sline("setlocale.x", sl(0, "German"));
            sline("setlocale.back", sl(0, "C"));
        }
        if (lc) {
            char **l = (char **)lc();
            sline("lconv.point", l[0]);
            sline("lconv.thousands", l[1]);
        }
        if (kb)
            line("kbhit", kb());
        if (cputs_)
            line("cputs", cputs_("x"));
        {
            typedef char *(__cdecl *S_C)(const char *);
            S_C ge = (S_C)fn("getenv");
            char *cs = ge ? ge("COMSPEC") : 0;
            sline("getenv.COMSPEC", cs);
            {
                char k[128];
                line("k32.COMSPEC", GetEnvironmentVariableA("COMSPEC", k, sizeof k));
                {
                    char *e = GetEnvironmentStringsA(), *q;
                    int c = 0;
                    for (q = e; q && *q && c < 4; q += lstrlenA(q) + 1, c++)
                        sline("k32.env", q);
                }
            }
            line("comspec.attr", cs ? GetFileAttributesA(cs) : 0xEEEEEEEEUL);
        }
        if (sys) {
            line("system.null", sys(0));
            line("system.errno", *((IP_V)fn("_errno"))());
        }
        if (spl) {
            line("spawnl.none", spl(0, "C:\\NONE.EXE", "NONE.EXE", 0));
            line("spawnl.errno", *((IP_V)fn("_errno"))());
        }
        (void)gpid;
    }
    {
        typedef void (__cdecl *QS)(void *, size_t, size_t, int (__cdecl *)(const void *, const void *));
        QS qs = (QS)fn("qsort");
        static int pairs[16] = { 3, 0, 1, 1, 3, 2, 2, 3, 1, 4, 3, 5, 2, 6, 1, 7 };
        int __cdecl cmp1(const void *, const void *);
        if (qs) {
            qs(pairs, 8, 8, cmp1);
            put("qsort");
            for (i = 0; i < 8; i++) {
                wsprintfA(b, " %d.%d", pairs[i * 2], pairs[i * 2 + 1]);
                put(b);
            }
            put("\r\n");
        }
    }
    {
        long *tz = (long *)GetProcAddress(crt, "_timezone_dll");
        typedef void (__cdecl *V_V)(void);
        V_V tzset = (V_V)fn("_tzset");
        TIME_ZONE_INFORMATION t;
        DWORD r = GetTimeZoneInformation(&t);
        line("gtzi", r);
        line("gtzi.bias", (DWORD)t.Bias);
        b[0] = 0;
        WideCharToMultiByte(0, 0, t.StandardName, -1, b, sizeof b, 0, 0);
        sline("gtzi.name", b);
        line("env.TZ", GetEnvironmentVariableA("TZ", b, sizeof b));
        if (tzset && tz) {
            SetEnvironmentVariableA("TZ", "EST5EDT");
            tzset();
            line("tz.EST5EDT", *tz);
        }
    }
    put("W32CRT end\r\n");
    CloseHandle(out);
}
