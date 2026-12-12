/*
 * crt.h - w16's CRTDLL (Win32s's C run-time DLL, ARCHITECTURE.md 12.23a):
 * what its parts share. Native 32-bit code over KERNEL32, none of
 * OpenWatcom's run-time library; Microsoft's run-time ABI, since programs
 * built against CRTDLL reach into it: FILE as Microsoft's headers lay it
 * out (_ptr, _cnt, _base, _flag, _file, _charbuf, _bufsiz, _tmpfname; the
 * getc and putc macros use the first four), the stream flags' values,
 * _ctype's bits, errno through _errno(). Functions are cdecl.
 */
#ifndef CRT_H
#define CRT_H

typedef unsigned int size_t;
typedef unsigned short wchar_t;
typedef long time_t;
typedef long clock_t;
typedef unsigned short wint_t;
typedef char *va_list;
#define va_start(ap, last) ((ap) = (char *)&(last) + ((sizeof(last) + 3) & ~3))
#define va_arg(ap, t) (*(t *)(((ap) += ((sizeof(t) + 3) & ~3)) - ((sizeof(t) + 3) & ~3)))
#define va_end(ap) ((ap) = 0)
#define NULL ((void *)0)
#define EOF (-1)
#define WEOF ((wint_t)0xFFFF)

typedef unsigned long DWORD;
typedef unsigned short WORD;
typedef unsigned char BYTE;
typedef int BOOL;
typedef void *HANDLE;
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define K32 __stdcall

/* ---- FILE: Microsoft's layout ---- */
typedef struct {
    char *_ptr;
    int _cnt;
    char *_base;
    int _flag;
    int _file;
    int _charbuf;
    int _bufsiz;
    char *_tmpfname;
} FILE;

#define _IOREAD 0x0001
#define _IOWRT 0x0002
#define _IONBF 0x0004
#define _IOMYBUF 0x0008
#define _IOEOF 0x0010
#define _IOERR 0x0020
#define _IOSTRG 0x0040
#define _IORW 0x0080
#define _IOYOURBUF 0x0100
#define _IOSETVBUF 0x0400
#define _IOFBF 0x0000
#define _IOLBF 0x0040
#define BUFSIZ 512
#define NSTREAM 40                      /* (_iob's size: stdin, stdout, stderr and 37 more) */

extern FILE crt_iob[NSTREAM];

/* ---- descriptors ---- */
#define NFD 64
#define FD_OPEN 0x01
#define FD_EOF 0x02
#define FD_CRLF 0x04                    /* (a CR last read, its LF not yet seen) */
#define FD_PIPE 0x08
#define FD_APPEND 0x20
#define FD_DEV 0x40
#define FD_TEXT 0x80

typedef struct {
    HANDLE h;
    BYTE flags;
    char peek;                          /* (a byte read ahead in text mode; -1: none) */
    BYTE haspeek;
} FD;

extern FD crt_fd[NFD];

/* ---- errno ---- */
#define EPERM 1
#define ENOENT 2
#define ESRCH 3
#define EINTR 4
#define EIO 5
#define ENXIO 6
#define E2BIG 7
#define ENOEXEC 8
#define EBADF 9
#define ECHILD 10
#define EAGAIN 11
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define EXDEV 18
#define ENODEV 19
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define ENFILE 23
#define EMFILE 24
#define ENOTTY 25
#define EFBIG 27
#define ENOSPC 28
#define ESPIPE 29
#define EROFS 30
#define EMLINK 31
#define EPIPE 32
#define EDOM 33
#define ERANGE 34
#define EDEADLK 36
#define ENAMETOOLONG 38
#define ENOLCK 39
#define ENOSYS 40
#define ENOTEMPTY 41
#define EILSEQ 42

extern int crt_errno, crt_doserrno;
void crt_dosmaperr(DWORD e);            /* a Win32 error: _doserrno and errno */

/* ---- _ctype's bits ---- */
#define _UPPER 0x01
#define _LOWER 0x02
#define _DIGIT 0x04
#define _SPACE 0x08
#define _PUNCT 0x10
#define _CONTROL 0x20
#define _BLANK 0x40
#define _HEX 0x80
#define _LEADBYTE 0x8000
#define _ALPHA 0x0103
extern unsigned short crt_ctype[257];
extern BYTE crt_mbctype[257];

/* ---- KERNEL32 ---- */
HANDLE K32 GetProcessHeap(void);
HANDLE K32 HeapCreate(DWORD, DWORD, DWORD);
void *K32 HeapAlloc(HANDLE, DWORD, DWORD);
void *K32 HeapReAlloc(HANDLE, DWORD, void *, DWORD);
BOOL K32 HeapFree(HANDLE, DWORD, void *);
DWORD K32 HeapSize(HANDLE, DWORD, const void *);
HANDLE K32 CreateFileA(const char *, DWORD, DWORD, void *, DWORD, DWORD, HANDLE);
BOOL K32 ReadFile(HANDLE, void *, DWORD, DWORD *, void *);
BOOL K32 WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
DWORD K32 SetFilePointer(HANDLE, long, long *, DWORD);
BOOL K32 CloseHandle(HANDLE);
BOOL K32 FlushFileBuffers(HANDLE);
BOOL K32 SetEndOfFile(HANDLE);
DWORD K32 GetFileSize(HANDLE, DWORD *);
DWORD K32 GetFileType(HANDLE);
HANDLE K32 GetStdHandle(DWORD);
BOOL K32 SetStdHandle(DWORD, HANDLE);
DWORD K32 GetLastError(void);
void K32 SetLastError(DWORD);
void K32 ExitProcess(DWORD);
char *K32 GetCommandLineA(void);
char *K32 GetEnvironmentStrings(void);
DWORD K32 GetEnvironmentVariableA(const char *, char *, DWORD);
BOOL K32 SetEnvironmentVariableA(const char *, const char *);
DWORD K32 GetModuleFileNameA(HANDLE, char *, DWORD);
HANDLE K32 GetModuleHandleA(const char *);
HANDLE K32 LoadLibraryA(const char *);
BOOL K32 FreeLibrary(HANDLE);
void *K32 GetProcAddress(HANDLE, const char *);
DWORD K32 GetVersion(void);
DWORD K32 GetTickCount(void);
void K32 Sleep(DWORD);
BOOL K32 Beep(DWORD, DWORD);
BOOL K32 DeleteFileA(const char *);
BOOL K32 MoveFileA(const char *, const char *);
BOOL K32 CreateDirectoryA(const char *, void *);
BOOL K32 RemoveDirectoryA(const char *);
BOOL K32 SetCurrentDirectoryA(const char *);
DWORD K32 GetCurrentDirectoryA(DWORD, char *);
DWORD K32 GetFullPathNameA(const char *, DWORD, char *, char **);
DWORD K32 GetFileAttributesA(const char *);
BOOL K32 SetFileAttributesA(const char *, DWORD);
BOOL K32 GetDiskFreeSpaceA(const char *, DWORD *, DWORD *, DWORD *, DWORD *);
DWORD K32 GetLogicalDrives(void);
DWORD K32 GetTempPathA(DWORD, char *);
typedef struct { DWORD lo, hi; } FILETIME_;
typedef struct { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; } SYSTEMTIME_;
typedef struct {
    long Bias;
    wchar_t StandardName[32];
    SYSTEMTIME_ StandardDate;
    long StandardBias;
    wchar_t DaylightName[32];
    SYSTEMTIME_ DaylightDate;
    long DaylightBias;
} TZI_;
void K32 GetSystemTime(SYSTEMTIME_ *);
void K32 GetLocalTime(SYSTEMTIME_ *);
BOOL K32 SetLocalTime(const SYSTEMTIME_ *);
BOOL K32 SetSystemTime(const SYSTEMTIME_ *);
DWORD K32 GetTimeZoneInformation(TZI_ *);
BOOL K32 SystemTimeToFileTime(const SYSTEMTIME_ *, FILETIME_ *);
BOOL K32 FileTimeToSystemTime(const FILETIME_ *, SYSTEMTIME_ *);
BOOL K32 FileTimeToLocalFileTime(const FILETIME_ *, FILETIME_ *);
BOOL K32 LocalFileTimeToFileTime(const FILETIME_ *, FILETIME_ *);
BOOL K32 GetFileTime(HANDLE, FILETIME_ *, FILETIME_ *, FILETIME_ *);
BOOL K32 SetFileTime(HANDLE, const FILETIME_ *, const FILETIME_ *, const FILETIME_ *);
typedef struct {
    DWORD attr;
    FILETIME_ created, accessed, written;
    DWORD sizehi, sizelo, r0, r1;
    char name[260];
    char alt[14];
} FINDA_;
HANDLE K32 FindFirstFileA(const char *, FINDA_ *);
BOOL K32 FindNextFileA(HANDLE, FINDA_ *);
BOOL K32 FindClose(HANDLE);
BOOL K32 LockFile(HANDLE, DWORD, DWORD, DWORD, DWORD);
BOOL K32 UnlockFile(HANDLE, DWORD, DWORD, DWORD, DWORD);
BOOL K32 DuplicateHandle(HANDLE, HANDLE, HANDLE, HANDLE *, DWORD, BOOL, DWORD);
HANDLE K32 GetCurrentProcess(void);
DWORD K32 GetCurrentProcessId(void);
DWORD K32 GetCurrentThreadId(void);
HANDLE K32 GetCurrentThread(void);
unsigned int K32 GetACP(void);
typedef struct { unsigned int MaxCharSize; BYTE DefaultChar[2]; BYTE LeadByte[12]; } CPINFO_;
BOOL K32 GetCPInfo(unsigned int, CPINFO_ *);
int K32 MultiByteToWideChar(unsigned int, DWORD, const char *, int, wchar_t *, int);
int K32 WideCharToMultiByte(unsigned int, DWORD, const wchar_t *, int, char *, int, const char *, BOOL *);
void K32 RaiseException(DWORD, DWORD, DWORD, const DWORD *);
void K32 RtlUnwind(void *, void *, void *, void *);
unsigned int K32 SetErrorMode(unsigned int);
unsigned int K32 WinExec(const char *, unsigned int);
typedef struct {
    DWORD cb;
    char *res, *desk, *title;
    DWORD x, y, cx, cy, ccx, ccy, fill, flags;
    WORD show, r2;
    BYTE *r3;
    HANDLE in, out, err;
} STARTUPINFOA_;
typedef struct { HANDLE process, thread; DWORD pid, tid; } PROCINFO_;
BOOL K32 CreateProcessA(const char *, char *, void *, void *, BOOL, DWORD, void *, const char *, STARTUPINFOA_ *,
                        PROCINFO_ *);
DWORD K32 WaitForSingleObject(HANDLE, DWORD);
BOOL K32 GetExitCodeProcess(HANDLE, DWORD *);
HANDLE K32 CreateThread(void *, DWORD, void *, void *, DWORD, DWORD *);
void K32 ExitThread(DWORD);
BOOL K32 CreatePipe(HANDLE *, HANDLE *, void *, DWORD);
void K32 OutputDebugStringA(const char *);

#define GENERIC_READ 0x80000000UL
#define GENERIC_WRITE 0x40000000UL

/* ---- shared helpers ---- */
void *crt_malloc(size_t n);
void crt_free(void *p);
int crt_flush(FILE *f);
int crt_filbuf(FILE *f);
int crt_flsbuf(int c, FILE *f);
int crt_read(int fd, void *b, unsigned n);
int crt_write(int fd, const void *b, unsigned n);
int crt_close(int fd);
long crt_lseek(int fd, long off, int how);
int crt_newfd(HANDLE h, int flags);     /* a descriptor for a handle (-1, EMFILE: none) */
FILE *crt_getstream(void);              /* a free FILE (0: none) */
int crt_openflags(const char *mode, int *oflag, int *sflag);
void crt_initstdio(void);
void crt_initctype(void);
void crt_inittime(void);
void crt_lock(void);
void crt_unlock(void);

/* the formatting and scanning engines (printf.c, scanf.c): output through
   a callback; wide when w */
typedef int (*crt_out)(void *ctx, const char *s, int n);
int crt_format(crt_out out, void *ctx, const char *fmt, va_list ap);
int crt_wformat(crt_out out, void *ctx, const wchar_t *fmt, va_list ap);
typedef int (*crt_in)(void *ctx);       /* the next char, or EOF */
typedef void (*crt_unin)(void *ctx, int c);
int crt_scan(crt_in in, crt_unin un, void *ctx, const char *fmt, va_list ap);
int crt_wscan(crt_in in, crt_unin un, void *ctx, const wchar_t *fmt, va_list ap);

/* decimal digits of a double (conv.c): digits[] (no point), *dec (the
   point's place), *neg; ndig significant digits (mode 0) or digits after
   the point (mode 1) */
void crt_cvt(double v, int ndig, int mode, char *digits, int *dec, int *neg);
double crt_strtod(const char *s, char **end, int *range);

/* ---- the public functions the parts call each other's ---- */
void *__cdecl malloc(size_t);
void __cdecl free(void *);
void *__cdecl realloc(void *, size_t);
void *__cdecl memcpy(void *, const void *, size_t);
void *__cdecl memmove(void *, const void *, size_t);
void *__cdecl memset(void *, int, size_t);
size_t __cdecl strlen(const char *);
char *__cdecl strcpy(char *, const char *);
char *__cdecl strcat(char *, const char *);
char *__cdecl strchr(const char *, int);
char *__cdecl strrchr(const char *, int);
int __cdecl strcmp(const char *, const char *);
int __cdecl _stricmp(const char *, const char *);
int __cdecl _strnicmp(const char *, const char *, size_t);
char *__cdecl strncpy(char *, const char *, size_t);
size_t __cdecl wcslen(const wchar_t *);
int __cdecl tolower(int);
int __cdecl toupper(int);
int __cdecl isspace(int);
int __cdecl isdigit(int);
int __cdecl isalpha(int);
int __cdecl isxdigit(int);
int __cdecl islower(int);
int __cdecl isupper(int);
int __cdecl memcmp(const void *, const void *, size_t);
int __cdecl strncmp(const char *, const char *, size_t);
char *__cdecl strncat(char *, const char *, size_t);
double __cdecl strtod(const char *, char **);
int __cdecl remove(const char *);
wint_t __cdecl fputwc(wint_t, FILE *);
wint_t __cdecl fgetwc(FILE *);
char *__cdecl strerror(int);
wchar_t __cdecl towlower(wchar_t);
wchar_t __cdecl towupper(wchar_t);
int __cdecl sprintf(char *, const char *, ...);
char *__cdecl getenv(const char *);
void __cdecl exit(int);
void __cdecl _exit(int);
int __cdecl fclose(FILE *);
int __cdecl fflush(FILE *);
int __cdecl fputs(const char *, FILE *);
char *__cdecl _strdup(const char *);
long __cdecl strtol(const char *, char **, int);
unsigned long __cdecl strtoul(const char *, char **, int);
time_t __cdecl time(time_t *);

#define LOWER(c) ((c) >= 'A' && (c) <= 'Z' ? (c) + 32 : (c))

#endif
