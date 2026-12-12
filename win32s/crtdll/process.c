/*
 * process.c - w16's CRTDLL: other programs (_spawn*, _exec*, system,
 * _cwait, _popen) and the console (_getch, _cputs and their kind). A
 * program is found as typed or with .COM, .EXE or .BAT, the p forms along
 * PATH too (W32CRT: a missing one -1, errno ENOENT); system(NULL) is 1
 * (a command interpreter there), system(text) runs COMSPEC /c text. Win32s
 * has no console: the console functions fail as 3.1's Win32s's CRTDLL's do
 * (W32CRT: _kbhit 0, _cputs -1), reading gives EOF.
 */
#include "crt.h"

#define P_WAIT 0
#define P_NOWAIT 1
#define P_OVERLAY 2
#define P_NOWAITO 3
#define P_DETACH 4

static int exists(const char *p)
{
    DWORD a = GetFileAttributesA(p);
    return a != 0xFFFFFFFFUL && !(a & 0x10);
}

/* the program's path: as given, or with an extension; along PATH too */
static int find_prog(const char *name, int use_path, char *out)
{
    static const char *const ext[3] = { ".com", ".exe", ".bat" };
    const char *base = strrchr(name, '\\'), *b2 = strrchr(name, '/'), *path;
    int has_ext, i;
    if (b2 > base)
        base = b2;
    has_ext = strchr(base ? base : name, '.') != 0;
    strcpy(out, name);
    if (has_ext ? exists(out) : 0)
        return 1;
    if (!has_ext)
        for (i = 0; i < 3; i++) {
            strcpy(out, name);
            strcat(out, ext[i]);
            if (exists(out))
                return 1;
        }
    if (!use_path || base || strchr(name, ':'))
        return 0;
    path = getenv("PATH");
    while (path && *path) {
        char dir[260];
        int n = 0;
        while (*path && *path != ';' && n < 250)
            dir[n++] = *path++;
        if (*path == ';')
            path++;
        if (!n)
            continue;
        if (dir[n - 1] != '\\' && dir[n - 1] != '/')
            dir[n++] = '\\';
        dir[n] = 0;
        strcpy(out, dir);
        strcat(out, name);
        if (has_ext ? exists(out) : 0)
            return 1;
        if (!has_ext)
            for (i = 0; i < 3; i++) {
                strcpy(out, dir);
                strcat(out, name);
                strcat(out, ext[i]);
                if (exists(out))
                    return 1;
            }
    }
    return 0;
}

static long run(int mode, const char *name, const char *const *argv, const char *const *envp, int use_path)
{
    char prog[260], *cmd;
    int n = 0, i;
    STARTUPINFOA_ si;
    PROCINFO_ pi;
    char *envblock = 0;
    if (mode < P_WAIT || mode > P_DETACH) {
        crt_errno = EINVAL;
        return -1;
    }
    if (!find_prog(name, use_path, prog)) {
        crt_errno = ENOENT;
        crt_doserrno = 2;
        return -1;
    }
    for (i = 0; argv && argv[i]; i++)
        n += (int)strlen(argv[i]) + 1;
    cmd = (char *)malloc(n + (int)strlen(prog) + 2);
    if (!cmd) {
        crt_errno = ENOMEM;
        return -1;
    }
    cmd[0] = 0;
    for (i = 0; argv && argv[i]; i++) {
        if (i)
            strcat(cmd, " ");
        strcat(cmd, argv[i]);
    }
    if (!argv || !argv[0])
        strcpy(cmd, prog);
    if (envp) {
        int len = 1, k;
        char *p;
        for (k = 0; envp[k]; k++)
            len += (int)strlen(envp[k]) + 1;
        envblock = (char *)malloc(len);
        if (envblock) {
            p = envblock;
            for (k = 0; envp[k]; k++) {
                strcpy(p, envp[k]);
                p += strlen(p) + 1;
            }
            *p = 0;
        }
    }
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessA(prog, cmd, 0, 0, 1, 0, envblock, 0, &si, &pi)) {
        crt_dosmaperr(GetLastError());
        free(cmd);
        free(envblock);
        return -1;
    }
    free(cmd);
    free(envblock);
    CloseHandle(pi.thread);
    if (mode == P_OVERLAY)
        exit(0);
    if (mode == P_WAIT) {
        DWORD code = 0;
        WaitForSingleObject(pi.process, 0xFFFFFFFFUL);
        GetExitCodeProcess(pi.process, &code);
        CloseHandle(pi.process);
        return (long)code;
    }
    if (mode == P_DETACH || mode == P_NOWAITO) {
        CloseHandle(pi.process);
        return 0;
    }
    return (long)pi.process;
}

/* the l forms: arguments listed, NULL after the last (the e forms: then
   the environment) */
static const char **listed(const char *const *first, const char *const **envp)
{
    const char *const *p = first;
    while (*p)
        p++;
    if (envp)
        *envp = (const char *const *)p[1];
    return (const char **)first;
}

long __cdecl _spawnv(int m, const char *n, const char *const *a) { return run(m, n, a, 0, 0); }
long __cdecl _spawnve(int m, const char *n, const char *const *a, const char *const *e) { return run(m, n, a, e, 0); }
long __cdecl _spawnvp(int m, const char *n, const char *const *a) { return run(m, n, a, 0, 1); }
long __cdecl _spawnvpe(int m, const char *n, const char *const *a, const char *const *e) { return run(m, n, a, e, 1); }

long __cdecl _spawnl(int m, const char *n, const char *a0, ...)
{
    return run(m, n, listed(&a0, 0), 0, 0);
}

long __cdecl _spawnlp(int m, const char *n, const char *a0, ...)
{
    return run(m, n, listed(&a0, 0), 0, 1);
}

long __cdecl _spawnle(int m, const char *n, const char *a0, ...)
{
    const char *const *e;
    const char **a = listed(&a0, &e);
    return run(m, n, a, e, 0);
}

long __cdecl _spawnlpe(int m, const char *n, const char *a0, ...)
{
    const char *const *e;
    const char **a = listed(&a0, &e);
    return run(m, n, a, e, 1);
}

long __cdecl _execv(const char *n, const char *const *a) { return run(P_OVERLAY, n, a, 0, 0); }
long __cdecl _execve(const char *n, const char *const *a, const char *const *e) { return run(P_OVERLAY, n, a, e, 0); }
long __cdecl _execvp(const char *n, const char *const *a) { return run(P_OVERLAY, n, a, 0, 1); }
long __cdecl _execvpe(const char *n, const char *const *a, const char *const *e) { return run(P_OVERLAY, n, a, e, 1); }

long __cdecl _execl(const char *n, const char *a0, ...)
{
    return run(P_OVERLAY, n, listed(&a0, 0), 0, 0);
}

long __cdecl _execlp(const char *n, const char *a0, ...)
{
    return run(P_OVERLAY, n, listed(&a0, 0), 0, 1);
}

long __cdecl _execle(const char *n, const char *a0, ...)
{
    const char *const *e;
    const char **a = listed(&a0, &e);
    return run(P_OVERLAY, n, a, e, 0);
}

long __cdecl _execlpe(const char *n, const char *a0, ...)
{
    const char *const *e;
    const char **a = listed(&a0, &e);
    return run(P_OVERLAY, n, a, e, 1);
}

int __cdecl system(const char *cmd)
{
    const char *sh = getenv("COMSPEC");
    const char *argv[4];
    if (!cmd)
        return sh && exists(sh) ? 1 : 0;
    if (!sh)
        sh = "command.com";
    argv[0] = sh;
    argv[1] = "/c";
    argv[2] = cmd;
    argv[3] = 0;
    return (int)run(P_WAIT, sh, argv, 0, 1);
}

long __cdecl _cwait(int *status, long h, int action)
{
    DWORD code = 0;
    (void)action;
    if (WaitForSingleObject((HANDLE)h, 0xFFFFFFFFUL) == 0xFFFFFFFFUL || !GetExitCodeProcess((HANDLE)h, &code)) {
        crt_dosmaperr(GetLastError());
        if (crt_errno == EINVAL)
            crt_errno = ECHILD;
        return -1;
    }
    if (status)
        *status = (int)code;
    CloseHandle((HANDLE)h);
    return h;
}

/* pipes to a program: Win32s has none to give it */
FILE *__cdecl _popen(const char *cmd, const char *mode)
{
    (void)cmd, (void)mode;
    crt_errno = EINVAL;
    return 0;
}

int __cdecl _pclose(FILE *f)
{
    (void)f;
    crt_errno = EINVAL;
    return -1;
}

/* ---- the console: none ---- */

int __cdecl _kbhit(void)
{
    return 0;
}

int __cdecl _getch(void)
{
    return EOF;
}

int __cdecl _getche(void)
{
    return EOF;
}

int __cdecl _ungetch(int c)
{
    (void)c;
    return EOF;
}

int __cdecl _putch(int c)
{
    (void)c;
    return EOF;
}

int __cdecl _cputs(const char *s)
{
    (void)s;
    return -1;
}

char *__cdecl _cgets(char *b)
{
    (void)b;
    return 0;
}

int __cdecl _cprintf(const char *f, ...)
{
    (void)f;
    return -1;
}

int __cdecl _cscanf(const char *f, ...)
{
    (void)f;
    return EOF;
}
