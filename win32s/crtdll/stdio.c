/*
 * stdio.c - w16's CRTDLL: streams. FILE as Microsoft lays it out, _iob an
 * array of them (stdin, stdout, stderr first), and the contract its getc
 * and putc macros keep with _filbuf and _flsbuf: _cnt the bytes left in
 * the buffer to read or the room left to write, _ptr the next one. A
 * stream on a device is unbuffered; others have a 4 KB buffer (or
 * setvbuf's). Reading and writing alternate on a "+" stream through a
 * flush or a seek.
 */
#include "crt.h"

#define STREAMBUF 4096

FILE crt_iob[NSTREAM];
static char sbuf[3][STREAMBUF];         /* (the standard streams' buffers) */
static int lockdepth;

void crt_lock(void)
{
    lockdepth++;
}

void crt_unlock(void)
{
    lockdepth--;
}

void crt_initstdio(void)
{
    int i;
    for (i = 0; i < 3; i++) {
        FILE *f = &crt_iob[i];
        f->_file = i;
        f->_flag = i ? _IOWRT : _IOREAD;
        if (!(crt_fd[i].flags & FD_OPEN))
            f->_flag = 0;               /* (no handle: an empty slot, as fdopen would leave it) */
    }
}

FILE *crt_getstream(void)
{
    int i;
    for (i = 3; i < NSTREAM; i++)
        if (!(crt_iob[i]._flag & (_IOREAD | _IOWRT | _IORW))) {
            FILE *f = &crt_iob[i];
            f->_ptr = f->_base = 0;
            f->_cnt = 0;
            f->_bufsiz = 0;
            f->_tmpfname = 0;
            return f;
        }
    crt_errno = EMFILE;
    return 0;
}

static void getbuf(FILE *f)
{
    if (f->_base || (f->_flag & _IONBF))
        return;
    if (crt_fd[f->_file].flags & FD_DEV) {
        f->_flag |= _IONBF;
        return;
    }
    if (f < crt_iob + 3) {
        f->_base = sbuf[f - crt_iob];
        f->_flag |= _IOYOURBUF;
    } else {
        f->_base = (char *)malloc(STREAMBUF);
        if (!f->_base) {
            f->_flag |= _IONBF;
            return;
        }
        f->_flag |= _IOMYBUF;
    }
    f->_bufsiz = STREAMBUF;
    f->_ptr = f->_base;
    f->_cnt = 0;
}

int crt_flush(FILE *f)
{
    int r = 0;
    if ((f->_flag & (_IOREAD | _IOWRT)) == _IOWRT && f->_base && (f->_flag & (_IOMYBUF | _IOYOURBUF))) {
        int n = (int)(f->_ptr - f->_base);
        if (n > 0 && crt_write(f->_file, f->_base, (unsigned)n) != n) {
            f->_flag |= _IOERR;
            r = EOF;
        }
    }
    if (f->_flag & _IORW)
        f->_flag &= ~(_IOREAD | _IOWRT);
    f->_ptr = f->_base;
    f->_cnt = 0;
    return r;
}

int __cdecl fflush(FILE *f)
{
    int i, r = 0;
    if (f)
        return crt_flush(f);
    for (i = 0; i < NSTREAM; i++)
        if (crt_iob[i]._flag & _IOWRT)
            if (crt_flush(&crt_iob[i]))
                r = EOF;
    return r;
}

int __cdecl _flushall(void)
{
    int i, n = 0;
    for (i = 0; i < NSTREAM; i++)
        if (crt_iob[i]._flag & (_IOREAD | _IOWRT | _IORW)) {
            crt_flush(&crt_iob[i]);
            n++;
        }
    return n;
}

/* the buffer empty: read more; the first byte back, the rest in _cnt */
int crt_filbuf(FILE *f)
{
    int n;
    if (!(f->_flag & (_IOREAD | _IORW)) || (f->_flag & _IOSTRG)) {
        if (f->_flag & _IOSTRG)
            f->_flag |= _IOEOF;
        f->_cnt = 0;
        return EOF;
    }
    if (f->_flag & _IOWRT) {
        if (!(f->_flag & _IORW)) {
            f->_flag |= _IOERR;
            f->_cnt = 0;
            return EOF;
        }
        crt_flush(f);
    }
    f->_flag |= _IOREAD;
    getbuf(f);
    if (f->_flag & _IONBF) {
        unsigned char c;
        n = crt_read(f->_file, &c, 1);
        f->_cnt = 0;
        if (n <= 0) {
            f->_flag |= n ? _IOERR : _IOEOF;
            return EOF;
        }
        return c;
    }
    n = crt_read(f->_file, f->_base, (unsigned)f->_bufsiz);
    if (n <= 0) {
        f->_flag |= n ? _IOERR : _IOEOF;
        f->_cnt = 0;
        f->_ptr = f->_base;
        return EOF;
    }
    f->_ptr = f->_base + 1;
    f->_cnt = n - 1;
    return (unsigned char)*f->_base;
}

int __cdecl _filbuf(FILE *f)
{
    return crt_filbuf(f);
}

/* the buffer full (or none yet): write it out, then c */
int crt_flsbuf(int c, FILE *f)
{
    if (!(f->_flag & (_IOWRT | _IORW)) || (f->_flag & _IOSTRG)) {
        f->_flag |= _IOERR;
        f->_cnt = 0;
        return EOF;
    }
    if (f->_flag & _IOREAD) {
        if (!(f->_flag & _IORW) || !(f->_flag & _IOEOF)) {
            if (!(f->_flag & _IORW)) {
                f->_flag |= _IOERR;
                f->_cnt = 0;
                return EOF;
            }
        }
        f->_ptr = f->_base;
        f->_flag &= ~(_IOREAD | _IOEOF);
    }
    f->_flag |= _IOWRT;
    getbuf(f);
    if (f->_flag & _IONBF) {
        char b = (char)c;
        f->_cnt = 0;
        if (crt_write(f->_file, &b, 1) != 1) {
            f->_flag |= _IOERR;
            return EOF;
        }
        return c & 0xFF;
    }
    if (f->_ptr > f->_base) {
        int n = (int)(f->_ptr - f->_base);
        if (crt_write(f->_file, f->_base, (unsigned)n) != n) {
            f->_flag |= _IOERR;
            f->_ptr = f->_base;
            f->_cnt = 0;
            return EOF;
        }
    }
    f->_ptr = f->_base;
    *f->_ptr++ = (char)c;
    f->_cnt = f->_bufsiz - 1;
    return c & 0xFF;
}

int __cdecl _flsbuf(int c, FILE *f)
{
    return crt_flsbuf(c, f);
}

/* ---- opening and closing ---- */

int crt_openflags(const char *mode, int *oflag, int *sflag)
{
    int o, s;
    extern int crt_fmode_dll, crt_commode_dll;
    (void)crt_commode_dll;
    switch (*mode++) {
    case 'r': o = 0x0000; s = _IOREAD; break;                  /* O_RDONLY */
    case 'w': o = 0x0001 | 0x0100 | 0x0200; s = _IOWRT; break; /* O_WRONLY | O_CREAT | O_TRUNC */
    case 'a': o = 0x0001 | 0x0100 | 0x0008; s = _IOWRT; break; /* O_WRONLY | O_CREAT | O_APPEND */
    default:
        crt_errno = EINVAL;
        return -1;
    }
    for (; *mode; mode++)
        switch (*mode) {
        case '+':
            o = (o & ~3) | 0x0002;
            s = _IORW;
            break;
        case 'b': o |= 0x8000; break;
        case 't': o |= 0x4000; break;
        case 'c': case 'n': break;      /* (commit modes) */
        default: break;
        }
    if (!(o & (0x8000 | 0x4000)))
        o |= crt_fmode_dll == 0x8000 ? 0x8000 : 0x4000;
    *oflag = o;
    *sflag = s;
    return 0;
}

int __cdecl _sopen(const char *, int, int, ...);

FILE *__cdecl _fsopen(const char *name, const char *mode, int share)
{
    int o, s, fd;
    FILE *f;
    if (!name || !mode || crt_openflags(mode, &o, &s))
        return 0;
    f = crt_getstream();
    if (!f)
        return 0;
    fd = _sopen(name, o, share, 0x0180);
    if (fd < 0)
        return 0;
    f->_file = fd;
    f->_flag = s;
    return f;
}

FILE *__cdecl fopen(const char *name, const char *mode)
{
    return _fsopen(name, mode, 0x40);   /* SH_DENYNO */
}

FILE *__cdecl _fdopen(int fd, const char *mode)
{
    int o, s;
    FILE *f;
    if ((unsigned)fd >= NFD || !(crt_fd[fd].flags & FD_OPEN) || crt_openflags(mode, &o, &s))
        return 0;
    f = crt_getstream();
    if (!f)
        return 0;
    f->_file = fd;
    f->_flag = s;
    return f;
}

static void release(FILE *f)
{
    if (f->_flag & _IOMYBUF)
        free(f->_base);
    f->_base = f->_ptr = 0;
    f->_cnt = 0;
    f->_bufsiz = 0;
    f->_flag = 0;
}

int __cdecl fclose(FILE *f)
{
    int r = 0;
    if (!f || !(f->_flag & (_IOREAD | _IOWRT | _IORW))) {
        crt_errno = EINVAL;
        return EOF;
    }
    if (!(f->_flag & _IOSTRG)) {
        if (crt_flush(f))
            r = EOF;
        if (crt_close(f->_file))
            r = EOF;
        if (f->_tmpfname) {
            remove(f->_tmpfname);
            free(f->_tmpfname);
            f->_tmpfname = 0;
        }
    }
    release(f);
    return r;
}

int __cdecl _fcloseall(void)
{
    int i, n = 0;
    for (i = 3; i < NSTREAM; i++)
        if (crt_iob[i]._flag & (_IOREAD | _IOWRT | _IORW)) {
            fclose(&crt_iob[i]);
            n++;
        }
    return n;
}

void crt_closeall(void)
{
    int i;
    for (i = 0; i < NSTREAM; i++)
        if (crt_iob[i]._flag & (_IOWRT | _IORW))
            crt_flush(&crt_iob[i]);
    _fcloseall();
}

FILE *__cdecl freopen(const char *name, const char *mode, FILE *f)
{
    int o, s, fd;
    if (!f || crt_openflags(mode, &o, &s))
        return 0;
    if (f->_flag & (_IOREAD | _IOWRT | _IORW))
        fclose(f);
    fd = _sopen(name, o, 0x40, 0x0180);
    if (fd < 0)
        return 0;
    f->_file = fd;
    f->_flag = s;
    f->_ptr = f->_base = 0;
    f->_cnt = 0;
    return f;
}

int __cdecl _fileno(FILE *f)
{
    return f->_file;
}

int __cdecl feof(FILE *f)
{
    return f->_flag & _IOEOF;
}

int __cdecl ferror(FILE *f)
{
    return f->_flag & _IOERR;
}

void __cdecl clearerr(FILE *f)
{
    f->_flag &= ~(_IOERR | _IOEOF);
    crt_fd[f->_file & (NFD - 1)].flags &= ~FD_EOF;
}

int __cdecl setvbuf(FILE *f, char *buf, int mode, size_t size)
{
    if ((mode != _IOFBF && mode != _IOLBF && mode != _IONBF) ||
        (mode != _IONBF && (size < 2 || size > 0x7FFFFFFFUL)))
        return -1;
    crt_flush(f);
    if (f->_flag & _IOMYBUF)
        free(f->_base);
    f->_flag &= ~(_IOMYBUF | _IOYOURBUF | _IONBF | _IOSETVBUF);
    f->_base = f->_ptr = 0;
    f->_cnt = 0;
    if (mode == _IONBF) {
        f->_flag |= _IONBF;
        return 0;
    }
    size &= ~1U;
    if (!buf) {
        buf = (char *)malloc(size);
        if (!buf)
            return -1;
        f->_flag |= _IOMYBUF;
    } else
        f->_flag |= _IOYOURBUF;
    f->_flag |= _IOSETVBUF;
    f->_base = f->_ptr = buf;
    f->_bufsiz = (int)size;
    return 0;
}

void __cdecl setbuf(FILE *f, char *buf)
{
    setvbuf(f, buf, buf ? _IOFBF : _IONBF, BUFSIZ);
}

/* ---- characters ---- */

#define GETC(f) (--(f)->_cnt >= 0 ? 0xFF & *(f)->_ptr++ : crt_filbuf(f))
#define PUTC(c, f) (--(f)->_cnt >= 0 ? 0xFF & (*(f)->_ptr++ = (char)(c)) : crt_flsbuf((c), (f)))

int __cdecl fgetc(FILE *f)
{
    return GETC(f);
}

int __cdecl getc(FILE *f)
{
    return GETC(f);
}

int __cdecl getchar(void)
{
    return GETC(&crt_iob[0]);
}

int __cdecl _fgetchar(void)
{
    return GETC(&crt_iob[0]);
}

int __cdecl fputc(int c, FILE *f)
{
    return PUTC(c, f);
}

int __cdecl putc(int c, FILE *f)
{
    return PUTC(c, f);
}

int __cdecl putchar(int c)
{
    return PUTC(c, &crt_iob[1]);
}

int __cdecl _fputchar(int c)
{
    return PUTC(c, &crt_iob[1]);
}

int __cdecl ungetc(int c, FILE *f)
{
    if (c == EOF || !(f->_flag & (_IOREAD | _IORW)) || ((f->_flag & _IOWRT) && !(f->_flag & _IORW)))
        return EOF;
    if (!f->_base)
        getbuf(f);
    if (f->_ptr == f->_base) {
        if (f->_cnt || (f->_flag & _IONBF)) {
            if (f->_flag & _IONBF) {
                /* (an unbuffered stream: one byte in _charbuf) */
                f->_base = f->_ptr = (char *)&f->_charbuf;
                f->_bufsiz = 1;
            } else
                return EOF;
        } else
            f->_ptr++;
    }
    if (f->_flag & _IOSTRG) {
        if (*(f->_ptr - 1) != (char)c) {
            f->_ptr--;
            return EOF;
        }
    }
    *--f->_ptr = (char)c;
    f->_cnt++;
    f->_flag &= ~_IOEOF;
    f->_flag |= _IOREAD;
    return c & 0xFF;
}

int __cdecl _getw(FILE *f)
{
    int w = 0, i;
    unsigned char *p = (unsigned char *)&w;
    for (i = 0; i < 4; i++) {
        int c = GETC(f);
        if (c == EOF)
            return EOF;
        p[i] = (unsigned char)c;
    }
    return w;
}

int __cdecl _putw(int w, FILE *f)
{
    unsigned char *p = (unsigned char *)&w;
    int i;
    for (i = 0; i < 4; i++)
        if (PUTC(p[i], f) == EOF)
            return EOF;
    return w;
}

char *__cdecl fgets(char *s, int n, FILE *f)
{
    char *p = s;
    if (n <= 0)
        return 0;
    while (--n > 0) {
        int c = GETC(f);
        if (c == EOF) {
            if (p == s)
                return 0;
            break;
        }
        *p++ = (char)c;
        if (c == '\n')
            break;
    }
    *p = 0;
    return s;
}

char *__cdecl gets(char *s)
{
    char *p = s;
    int c;
    while ((c = GETC(&crt_iob[0])) != '\n') {
        if (c == EOF) {
            if (p == s)
                return 0;
            break;
        }
        *p++ = (char)c;
    }
    *p = 0;
    return s;
}

int __cdecl fputs(const char *s, FILE *f)
{
    for (; *s; s++)
        if (PUTC((BYTE)*s, f) == EOF)
            return EOF;
    return 0;
}

int __cdecl puts(const char *s)
{
    if (fputs(s, &crt_iob[1]) == EOF || PUTC('\n', &crt_iob[1]) == EOF)
        return EOF;
    return 0;
}

int crt_fputs_err(const char *s)
{
    return fputs(s, &crt_iob[2]);
}

size_t __cdecl fread(void *buf, size_t size, size_t n, FILE *f)
{
    char *b = (char *)buf;
    DWORD total = (DWORD)size * n, left = total;
    if (!total)
        return 0;
    while (left) {
        if (f->_cnt > 0) {
            DWORD k = (DWORD)f->_cnt < left ? (DWORD)f->_cnt : left;
            memcpy(b, f->_ptr, k);
            f->_ptr += k;
            f->_cnt -= (int)k;
            b += k;
            left -= k;
        } else {
            int c = crt_filbuf(f);
            if (c == EOF)
                break;
            *b++ = (char)c;
            left--;
        }
    }
    return (size_t)((total - left) / size);
}

size_t __cdecl fwrite(const void *buf, size_t size, size_t n, FILE *f)
{
    const char *b = (const char *)buf;
    DWORD total = (DWORD)size * n, left = total;
    if (!total)
        return 0;
    while (left) {
        if (f->_cnt > 0 && (f->_flag & _IOWRT)) {
            DWORD k = (DWORD)f->_cnt < left ? (DWORD)f->_cnt : left;
            memcpy(f->_ptr, b, k);
            f->_ptr += k;
            f->_cnt -= (int)k;
            b += k;
            left -= k;
        } else {
            if (crt_flsbuf((BYTE)*b, f) == EOF)
                break;
            b++;
            left--;
        }
    }
    return (size_t)((total - left) / size);
}

/* ---- positions ---- */

long __cdecl ftell(FILE *f)
{
    long pos = crt_lseek(f->_file, 0, 1);
    if (pos < 0)
        return -1;
    if (f->_flag & _IOWRT && f->_base) {
        long r = pos + (long)(f->_ptr - f->_base);
        if (crt_fd[f->_file].flags & FD_TEXT) {
            /* each LF waiting in the buffer goes out as CR LF (W32CRT:
               18 after two lines of 8 written) */
            char *q;
            for (q = f->_base; q < f->_ptr; q++)
                if (*q == '\n')
                    r++;
        }
        return r;
    }
    if ((f->_flag & _IOREAD) && f->_cnt > 0) {
        long r = pos - f->_cnt;
        if (crt_fd[f->_file].flags & FD_TEXT) {
            /* each LF in what is left stood for CR LF on the disk */
            int i;
            for (i = 0; i < f->_cnt; i++)
                if (f->_ptr[i] == '\n')
                    r--;
        }
        return r;
    }
    return pos;
}

int __cdecl fseek(FILE *f, long off, int how)
{
    if ((unsigned)how > 2) {
        crt_errno = EINVAL;
        return -1;
    }
    if (how == 1) {
        off += ftell(f);
        how = 0;
    }
    crt_flush(f);
    f->_flag &= ~_IOEOF;
    if (f->_flag & _IORW)
        f->_flag &= ~(_IOREAD | _IOWRT);
    return crt_lseek(f->_file, off, how) < 0 ? -1 : 0;
}

void __cdecl rewind(FILE *f)
{
    fseek(f, 0, 0);
    f->_flag &= ~_IOERR;
}

int __cdecl fgetpos(FILE *f, long *pos)
{
    *pos = ftell(f);
    return *pos < 0 ? -1 : 0;
}

int __cdecl fsetpos(FILE *f, const long *pos)
{
    return fseek(f, *pos, 0);
}

/* ---- temporary files ---- */

char *__cdecl tmpnam(char *s)
{
    static char buf[16];
    static unsigned seq;
    char *p = s ? s : buf;
    do {
        seq++;
        sprintf(p, "\\s%x.", (unsigned)GetCurrentProcessId() & 0xFFF);
        {
            char t[8];
            sprintf(t, "%u", seq % 1000);
            strcat(p, t);
        }
    } while (GetFileAttributesA(p) != 0xFFFFFFFFUL && seq < 32767);
    return p;
}

char *__cdecl _tempnam(const char *dir, const char *prefix)
{
    const char *d = getenv("TMP");
    char *r;
    static unsigned seq;
    int n;
    if (!d || GetFileAttributesA(d) == 0xFFFFFFFFUL)
        d = dir;
    if (!d || GetFileAttributesA(d) == 0xFFFFFFFFUL)
        d = "\\";
    n = (int)strlen(d) + (prefix ? (int)strlen(prefix) : 0) + 16;
    r = (char *)malloc(n);
    if (!r)
        return 0;
    do {
        int l;
        strcpy(r, d);
        l = (int)strlen(r);
        if (l && r[l - 1] != '\\' && r[l - 1] != '/')
            strcat(r, "\\");
        if (prefix)
            strcat(r, prefix);
        sprintf(r + strlen(r), "%u", ++seq);
    } while (GetFileAttributesA(r) != 0xFFFFFFFFUL && seq < 65535);
    return r;
}

FILE *__cdecl tmpfile(void)
{
    char *name = (char *)malloc(16);
    FILE *f;
    if (!name)
        return 0;
    tmpnam(name);
    f = fopen(name, "w+b");
    if (!f) {
        free(name);
        return 0;
    }
    f->_tmpfname = name;
    return f;
}

int __cdecl _rmtmp(void)
{
    int i, n = 0;
    for (i = 3; i < NSTREAM; i++)
        if (crt_iob[i]._tmpfname && (crt_iob[i]._flag & (_IOREAD | _IOWRT | _IORW))) {
            fclose(&crt_iob[i]);
            n++;
        }
    return n;
}

/* ---- wide characters on streams (a wide character a byte, through the
   code page) ---- */

wint_t __cdecl fgetwc(FILE *f)
{
    int c = GETC(f);
    wchar_t w;
    char b = (char)c;
    if (c == EOF)
        return WEOF;
    if (MultiByteToWideChar(0, 0, &b, 1, &w, 1) != 1)
        return (wint_t)c;
    return w;
}

wint_t __cdecl _fgetwchar(void)
{
    return fgetwc(&crt_iob[0]);
}

wint_t __cdecl fputwc(wint_t w, FILE *f)
{
    char b[4];
    wchar_t c = (wchar_t)w;
    int n = WideCharToMultiByte(0, 0, &c, 1, b, sizeof b, 0, 0), i;
    if (n <= 0) {
        crt_errno = EILSEQ;
        return WEOF;
    }
    for (i = 0; i < n; i++)
        if (PUTC((BYTE)b[i], f) == EOF)
            return WEOF;
    return w;
}

wint_t __cdecl _fputwchar(wint_t w)
{
    return fputwc(w, &crt_iob[1]);
}

wint_t __cdecl ungetwc(wint_t w, FILE *f)
{
    char b[4];
    wchar_t c = (wchar_t)w;
    int n = WideCharToMultiByte(0, 0, &c, 1, b, sizeof b, 0, 0);
    if (w == WEOF || n != 1)
        return WEOF;
    return ungetc((BYTE)b[0], f) == EOF ? WEOF : w;
}

/* perror: "s: text" on stderr */
char *__cdecl strerror(int);

void __cdecl perror(const char *s)
{
    if (s && *s) {
        fputs(s, &crt_iob[2]);
        fputs(": ", &crt_iob[2]);
    }
    fputs(strerror(crt_errno), &crt_iob[2]);
    fputs("\n", &crt_iob[2]);
    crt_flush(&crt_iob[2]);
}
