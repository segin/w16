/*
 * startup.c - w16's CRTDLL: its entry, the data it exports, the heap,
 * errno, the program's arguments and environment (__GetMainArgs), exit
 * and its handlers (atexit, _onexit, _initterm, _cexit), abort, and the
 * odds and ends a program's start-up and C++ code call. The data exports
 * are the variables themselves (W32CRT on 3.1: _osver_dll holds 80ACh,
 * _winver_dll 30Ah, _osversion_dll A03h, _pctype_dll a pointer to
 * _ctype + 1, _sys_errlist and _tzname arrays of strings).
 */
#include "crt.h"

/* ---- the exported data ---- */
double crt_HUGE_dll;                    /* (W32CRT: its first word 0; HUGE_VAL is set at start-up) */
char *crt_acmdln_dll;
void *crt_aexit_rtn_dll;
unsigned int crt_basemajor_dll, crt_baseminor_dll, crt_baseversion_dll;
int crt_commode_dll;
int crt_cpumode_dll = 2;
int crt_fileinfo_dll = -1;
int crt_fmode_dll;
int crt_osmode_dll = 2;
unsigned int crt_osver_dll, crt_osversion_dll;
unsigned short *crt_pctype_dll;
int crt_sys_nerr_dll = 43;
long crt_timezone_dll;
int crt_daylight_dll;
unsigned int crt_winmajor_dll, crt_winminor_dll, crt_winver_dll;
int crt_mb_cur_max_dll = 1;

int crt_errno, crt_doserrno, crt_fpecode;
/* (each process's own: the DLL's data is one for all of them) */
#define heap GetProcessHeap()
static int users;                       /* the processes that have the DLL */

/* ---- the heap: the process's ---- */

void *crt_malloc(size_t n)
{
    return HeapAlloc(heap, 0, n ? n : 1);
}

void crt_free(void *p)
{
    if (p)
        HeapFree(heap, 0, p);
}

typedef int (__cdecl *NEWH)(size_t);
static NEWH new_handler;

void *__cdecl malloc(size_t n)
{
    void *p;
    for (;;) {
        p = HeapAlloc(heap, 0, n ? n : 1);
        if (p || !new_handler || !new_handler(n))
            break;
    }
    if (!p)
        crt_errno = ENOMEM;
    return p;
}

void __cdecl free(void *p)
{
    if (p)
        HeapFree(heap, 0, p);
}

void *__cdecl calloc(size_t n, size_t sz)
{
    DWORD t = (DWORD)n * sz;
    void *p;
    if (sz && t / sz != n) {
        crt_errno = ENOMEM;
        return 0;
    }
    p = HeapAlloc(heap, 8 /* HEAP_ZERO_MEMORY */, t ? t : 1);
    if (!p)
        crt_errno = ENOMEM;
    return p;
}

void *__cdecl realloc(void *p, size_t n)
{
    void *q;
    if (!p)
        return malloc(n);
    if (!n) {
        free(p);
        return 0;
    }
    q = HeapReAlloc(heap, 0, p, n);
    if (!q)
        crt_errno = ENOMEM;
    return q;
}

size_t __cdecl _msize(void *p)
{
    return p ? HeapSize(heap, 0, p) : (size_t)-1;
}

void *__cdecl _expand(void *p, size_t n)
{
    /* in place only (HEAP_REALLOC_IN_PLACE_ONLY) */
    return p ? HeapReAlloc(heap, 0x10, p, n ? n : 1) : 0;
}

int __cdecl _heapchk(void)
{
    return -2;                          /* _HEAPOK */
}

int __cdecl _heapmin(void)
{
    return 0;
}

int __cdecl _heapset(unsigned int fill)
{
    (void)fill;
    return -2;                          /* _HEAPOK */
}

int __cdecl _heapwalk(void *entry)
{
    (void)entry;
    return -5;                          /* _HEAPEND: the walk not followed (UNVERIFIED) */
}

/* operator new and delete (??2@YAPAXI@Z, ??3@YAXPAX@Z) and the new handler */
void *__cdecl crt_new(size_t n)
{
    return malloc(n);
}

void __cdecl crt_delete(void *p)
{
    free(p);
}

NEWH __cdecl crt_set_new_handler(NEWH h)
{
    NEWH o = new_handler;
    new_handler = h;
    return o;
}

/* ---- errno ---- */

int *__cdecl _errno(void)
{
    return &crt_errno;
}

int *__cdecl __doserrno(void)
{
    return &crt_doserrno;
}

int *__cdecl __fpecode(void)
{
    return &crt_fpecode;
}

unsigned long __cdecl __threadid(void)
{
    return GetCurrentThreadId();
}

unsigned long __cdecl __threadhandle(void)
{
    return (unsigned long)GetCurrentThread();
}

/* a Win32 error as errno (the usual mapping of the system's codes) */
void crt_dosmaperr(DWORD e)
{
    static const struct { WORD win; BYTE err; } map[] = {
        { 1, EINVAL }, { 2, ENOENT }, { 3, ENOENT }, { 4, EMFILE }, { 5, EACCES }, { 6, EBADF },
        { 7, ENOMEM }, { 8, ENOMEM }, { 9, ENOMEM }, { 10, E2BIG }, { 11, ENOEXEC }, { 12, EACCES },
        { 13, EINVAL }, { 15, ENOENT }, { 16, EACCES }, { 17, EXDEV }, { 18, ENOENT }, { 19, EACCES },
        { 32, EACCES }, { 33, EACCES }, { 53, ENOENT }, { 65, EACCES }, { 67, ENOENT }, { 80, EEXIST },
        { 82, EACCES }, { 83, EACCES }, { 87, EINVAL }, { 89, EAGAIN }, { 108, EACCES }, { 109, EPIPE },
        { 112, ENOSPC }, { 114, EBADF }, { 128, ECHILD }, { 129, ECHILD }, { 130, EBADF }, { 131, EINVAL },
        { 132, EACCES }, { 145, ENOTEMPTY }, { 158, EACCES }, { 161, ENOENT }, { 164, EAGAIN },
        { 167, EACCES }, { 183, EEXIST }, { 206, ENOENT }, { 215, EAGAIN }, { 1816, ENOMEM }
    };
    int i;
    crt_doserrno = (int)e;
    for (i = 0; i < (int)(sizeof map / sizeof map[0]); i++)
        if (map[i].win == e) {
            crt_errno = map[i].err;
            return;
        }
    crt_errno = (e >= 19 && e <= 36) ? EACCES : (e >= 188 && e <= 202) ? ENOEXEC : EINVAL;
}

/* ---- arguments and environment ---- */

static char **argv_;
static int argc_;
static char **env_;
static char *pgm;

/* the command line split as Microsoft's start-up splits it: blanks
   between arguments, "..." quoting, backslashes before a quote halved */
static int split(const char *s, char **av, char *buf)
{
    int n = 0;
    for (;;) {
        int q = 0;
        while (*s == ' ' || *s == '\t')
            s++;
        if (!*s)
            break;
        if (av)
            av[n] = buf;
        n++;
        while (*s && (q || (*s != ' ' && *s != '\t'))) {
            if (*s == '\\') {
                int k = 0;
                while (*s == '\\') {
                    s++;
                    k++;
                }
                if (*s == '"') {
                    int j;
                    for (j = 0; j < k / 2; j++)
                        if (buf)
                            *buf++ = '\\';
                    if (k & 1) {
                        if (buf)
                            *buf++ = '"';
                        s++;
                    }
                } else {
                    int j;
                    for (j = 0; j < k; j++)
                        if (buf)
                            *buf++ = '\\';
                }
                continue;
            }
            if (*s == '"') {
                if (q && s[1] == '"') {
                    if (buf)
                        *buf++ = '"';
                    s += 2;
                    continue;
                }
                q = !q;
                s++;
                continue;
            }
            if (buf)
                *buf++ = *s;
            s++;
        }
        if (buf)
            *buf++ = 0;
    }
    return n;
}

static void init_args(void)
{
    const char *cl = GetCommandLineA();
    int n, len;
    char *buf;
    if (!cl)
        cl = "";
    crt_acmdln_dll = (char *)cl;
    len = 0;
    while (cl[len])
        len++;
    n = split(cl, 0, 0);
    argv_ = (char **)crt_malloc((n + 1) * sizeof(char *) + len + 1 + n);
    if (!argv_)
        return;
    buf = (char *)(argv_ + n + 1);
    argc_ = split(cl, argv_, buf);
    argv_[argc_] = 0;
    pgm = (char *)crt_malloc(260);
    if (pgm && !GetModuleFileNameA(0, pgm, 260))
        pgm[0] = 0;
}

static void init_env(void)
{
    char *e = GetEnvironmentStrings(), *p;
    int n = 0, k;
    if (!e)
        e = "\0";
    for (p = e; *p; p++, n++)
        while (*p)
            p++;
    env_ = (char **)crt_malloc((n + 1) * sizeof(char *));
    if (!env_)
        return;
    for (k = 0, p = e; *p; p++) {
        int len = 0;
        char *c;
        while (p[len])
            len++;
        if (*p != '=') {                /* (the "=C:" drive variables are not the program's) */
            c = (char *)crt_malloc(len + 1);
            if (c) {
                int i;
                for (i = 0; i <= len; i++)
                    c[i] = p[i];
                env_[k++] = c;
            }
        }
        p += len;
    }
    env_[k] = 0;
}

char ***crt_environ_ptr(void)
{
    return &env_;
}

/* __GetMainArgs(&argc, &argv, &envp, expand): what a program's main gets */
void __cdecl __GetMainArgs(int *argc, char ***argv, char ***envp, int expand)
{
    (void)expand;                       /* (wildcards not expanded: UNVERIFIED for Win32s) */
    if (argc)
        *argc = argc_;
    if (argv)
        *argv = argv_;
    if (envp)
        *envp = env_;
}

char *__cdecl getenv(const char *name)
{
    char **e;
    int n = 0;
    if (!name || !env_)
        return 0;
    while (name[n])
        n++;
    for (e = env_; *e; e++) {
        int i;
        for (i = 0; i < n && LOWER((*e)[i]) == LOWER(name[i]); i++)
            ;
        if (i == n && (*e)[n] == '=')
            return *e + n + 1;
    }
    return 0;
}

int __cdecl _putenv(const char *s)
{
    int n = 0, cnt = 0, i, eq = -1;
    char **e, *c, **ne;
    if (!s)
        return -1;
    while (s[n]) {
        if (s[n] == '=' && eq < 0)
            eq = n;
        n++;
    }
    if (eq <= 0)
        return -1;
    c = (char *)crt_malloc(n + 1);
    if (!c)
        return -1;
    for (i = 0; i <= n; i++)
        c[i] = s[i];
    for (e = env_; e && *e; e++, cnt++) {
        for (i = 0; i < eq && LOWER((*e)[i]) == LOWER(s[i]); i++)
            ;
        if (i == eq && (*e)[eq] == '=') {
            crt_free(*e);
            if (!s[eq + 1]) {           /* "NAME=": removed */
                crt_free(c);
                do
                    e[0] = e[1];
                while (*e++);
            } else
                *e = c;
            c[eq] = 0;
            SetEnvironmentVariableA(c, s[eq + 1] ? c + eq + 1 : 0);
            c[eq] = '=';
            return 0;
        }
    }
    if (!s[eq + 1]) {
        crt_free(c);
        return 0;
    }
    ne = (char **)crt_malloc((cnt + 2) * sizeof(char *));
    if (!ne) {
        crt_free(c);
        return -1;
    }
    for (i = 0; i < cnt; i++)
        ne[i] = env_[i];
    ne[cnt] = c;
    ne[cnt + 1] = 0;
    crt_free(env_);
    env_ = ne;
    c[eq] = 0;
    SetEnvironmentVariableA(c, c + eq + 1);
    c[eq] = '=';
    return 0;
}

/* ---- exit ---- */

typedef void (__cdecl *VFN)(void);
typedef int (__cdecl *IFN)(void);

static VFN *onexit;
static int nonexit, capexit;
static int exiting;

static int add_exit(VFN f)
{
    if (nonexit == capexit) {
        VFN *n = (VFN *)crt_malloc((capexit + 32) * sizeof(VFN));
        int i;
        if (!n)
            return -1;
        for (i = 0; i < nonexit; i++)
            n[i] = onexit[i];
        crt_free(onexit);
        onexit = n;
        capexit += 32;
    }
    onexit[nonexit++] = f;
    return 0;
}

int __cdecl atexit(VFN f)
{
    return f ? add_exit(f) : -1;
}

IFN __cdecl _onexit(IFN f)
{
    return f && !add_exit((VFN)f) ? f : 0;
}

/* a DLL's own table of exit functions (its _onexit, through CRTDLL) */
IFN __cdecl __dllonexit(IFN f, VFN **begin, VFN **end)
{
    int n;
    VFN *t;
    if (!f || !begin || !end)
        return 0;
    n = *begin ? (int)(*end - *begin) : 0;
    t = (VFN *)crt_malloc((n + 1) * sizeof(VFN));
    if (!t)
        return 0;
    if (n) {
        int i;
        for (i = 0; i < n; i++)
            t[i] = (*begin)[i];
        crt_free(*begin);
    }
    t[n] = (VFN)f;
    *begin = t;
    *end = t + n + 1;
    return f;
}

void __cdecl _initterm(VFN *a, VFN *b)
{
    for (; a < b; a++)
        if (*a)
            (*a)();
}

static void run_exit(void)
{
    while (nonexit > 0) {
        VFN f = onexit[--nonexit];
        if (f)
            f();
    }
}

void crt_closeall(void);

void __cdecl _cexit(void)
{
    if (!exiting++) {
        run_exit();
        crt_closeall();
    }
}

void __cdecl _c_exit(void)
{
    exiting++;
}

void __cdecl exit(int code)
{
    _cexit();
    ExitProcess((DWORD)code);
}

void __cdecl _exit(int code)
{
    ExitProcess((DWORD)code);
}

int __cdecl crt_raise(int sig);

void __cdecl abort(void)
{
    crt_raise(22);                      /* SIGABRT */
    _exit(3);
}

void __cdecl _amsg_exit(int n)
{
    (void)n;
    _exit(255);
}

void __cdecl _purecall(void)
{
    _amsg_exit(25);                     /* (a pure virtual function called) */
}

int __cdecl crt_fputs_err(const char *s);

void __cdecl _assert(const char *expr, const char *file, unsigned line)
{
    char b[512];
    int __cdecl sprintf(char *, const char *, ...);
    sprintf(b, "Assertion failed: %s, file %s, line %u\n", expr, file, line);
    crt_fputs_err(b);
    abort();
}

/* ---- the system ---- */

int __cdecl _getpid(void)
{
    return (int)GetCurrentProcessId();
}

void __cdecl _sleep(unsigned long ms)
{
    Sleep(ms);
}

void __cdecl _beep(unsigned f, unsigned d)
{
    Beep(f, d);
}

void __cdecl _seterrormode(int m)
{
    SetErrorMode((unsigned)m);
}

int __cdecl _loaddll(char *name)
{
    return (int)LoadLibraryA(name);
}

int __cdecl _unloaddll(int h)
{
    return FreeLibrary((HANDLE)h) ? 0 : (int)GetLastError();
}

void *__cdecl _getdllprocaddr(int h, char *name, int ord)
{
    if (name)
        return ord == -1 ? GetProcAddress((HANDLE)h, name) : 0;
    return ord != -1 ? GetProcAddress((HANDLE)h, (const char *)(DWORD)ord) : 0;
}

/* threads: Win32s has none (CreateThread fails), so these fail too */
unsigned long __cdecl _beginthread(void *start, unsigned stack, void *arg)
{
    DWORD id;
    HANDLE h = CreateThread(0, stack, start, arg, 0, &id);
    if (!h) {
        crt_dosmaperr(GetLastError());
        return (unsigned long)-1;
    }
    return (unsigned long)h;
}

void __cdecl _endthread(void)
{
    ExitThread(0);
}

/* ---- the entry ---- */

void crt_initfd(void);
void crt_initerr(void);

BOOL __stdcall crtdll_entry(HANDLE inst, DWORD reason, void *res)
{
    (void)inst, (void)res;
    if (reason == 1) {
        DWORD v = GetVersion();
        crt_osver_dll = (v >> 16) & 0xFFFF;     /* (80ACh on Win32s 1.30: the build and the high bit) */
        crt_winmajor_dll = v & 0xFF;
        crt_winminor_dll = (v >> 8) & 0xFF;
        crt_winver_dll = (crt_winmajor_dll << 8) | crt_winminor_dll;
        crt_osversion_dll = v & 0xFFFF;
        crt_basemajor_dll = (v >> 24) & 0xFF;   /* (W32CRT: 80h and ACh) */
        crt_baseminor_dll = (v >> 16) & 0xFF;
        crt_baseversion_dll = (v >> 16) & 0xFFFF;
        if (!users++) {                 /* (another's open files stay) */
            crt_initctype();
            crt_initerr();
            crt_initfd();
            crt_initstdio();
            crt_inittime();
        }
        init_args();
        init_env();
        {
            /* HUGE_VAL: the largest double's infinity */
            DWORD *h = (DWORD *)&crt_HUGE_dll;
            h[0] = 0;
            h[1] = 0x7FF00000UL;
        }
    } else if (reason == 0 && users && !--users) {
        _cexit();
    }
    return 1;
}
