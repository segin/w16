/*
 * io.c - w16's CRTDLL: descriptors (_open, _read, _write, _lseek, _close
 * and the rest of io.h) over KERNEL32's files, and the file system's
 * functions (_access, _chmod, _stat, _findfirst, directories, drives,
 * paths). Text mode (the default, or _fmode's): a read turns CR LF into
 * LF and stops at ^Z, a write turns LF into CR LF (W32CRT: the 18 bytes
 * written for two lines of 8, read back 16).
 */
#include "crt.h"

#define O_RDONLY 0x0000
#define O_WRONLY 0x0001
#define O_RDWR 0x0002
#define O_APPEND 0x0008
#define O_CREAT 0x0100
#define O_TRUNC 0x0200
#define O_EXCL 0x0400
#define O_TEXT 0x4000
#define O_BINARY 0x8000
#define O_NOINHERIT 0x0080
#define O_TEMPORARY 0x0040
#define S_IWRITE 0x0080
#define SH_DENYRW 0x10
#define SH_DENYWR 0x20
#define SH_DENYRD 0x30
#define SH_DENYNO 0x40

FD crt_fd[NFD];
extern int crt_fmode_dll;
static int umask_;

#define FDOK(fd) ((unsigned)(fd) < NFD && (crt_fd[fd].flags & FD_OPEN))

static int badfd(void)
{
    crt_errno = EBADF;
    crt_doserrno = 0;
    return -1;
}

int crt_newfd(HANDLE h, int flags)
{
    int i;
    for (i = 0; i < NFD; i++)
        if (!(crt_fd[i].flags & FD_OPEN)) {
            crt_fd[i].h = h;
            crt_fd[i].flags = (BYTE)(flags | FD_OPEN);
            crt_fd[i].haspeek = 0;
            return i;
        }
    crt_errno = EMFILE;
    crt_doserrno = 0;
    return -1;
}

void crt_initfd(void)
{
    static const DWORD std[3] = { (DWORD)-10, (DWORD)-11, (DWORD)-12 };
    int i;
    for (i = 0; i < 3; i++) {
        HANDLE h = GetStdHandle(std[i]);
        if (h && h != INVALID_HANDLE_VALUE) {
            DWORD t = GetFileType(h);
            crt_fd[i].h = h;
            crt_fd[i].flags = FD_OPEN | FD_TEXT | (t == 2 ? FD_DEV : t == 3 ? FD_PIPE : 0);
        }
    }
}

int __cdecl _sopen(const char *name, int oflag, int shflag, ...)
{
    DWORD acc, share, disp, attr = 0x80;
    HANDLE h;
    int fd, f = 0;
    va_list ap;
    int pmode = 0;
    if (oflag & O_CREAT) {
        va_start(ap, shflag);
        pmode = va_arg(ap, int);
        va_end(ap);
    }
    switch (oflag & 3) {
    case O_RDONLY: acc = GENERIC_READ; break;
    case O_WRONLY: acc = GENERIC_WRITE; break;
    case O_RDWR: acc = GENERIC_READ | GENERIC_WRITE; break;
    default:
        crt_errno = EINVAL;
        return -1;
    }
    switch (shflag) {
    case SH_DENYRW: share = 0; break;
    case SH_DENYWR: share = 1; break;
    case SH_DENYRD: share = 2; break;
    default: share = 3; break;
    }
    if ((oflag & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL))
        disp = 1;                       /* CREATE_NEW */
    else if ((oflag & (O_CREAT | O_TRUNC)) == (O_CREAT | O_TRUNC))
        disp = 2;                       /* CREATE_ALWAYS */
    else if (oflag & O_CREAT)
        disp = 4;                       /* OPEN_ALWAYS */
    else if (oflag & O_TRUNC)
        disp = 5;                       /* TRUNCATE_EXISTING */
    else
        disp = 3;                       /* OPEN_EXISTING */
    if ((oflag & O_CREAT) && !((pmode & ~umask_) & S_IWRITE))
        attr = 1;                       /* read-only */
    h = CreateFileA(name, acc, share, 0, disp, attr, 0);
    if (h == INVALID_HANDLE_VALUE) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    {
        DWORD t = GetFileType(h);
        if (t == 2)
            f |= FD_DEV;
        else if (t == 3)
            f |= FD_PIPE;
    }
    if (oflag & O_APPEND)
        f |= FD_APPEND;
    if (!(oflag & O_BINARY) && ((oflag & O_TEXT) || crt_fmode_dll != O_BINARY))
        f |= FD_TEXT;
    fd = crt_newfd(h, f);
    if (fd < 0) {
        CloseHandle(h);
        return -1;
    }
    return fd;
}

int __cdecl _open(const char *name, int oflag, ...)
{
    va_list ap;
    int pmode;
    va_start(ap, oflag);
    pmode = va_arg(ap, int);
    va_end(ap);
    return _sopen(name, oflag, SH_DENYNO, pmode);
}

int __cdecl _creat(const char *name, int pmode)
{
    return _sopen(name, O_CREAT | O_TRUNC | O_RDWR, SH_DENYNO, pmode);
}

int crt_close(int fd)
{
    if (!FDOK(fd))
        return badfd();
    if (fd > 2 || !(crt_fd[fd].flags & (FD_DEV | FD_PIPE)))
        if (!CloseHandle(crt_fd[fd].h)) {
            crt_dosmaperr(GetLastError());
            crt_fd[fd].flags = 0;
            return -1;
        }
    crt_fd[fd].flags = 0;
    return 0;
}

int __cdecl _close(int fd)
{
    return crt_close(fd);
}

/* a raw read: n bytes or fewer, 0 at the end */
static int raw_read(int fd, char *b, unsigned n)
{
    DWORD got = 0;
    if (!ReadFile(crt_fd[fd].h, b, n, &got, 0)) {
        DWORD e = GetLastError();
        if (e == 109)                   /* ERROR_BROKEN_PIPE: the end */
            return 0;
        crt_dosmaperr(e);
        return -1;
    }
    return (int)got;
}

int crt_read(int fd, void *buf, unsigned n)
{
    char *b = (char *)buf, *d;
    int got, i, out;
    if (!FDOK(fd))
        return badfd();
    if (!n || (crt_fd[fd].flags & FD_EOF))
        return 0;
    if (crt_fd[fd].haspeek) {
        *b = crt_fd[fd].peek;
        crt_fd[fd].haspeek = 0;
        got = 1 + (n > 1 ? raw_read(fd, b + 1, n - 1) : 0);
        if (got < 1)
            got = 1;
    } else
        got = raw_read(fd, b, n);
    if (got <= 0 || !(crt_fd[fd].flags & FD_TEXT))
        return got;
    /* text: CR LF to LF, ^Z the end */
    for (i = out = 0, d = b; i < got; i++) {
        char c = b[i];
        if (c == 0x1A) {
            if (!(crt_fd[fd].flags & FD_DEV)) {
                crt_fd[fd].flags |= FD_EOF;
                /* (back to the ^Z, for a later seek's sake: UNVERIFIED) */
            }
            break;
        }
        if (c == '\r') {
            if (i + 1 < got) {
                if (b[i + 1] == '\n') {
                    d[out++] = '\n';
                    i++;
                } else
                    d[out++] = '\r';
            } else {
                /* a CR last: look at the next byte */
                char nx;
                int k = raw_read(fd, &nx, 1);
                if (k == 1 && nx == '\n')
                    d[out++] = '\n';
                else {
                    d[out++] = '\r';
                    if (k == 1) {
                        if (crt_fd[fd].flags & (FD_DEV | FD_PIPE)) {
                            crt_fd[fd].peek = nx;
                            crt_fd[fd].haspeek = 1;
                        } else
                            SetFilePointer(crt_fd[fd].h, -1, 0, 1);
                    }
                }
            }
            continue;
        }
        d[out++] = c;
    }
    return out;
}

int __cdecl _read(int fd, void *b, unsigned n)
{
    return crt_read(fd, b, n);
}

int crt_write(int fd, const void *buf, unsigned n)
{
    const char *b = (const char *)buf;
    DWORD done;
    if (!FDOK(fd))
        return badfd();
    if (crt_fd[fd].flags & FD_APPEND)
        SetFilePointer(crt_fd[fd].h, 0, 0, 2);
    if (!(crt_fd[fd].flags & FD_TEXT)) {
        if (!WriteFile(crt_fd[fd].h, b, n, &done, 0)) {
            crt_dosmaperr(GetLastError());
            return -1;
        }
        if (done < n && !(crt_fd[fd].flags & FD_DEV)) {
            crt_errno = ENOSPC;
            crt_doserrno = 0;
            return -1;
        }
        return (int)done;
    }
    {
        /* text: LF to CR LF, through a buffer */
        char t[512];
        unsigned i = 0, k;
        while (i < n) {
            for (k = 0; i < n && k < sizeof t - 1; i++) {
                if (b[i] == '\n')
                    t[k++] = '\r';
                t[k++] = b[i];
            }
            if (!WriteFile(crt_fd[fd].h, t, k, &done, 0)) {
                crt_dosmaperr(GetLastError());
                return -1;
            }
            if (done < k) {
                crt_errno = ENOSPC;
                crt_doserrno = 0;
                return -1;
            }
        }
        return (int)n;
    }
}

int __cdecl _write(int fd, const void *b, unsigned n)
{
    return crt_write(fd, b, n);
}

long crt_lseek(int fd, long off, int how)
{
    DWORD r;
    if (!FDOK(fd))
        return badfd();
    if ((unsigned)how > 2) {
        crt_errno = EINVAL;
        return -1;
    }
    r = SetFilePointer(crt_fd[fd].h, off, 0, (DWORD)how);
    if (r == 0xFFFFFFFFUL) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    crt_fd[fd].flags &= ~FD_EOF;
    crt_fd[fd].haspeek = 0;
    return (long)r;
}

long __cdecl _lseek(int fd, long off, int how)
{
    return crt_lseek(fd, off, how);
}

long __cdecl _tell(int fd)
{
    return crt_lseek(fd, 0, 1);
}

long __cdecl _filelength(int fd)
{
    DWORD n;
    if (!FDOK(fd))
        return badfd();
    n = GetFileSize(crt_fd[fd].h, 0);
    if (n == 0xFFFFFFFFUL) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    return (long)n;
}

int __cdecl _eof(int fd)
{
    long here, end;
    if (!FDOK(fd))
        return badfd();
    here = crt_lseek(fd, 0, 1);
    end = crt_lseek(fd, 0, 2);
    if (here < 0 || end < 0)
        return -1;
    crt_lseek(fd, here, 0);
    return here >= end;
}

int __cdecl _chsize(int fd, long size)
{
    long here;
    if (!FDOK(fd))
        return badfd();
    here = crt_lseek(fd, 0, 1);
    if (crt_lseek(fd, size, 0) < 0 || !SetEndOfFile(crt_fd[fd].h)) {
        crt_errno = EACCES;
        return -1;
    }
    crt_lseek(fd, here, 0);
    return 0;
}

int __cdecl _commit(int fd)
{
    if (!FDOK(fd))
        return badfd();
    if (!FlushFileBuffers(crt_fd[fd].h) && !(crt_fd[fd].flags & FD_DEV)) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    return 0;
}

int __cdecl _dup(int fd)
{
    HANDLE h;
    int n;
    if (!FDOK(fd))
        return badfd();
    if (!DuplicateHandle(GetCurrentProcess(), crt_fd[fd].h, GetCurrentProcess(), &h, 0, 1, 2)) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    n = crt_newfd(h, crt_fd[fd].flags & ~FD_OPEN);
    if (n < 0)
        CloseHandle(h);
    return n;
}

int __cdecl _dup2(int a, int b)
{
    HANDLE h;
    if (!FDOK(a) || (unsigned)b >= NFD)
        return badfd();
    if (!DuplicateHandle(GetCurrentProcess(), crt_fd[a].h, GetCurrentProcess(), &h, 0, 1, 2)) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    if (crt_fd[b].flags & FD_OPEN)
        crt_close(b);
    crt_fd[b].h = h;
    crt_fd[b].flags = crt_fd[a].flags;
    crt_fd[b].haspeek = 0;
    return 0;
}

int __cdecl _isatty(int fd)
{
    return FDOK(fd) ? (crt_fd[fd].flags & FD_DEV) != 0 : 0;
}

int __cdecl _setmode(int fd, int mode)
{
    int old;
    if (!FDOK(fd))
        return badfd();
    old = (crt_fd[fd].flags & FD_TEXT) ? O_TEXT : O_BINARY;
    if (mode == O_TEXT)
        crt_fd[fd].flags |= FD_TEXT;
    else if (mode == O_BINARY)
        crt_fd[fd].flags &= ~FD_TEXT;
    else {
        crt_errno = EINVAL;
        return -1;
    }
    return old;
}

int __cdecl _locking(int fd, int mode, long n)
{
    long here;
    BOOL ok;
    int tries = (mode == 1 || mode == 4) ? 10 : 1;  /* _LK_LOCK, _LK_RLCK: ten tries */
    if (!FDOK(fd))
        return badfd();
    here = crt_lseek(fd, 0, 1);
    if (mode == 0) {                    /* _LK_UNLCK */
        ok = UnlockFile(crt_fd[fd].h, (DWORD)here, 0, (DWORD)n, 0);
    } else {
        do {
            ok = LockFile(crt_fd[fd].h, (DWORD)here, 0, (DWORD)n, 0);
            if (!ok && --tries)
                Sleep(1000);
        } while (!ok && tries);
    }
    if (!ok) {
        crt_errno = EACCES;
        return -1;
    }
    return 0;
}

long __cdecl _get_osfhandle(int fd)
{
    if (!FDOK(fd)) {
        badfd();
        return -1;
    }
    return (long)crt_fd[fd].h;
}

int __cdecl _open_osfhandle(long h, int flags)
{
    int f = 0;
    DWORD t = GetFileType((HANDLE)h);
    if (flags & O_APPEND)
        f |= FD_APPEND;
    if (flags & O_TEXT)
        f |= FD_TEXT;
    if (t == 2)
        f |= FD_DEV;
    else if (t == 3)
        f |= FD_PIPE;
    return crt_newfd((HANDLE)h, f);
}

int __cdecl _pipe(int *fds, unsigned size, int mode)
{
    HANDLE r, w;
    int a, b;
    struct { DWORD n; void *sd; BOOL inh; } sa;
    sa.n = sizeof sa;
    sa.sd = 0;
    sa.inh = !(mode & O_NOINHERIT);
    if (!CreatePipe(&r, &w, &sa, size)) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    a = crt_newfd(r, FD_PIPE | ((mode & O_BINARY) ? 0 : FD_TEXT));
    b = a < 0 ? -1 : crt_newfd(w, FD_PIPE | ((mode & O_BINARY) ? 0 : FD_TEXT));
    if (b < 0) {
        if (a >= 0)
            crt_fd[a].flags = 0;
        CloseHandle(r);
        CloseHandle(w);
        return -1;
    }
    fds[0] = a;
    fds[1] = b;
    return 0;
}

int __cdecl _umask(int m)
{
    int o = umask_;
    umask_ = m & 0x180;
    return o;
}

/* ---- the file system ---- */

int __cdecl _access(const char *name, int mode)
{
    DWORD a = GetFileAttributesA(name);
    if (a == 0xFFFFFFFFUL) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    if ((a & 1) && (mode & 2)) {
        crt_errno = EACCES;
        return -1;
    }
    return 0;
}

int __cdecl _chmod(const char *name, int mode)
{
    DWORD a = GetFileAttributesA(name);
    if (a == 0xFFFFFFFFUL) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    a = (mode & S_IWRITE) ? a & ~1UL : a | 1;
    if (!SetFileAttributesA(name, a)) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    return 0;
}

int __cdecl remove(const char *name)
{
    if (!DeleteFileA(name)) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    return 0;
}

int __cdecl _unlink(const char *name)
{
    return remove(name);
}

int __cdecl rename(const char *a, const char *b)
{
    if (!MoveFileA(a, b)) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    return 0;
}

int __cdecl _mkdir(const char *d)
{
    if (!CreateDirectoryA(d, 0)) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    return 0;
}

int __cdecl _rmdir(const char *d)
{
    if (!RemoveDirectoryA(d)) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    return 0;
}

int __cdecl _chdir(const char *d)
{
    if (!SetCurrentDirectoryA(d)) {
        crt_dosmaperr(GetLastError());
        return -1;
    }
    return 0;
}

char *__cdecl _getcwd(char *buf, int n)
{
    char t[260];
    DWORD l = GetCurrentDirectoryA(sizeof t, t);
    if (!l || l >= sizeof t) {
        crt_dosmaperr(GetLastError());
        return 0;
    }
    if (!buf) {
        int m = (int)l + 1 > n ? (int)l + 1 : n;
        buf = (char *)malloc(m);
        if (!buf) {
            crt_errno = ENOMEM;
            return 0;
        }
    } else if ((int)l + 1 > n) {
        crt_errno = ERANGE;
        return 0;
    }
    return strcpy(buf, t);
}

int __cdecl _getdrive(void)
{
    char t[260];
    if (!GetCurrentDirectoryA(sizeof t, t) || t[1] != ':')
        return 0;
    return toupper((BYTE)t[0]) - 'A' + 1;
}

int __cdecl _chdrive(int d)
{
    char t[3];
    if (d < 1 || d > 26) {
        crt_errno = EACCES;
        return -1;
    }
    t[0] = (char)('A' + d - 1);
    t[1] = ':';
    t[2] = 0;
    if (!SetCurrentDirectoryA(t)) {
        crt_errno = EACCES;
        return -1;
    }
    return 0;
}

char *__cdecl _getdcwd(int drive, char *buf, int n)
{
    char t[260], d[4];
    DWORD l;
    if (!drive || drive == _getdrive())
        return _getcwd(buf, n);
    d[0] = (char)('A' + drive - 1);
    d[1] = ':';
    d[2] = '.';
    d[3] = 0;
    l = GetFullPathNameA(d, sizeof t, t, 0);
    if (!l || l >= sizeof t) {
        crt_errno = EACCES;
        return 0;
    }
    if (!buf) {
        buf = (char *)malloc((int)l + 1 > n ? l + 1 : (DWORD)n);
        if (!buf)
            return 0;
    } else if ((int)l + 1 > n) {
        crt_errno = ERANGE;
        return 0;
    }
    return strcpy(buf, t);
}

unsigned long __cdecl _getdrives(void)
{
    return GetLogicalDrives();
}

struct diskfree { unsigned total, avail, sectors, bytes; };

unsigned __cdecl _getdiskfree(unsigned drive, struct diskfree *df)
{
    char r[4];
    DWORD spc, bps, fr, tot;
    char *root = 0;
    if (drive) {
        r[0] = (char)('A' + drive - 1);
        r[1] = ':';
        r[2] = '\\';
        r[3] = 0;
        root = r;
    }
    if (!GetDiskFreeSpaceA(root, &spc, &bps, &fr, &tot))
        return GetLastError();
    df->total = tot;
    df->avail = fr;
    df->sectors = spc;
    df->bytes = bps;
    return 0;
}

char *__cdecl _fullpath(char *buf, const char *rel, size_t n)
{
    char t[260];
    DWORD l;
    if (!rel || !*rel)
        return _getcwd(buf, (int)n);
    l = GetFullPathNameA(rel, sizeof t, t, 0);
    if (!l || l >= sizeof t) {
        crt_errno = ENOENT;
        return 0;
    }
    if (!buf) {
        buf = (char *)malloc(l + 1);
        if (!buf)
            return 0;
    } else if (l + 1 > n) {
        crt_errno = ERANGE;
        return 0;
    }
    return strcpy(buf, t);
}

void __cdecl _makepath(char *p, const char *drive, const char *dir, const char *fname, const char *ext)
{
    *p = 0;
    if (drive && *drive) {
        p[0] = drive[0];
        p[1] = ':';
        p[2] = 0;
    }
    if (dir && *dir) {
        strcat(p, dir);
        if (dir[strlen(dir) - 1] != '\\' && dir[strlen(dir) - 1] != '/')
            strcat(p, "\\");
    }
    if (fname)
        strcat(p, fname);
    if (ext && *ext) {
        if (*ext != '.')
            strcat(p, ".");
        strcat(p, ext);
    }
}

void __cdecl _splitpath(const char *path, char *drive, char *dir, char *fname, char *ext)
{
    const char *p = path, *last = 0, *dot = 0, *e;
    if (p[0] && p[1] == ':') {
        if (drive) {
            drive[0] = p[0];
            drive[1] = ':';
            drive[2] = 0;
        }
        p += 2;
    } else if (drive)
        *drive = 0;
    for (e = p; *e; e++) {
        if (*e == '\\' || *e == '/')
            last = e + 1;
        else if (*e == '.')
            dot = e;
    }
    if (last) {
        if (dir) {
            int n = (int)(last - p);
            if (n > 255)
                n = 255;
            memcpy(dir, p, n);
            dir[n] = 0;
        }
        p = last;
    } else if (dir)
        *dir = 0;
    if (dot && dot >= p) {
        if (fname) {
            int n = (int)(dot - p);
            if (n > 255)
                n = 255;
            memcpy(fname, p, n);
            fname[n] = 0;
        }
        if (ext)
            strcpy(ext, dot);
    } else {
        if (fname)
            strcpy(fname, p);
        if (ext)
            *ext = 0;
    }
}

void __cdecl _searchenv(const char *name, const char *var, char *path)
{
    const char *list;
    char t[260];
    *path = 0;
    if (GetFileAttributesA(name) != 0xFFFFFFFFUL) {
        _fullpath(path, name, 260);
        return;
    }
    list = getenv(var);
    if (!list)
        return;
    while (*list) {
        int n = 0;
        while (*list && *list != ';' && n < 250)
            t[n++] = *list++;
        if (*list == ';')
            list++;
        if (!n)
            continue;
        if (t[n - 1] != '\\' && t[n - 1] != '/')
            t[n++] = '\\';
        t[n] = 0;
        strcat(t, name);
        if (GetFileAttributesA(t) != 0xFFFFFFFFUL) {
            strcpy(path, t);
            return;
        }
    }
}

char *__cdecl _mktemp(char *tpl)
{
    int n = (int)strlen(tpl), i, k;
    static int seq;
    unsigned pid = (unsigned)GetCurrentProcessId();
    if (n < 6) {
        crt_errno = EINVAL;
        return 0;
    }
    for (i = n - 6; i < n; i++)
        if (tpl[i] != 'X') {
            crt_errno = EINVAL;
            return 0;
        }
    for (i = n - 2; i >= n - 6; i--) {
        tpl[i] = (char)('0' + pid % 10);
        pid /= 10;
    }
    for (k = 0; k < 26; k++) {
        tpl[n - 1] = (char)('a' + (seq + k) % 26);
        if (GetFileAttributesA(tpl) == 0xFFFFFFFFUL) {
            seq += k + 1;
            return tpl;
        }
    }
    crt_errno = EEXIST;
    return 0;
}

/* ---- times as time_t (seconds since 1970, UTC) ---- */

/* (64-bit arithmetic in 32-bit pieces: OpenWatcom's 64-bit division is
   its run-time library's, which CRTDLL does not link) */
static void add64(DWORD *hi, DWORD *lo, DWORD bhi, DWORD blo)
{
    DWORD l = *lo + blo;
    *hi += bhi + (l < blo);
    *lo = l;
}

/* hi:lo / d, the quotient's low 32 bits (it fits for the dates here) */
static DWORD div64(DWORD hi, DWORD lo, DWORD d)
{
    DWORD q = 0, r = 0;
    int i;
    for (i = 63; i >= 0; i--) {
        DWORD bit = i >= 32 ? (hi >> (i - 32)) & 1 : (lo >> i) & 1;
        DWORD top = r & 0x80000000UL;
        r = (r << 1) | bit;
        if (top || r >= d) {
            r -= d;
            if (i < 32)
                q |= 1UL << i;
        }
    }
    return q;
}

/* a * b, 32 by 32 into 64 */
static void mul64(DWORD a, DWORD b, DWORD *hi, DWORD *lo)
{
    DWORD al = a & 0xFFFF, ah = a >> 16, bl = b & 0xFFFF, bh = b >> 16;
    DWORD ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    DWORD mid = lh + hl, carry = mid < lh ? 0x10000UL : 0;
    *lo = ll + (mid << 16);
    *hi = hh + (mid >> 16) + carry + (*lo < ll);
}

#define EPOCH_HI 0x019DB1DEUL           /* 116444736000000000: 1970 in FILETIME ticks */
#define EPOCH_LO 0xD53E8000UL

time_t crt_ft_to_time(const FILETIME_ *ft)
{
    DWORD hi = ft->hi, lo = ft->lo;
    if (hi < EPOCH_HI || (hi == EPOCH_HI && lo < EPOCH_LO))
        return 0;
    add64(&hi, &lo, ~EPOCH_HI, ~EPOCH_LO);  /* - EPOCH (two's complement: + ~E + 1) */
    add64(&hi, &lo, 0, 1);
    return (time_t)div64(hi, lo, 10000000UL);
}

void crt_time_to_ft(time_t t, FILETIME_ *ft)
{
    DWORD hi, lo;
    mul64((DWORD)t, 10000000UL, &hi, &lo);
    add64(&hi, &lo, EPOCH_HI, EPOCH_LO);
    ft->lo = lo;
    ft->hi = hi;
}

struct crt_stat {
    unsigned int st_dev;
    unsigned short st_ino;
    unsigned short st_mode;
    short st_nlink;
    short st_uid;
    short st_gid;
    unsigned int st_rdev;
    long st_size;
    time_t st_atime;
    time_t st_mtime;
    time_t st_ctime;
};

#define S_IFDIR 0x4000
#define S_IFCHR 0x2000
#define S_IFIFO 0x1000
#define S_IFREG 0x8000
#define S_IREAD 0x0100
#define S_IEXEC 0x0040

static unsigned short mode_of(const char *name, DWORD attr)
{
    unsigned short m = (attr & 0x10) ? S_IFDIR | S_IEXEC : S_IFREG;
    const char *e = strrchr(name, '.');
    m |= S_IREAD;
    if (!(attr & 1))
        m |= S_IWRITE;
    if (e && (!_stricmp(e, ".exe") || !_stricmp(e, ".com") || !_stricmp(e, ".bat") || !_stricmp(e, ".cmd")))
        m |= S_IEXEC;
    /* the owner's bits for group and others too */
    m |= (m & 0x1C0) >> 3 | (m & 0x1C0) >> 6;
    return m;
}

int __cdecl _stat(const char *name, struct crt_stat *st)
{
    FINDA_ fd;
    HANDLE h;
    char full[260];
    int drive;
    if (!name || strchr(name, '?') || strchr(name, '*')) {
        crt_errno = ENOENT;
        return -1;
    }
    h = FindFirstFileA(name, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        /* a root directory has no entry of its own */
        DWORD a = GetFileAttributesA(name);
        if (a == 0xFFFFFFFFUL || !(a & 0x10)) {
            crt_errno = ENOENT;
            return -1;
        }
        memset(&fd, 0, sizeof fd);
        fd.attr = a;
    } else
        FindClose(h);
    memset(st, 0, sizeof *st);
    _fullpath(full, name, sizeof full);
    drive = full[1] == ':' ? toupper((BYTE)full[0]) - 'A' : _getdrive() - 1;
    st->st_dev = st->st_rdev = (unsigned)drive;
    st->st_mode = mode_of(name, fd.attr);
    st->st_nlink = 1;
    st->st_size = (long)fd.sizelo;
    st->st_mtime = crt_ft_to_time(&fd.written);
    st->st_atime = fd.accessed.lo || fd.accessed.hi ? crt_ft_to_time(&fd.accessed) : st->st_mtime;
    st->st_ctime = fd.created.lo || fd.created.hi ? crt_ft_to_time(&fd.created) : st->st_mtime;
    return 0;
}

int __cdecl _fstat(int fd, struct crt_stat *st)
{
    FILETIME_ c, a, w;
    if (!FDOK(fd))
        return badfd();
    memset(st, 0, sizeof *st);
    st->st_nlink = 1;
    if (crt_fd[fd].flags & (FD_DEV | FD_PIPE)) {
        st->st_mode = (crt_fd[fd].flags & FD_DEV) ? S_IFCHR : S_IFIFO;
        st->st_dev = st->st_rdev = (unsigned)fd;
        return 0;
    }
    st->st_mode = S_IFREG | S_IREAD | S_IWRITE | (S_IREAD | S_IWRITE) >> 3 | (S_IREAD | S_IWRITE) >> 6;
    st->st_size = (long)GetFileSize(crt_fd[fd].h, 0);
    if (GetFileTime(crt_fd[fd].h, &c, &a, &w)) {
        st->st_mtime = crt_ft_to_time(&w);
        st->st_atime = a.lo || a.hi ? crt_ft_to_time(&a) : st->st_mtime;
        st->st_ctime = c.lo || c.hi ? crt_ft_to_time(&c) : st->st_mtime;
    }
    return 0;
}

struct crt_utimbuf { time_t actime, modtime; };

int __cdecl _futime(int fd, struct crt_utimbuf *t)
{
    FILETIME_ a, m;
    if (!FDOK(fd))
        return badfd();
    crt_time_to_ft(t ? t->actime : time(0), &a);
    crt_time_to_ft(t ? t->modtime : time(0), &m);
    if (!SetFileTime(crt_fd[fd].h, 0, &a, &m)) {
        crt_errno = EINVAL;
        return -1;
    }
    return 0;
}

int __cdecl _utime(const char *name, struct crt_utimbuf *t)
{
    int fd = _sopen(name, O_RDWR | O_BINARY, SH_DENYNO), r;
    if (fd < 0)
        return -1;
    r = _futime(fd, t);
    crt_close(fd);
    return r;
}

/* ---- _findfirst ---- */

struct crt_finddata {
    unsigned attrib;
    time_t time_create, time_access, time_write;
    unsigned long size;
    char name[260];
};

static void find_out(const FINDA_ *f, struct crt_finddata *d)
{
    d->attrib = f->attr == 0x80 ? 0 : f->attr;     /* (FILE_ATTRIBUTE_NORMAL is _A_NORMAL, 0) */
    d->time_write = crt_ft_to_time(&f->written);
    d->time_create = f->created.lo || f->created.hi ? crt_ft_to_time(&f->created) : -1;
    d->time_access = f->accessed.lo || f->accessed.hi ? crt_ft_to_time(&f->accessed) : -1;
    d->size = f->sizelo;
    strcpy(d->name, f->name);
}

long __cdecl _findfirst(const char *spec, struct crt_finddata *d)
{
    FINDA_ f;
    HANDLE h = FindFirstFileA(spec, &f);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        crt_errno = (e == 2 || e == 3 || e == 18) ? ENOENT : e == 8 ? ENOMEM : EINVAL;
        return -1;
    }
    find_out(&f, d);
    return (long)h;
}

int __cdecl _findnext(long h, struct crt_finddata *d)
{
    FINDA_ f;
    if (!FindNextFileA((HANDLE)h, &f)) {
        DWORD e = GetLastError();
        crt_errno = (e == 18 || e == 2) ? ENOENT : EINVAL;
        return -1;
    }
    find_out(&f, d);
    return 0;
}

int __cdecl _findclose(long h)
{
    if (!FindClose((HANDLE)h)) {
        crt_errno = EINVAL;
        return -1;
    }
    return 0;
}
