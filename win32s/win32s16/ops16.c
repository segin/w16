/*
 * ops16.c - the 16-bit services w16's W32SKRNL calls (DOS files,
 * directories, KERNEL), and the task that runs a Win32 program: WIN32S16's
 * ordinal 2, WIN32S.EXE's entry (ARCHITECTURE.md 12.21, 12.23).
 *
 * The services are FAR PASCAL functions of DWORD arguments, called through
 * thunk32_api16_std (W32S_CALL16); their 16:16 addresses go to W32SKRNL in
 * W32S_Init's boot block, in the order of W32SKRNL's W16OP_* (w32skrnl.h).
 * Pointers arrive as Win32 addresses: strings are copied in through the
 * flat selector, buffers for DOS get a selector of their own. This is w16's
 * own contract between its WIN32S16 and W32SKRNL; Microsoft's two talk
 * through the dispatchers of docs/notes/win32s16-dispatch.md.
 */
#include "win32s16.h"

typedef struct {
    WORD ax, bx, cx, dx, si, di, ds, es, flags;
} W32S_DOSREGS;
extern int __cdecl __far w32s_int21(W32S_DOSREGS FAR *r);

/* a Win32 string into buf (cut to size) */
static void str_in(DWORD w32, char *buf, WORD size)
{
    WORD i;
    buf[0] = 0;
    if (!w32 || !w32s_flat_ds)
        return;
    for (i = 0; i + 1 < size; i++) {
        w32s_flat_read(w32s_flat_ds, w32 + i, buf + i, 1);
        if (!buf[i])
            return;
    }
    buf[i] = 0;
}

static void put_dw(DWORD w32, DWORD v)
{
    if (w32 && w32s_flat_ds)
        w32s_flat_write(w32s_flat_ds, w32, &v, 4);
}

/* a data selector over a Win32 buffer (at most 64K - 1 bytes from it) */
static WORD sel_over(DWORD w32, WORD len)
{
    WORD s = AllocSelector(w32s_cur_ds());
    if (!s)
        return 0;
    SetSelectorBase(s, W32S_W32_TO_LIN(w32));
    SetSelectorLimit(s, len ? len - 1 : 0);
    return s;
}

/* a DOS call on a path (DS:DX); the result's AX, or FFFFFFFFh with the
   error at err */
static DWORD dos_path(WORD ax, WORD cx, DWORD path, DWORD err)
{
    char p[260];
    W32S_DOSREGS r;
    str_in(path, p, sizeof p);
    w32s_zero(&r, sizeof r);
    r.ax = ax;
    r.cx = cx;
    r.dx = OFFSETOF((char FAR *)p);
    r.ds = r.es = SELECTOROF((char FAR *)p);
    if (w32s_int21(&r)) {
        put_dw(err, r.ax);
        return 0xFFFFFFFFUL;
    }
    put_dw(err, 0);
    return r.ax;
}

static DWORD dos_h(WORD ax, WORD bx, WORD cx, WORD dx, DWORD err, DWORD FAR *dxax)
{
    W32S_DOSREGS r;
    w32s_zero(&r, sizeof r);
    r.ax = ax;
    r.bx = bx;
    r.cx = cx;
    r.dx = dx;
    r.ds = r.es = w32s_cur_ds();
    if (w32s_int21(&r)) {
        put_dw(err, r.ax);
        return 0xFFFFFFFFUL;
    }
    put_dw(err, 0);
    if (dxax)
        *dxax = MAKELONG(r.ax, r.dx);
    return r.ax;
}

DWORD W32S16API op_open(DWORD path, DWORD mode, DWORD err)
{
    return dos_path((WORD)(0x3D00u | (mode & 0xFFu)), 0, path, err);
}

DWORD W32S16API op_create(DWORD path, DWORD attr, DWORD err)
{
    return dos_path(0x3C00u, (WORD)attr, path, err);
}

/* read or write through a selector over the buffer, 32K at a time */
static DWORD rw(WORD ah, DWORD h, DWORD buf, DWORD len, DWORD err)
{
    DWORD done = 0;
    if (!len) {                         /* (a write of 0: the file ends here) */
        if (ah == 0x40)
            return dos_h(0x4000u, (WORD)h, 0, 0, err, NULL) == 0xFFFFFFFFUL ? 0xFFFFFFFFUL : 0;
        put_dw(err, 0);
        return 0;
    }
    while (done < len) {
        WORD k = len - done > 0x8000UL ? 0x8000u : (WORD)(len - done);
        WORD s = sel_over(buf + done, k);
        W32S_DOSREGS r;
        if (!s) {
            put_dw(err, 8);             /* (ERROR_NOT_ENOUGH_MEMORY) */
            return done ? done : 0xFFFFFFFFUL;
        }
        w32s_zero(&r, sizeof r);
        r.ax = (WORD)(ah << 8);
        r.bx = (WORD)h;
        r.cx = k;
        r.dx = 0;
        r.ds = s;
        r.es = w32s_cur_ds();
        if (w32s_int21(&r)) {
            FreeSelector(s);
            put_dw(err, r.ax);
            return done ? done : 0xFFFFFFFFUL;
        }
        FreeSelector(s);
        done += r.ax;
        if (r.ax < k)
            break;                      /* the file's end, or the disk full */
    }
    put_dw(err, 0);
    return done;
}

DWORD W32S16API op_read(DWORD h, DWORD buf, DWORD len, DWORD err)
{
    return rw(0x3F, h, buf, len, err);
}

DWORD W32S16API op_write(DWORD h, DWORD buf, DWORD len, DWORD err)
{
    return rw(0x40, h, buf, len, err);
}

DWORD W32S16API op_seek(DWORD h, DWORD off, DWORD origin, DWORD err)
{
    DWORD pos = 0;
    if (dos_h((WORD)(0x4200u | (origin & 3u)), (WORD)h, HIWORD(off), LOWORD(off), err, &pos)
        == 0xFFFFFFFFUL)
        return 0xFFFFFFFFUL;
    return pos;
}

DWORD W32S16API op_close(DWORD h, DWORD err)
{
    return dos_h(0x3E00u, (WORD)h, 0, 0, err, NULL) == 0xFFFFFFFFUL ? 0 : 1;
}

DWORD W32S16API op_delete(DWORD path, DWORD err)
{
    return dos_path(0x4100u, 0, path, err) == 0xFFFFFFFFUL ? 0 : 1;
}

/* the attributes (set 0), or set them (set 1: val) */
DWORD W32S16API op_attr(DWORD path, DWORD set, DWORD val, DWORD err)
{
    char p[260];
    W32S_DOSREGS r;
    str_in(path, p, sizeof p);
    w32s_zero(&r, sizeof r);
    r.ax = set ? 0x4301u : 0x4300u;
    r.cx = (WORD)val;
    r.dx = OFFSETOF((char FAR *)p);
    r.ds = r.es = SELECTOROF((char FAR *)p);
    if (w32s_int21(&r)) {
        put_dw(err, r.ax);
        return 0xFFFFFFFFUL;
    }
    put_dw(err, 0);
    return set ? 1 : r.cx;
}

DWORD W32S16API op_dup(DWORD h, DWORD err)
{
    return dos_h(0x4500u, (WORD)h, 0, 0, err, NULL);
}

DWORD W32S16API op_commit(DWORD h, DWORD err)
{
    return dos_h(0x6800u, (WORD)h, 0, 0, err, NULL) == 0xFFFFFFFFUL ? 0 : 1;
}

DWORD W32S16API op_version(void)
{
    return GetVersion();
}

DWORD W32S16API op_ticks(void)
{
    return GetTickCount();
}

static DWORD dir_out(DWORD buf, DWORD n, char *d, WORD len)
{
    if (!buf || n <= len)
        return len + 1;                 /* (the size needed) */
    w32s_flat_write(w32s_flat_ds, buf, d, len + 1);
    return len;
}

DWORD W32S16API op_windir(DWORD buf, DWORD n)
{
    char d[144];
    WORD len = (WORD)GetWindowsDirectory(d, sizeof d);
    return dir_out(buf, n, d, len);
}

DWORD W32S16API op_sysdir(DWORD buf, DWORD n)
{
    char d[144];
    WORD len = (WORD)GetSystemDirectory(d, sizeof d);
    return dir_out(buf, n, d, len);
}

/* "C:\DIR" (DOS's current drive and directory) */
DWORD W32S16API op_curdir(DWORD buf, DWORD n)
{
    char d[80];
    W32S_DOSREGS r;
    w32s_zero(&r, sizeof r);
    r.ax = 0x1900u;
    r.ds = r.es = w32s_cur_ds();
    w32s_int21(&r);
    d[0] = (char)('A' + (r.ax & 0xFF));
    d[1] = ':';
    d[2] = '\\';
    w32s_zero(&r, sizeof r);
    r.ax = 0x4700u;
    r.dx = 0;
    r.si = OFFSETOF((char FAR *)(d + 3));
    r.ds = r.es = SELECTOROF((char FAR *)(d + 3));
    if (w32s_int21(&r))
        d[3] = 0;
    return dir_out(buf, n, d, w32s_slen(d));
}

DWORD W32S16API op_setdir(DWORD path)
{
    char p[260];
    W32S_DOSREGS r;
    str_in(path, p, sizeof p);
    if (p[0] && p[1] == ':') {
        w32s_zero(&r, sizeof r);
        r.ax = 0x0E00u;
        r.dx = (WORD)(w32s_upper(p[0]) - 'A');
        r.ds = r.es = w32s_cur_ds();
        w32s_int21(&r);
    }
    w32s_zero(&r, sizeof r);
    r.ax = 0x3B00u;
    r.dx = OFFSETOF((char FAR *)p);
    r.ds = r.es = SELECTOROF((char FAR *)p);
    return w32s_int21(&r) ? 0 : 1;
}

DWORD W32S16API op_yield(void)
{
    Yield();
    return 0;
}

DWORD W32S16API op_debugstr(DWORD s)
{
    char b[256];
    str_in(s, b, sizeof b);
    OutputDebugString(b);
    return 0;
}

DWORD W32S16API op_fatal(DWORD s)
{
    char b[256];
    str_in(s, b, sizeof b);
    FatalAppExit(0, b);
    return 0;
}

/* a Win32 DLL's 16-bit module (modtab.c; UNVERIFIED for w16's own kernel:
   none made yet) */
DWORD W32S16API op_regdll(DWORD name, DWORD base)
{
    (void)name, (void)base;
    return 0;
}

DWORD W32S16API op_unregdll(DWORD h)
{
    (void)h;
    return 0;
}

/* a data selector over the TIB for FS */
DWORD W32S16API op_fssel(DWORD base, DWORD size)
{
    return sel_over(base, size > 0xFFFFUL ? 0xFFFFu : (WORD)size);
}

#ifdef W32S16_TRACE
static void dbg_hex(const char *what, DWORD v)
{
    char b[40];
    WORD i = 0, k;
    while (what[i] && i < 24) {
        b[i] = what[i];
        i++;
    }
    for (k = 0; k < 8; k++)
        b[i++] = "0123456789ABCDEF"[(v >> (28 - 4 * k)) & 15];
    b[i++] = '\r';
    b[i++] = '\n';
    b[i] = 0;
    OutputDebugString(b);
}
#endif

/* a 16-bit module's procedure: by name, or by ordinal (a "name" below
   10000h) */
DWORD W32S16API op_getproc16(DWORD module, DWORD name)
{
    char m[32], n[64];
    HMODULE h;
    str_in(module, m, sizeof m);
    h = GetModuleHandle(m);
    if (!h) {
        /* loaded now, for good (OLE 2's libraries: OLE32 asks for them
           when a program first uses OLE); "NAME" is NAME.DLL */
        char f[40];
        int i, dot = 0;
        for (i = 0; m[i] && i < 31; i++)
            if ((f[i] = m[i]) == '.')
                dot = 1;
        f[i] = 0;
        if (!dot)
            lstrcat(f, ".DLL");
        h = LoadLibrary(f);
        if ((UINT)h < 32)
            return 0;
    }
    if (name < 0x10000UL)
        return (DWORD)GetProcAddress(h, MAKEINTRESOURCE((WORD)name));
    str_in(name, n, sizeof n);
    return (DWORD)GetProcAddress(h, n);
}

/* a 16:16 pointer over a Win32 buffer (its own selector; op_freeptr16
   gives it back) */
/* DPMI 0000h: CX consecutive descriptors (0: none) */
extern WORD dpmi_alloc_desc(WORD n);
#pragma aux dpmi_alloc_desc = \
    "xor ax, ax" "int 31h" "sbb dx, dx" "not dx" "and ax, dx" \
    parm [cx] value [ax] modify [dx];

/* 64 KB and over: tiled selectors, each the next 64 KB, 8 apart (KERNEL's
   __AHINCR), the first one's limit the whole buffer's, as a huge global
   block's are (DIB bits for SetDIBits and StretchDIBits) */
static WORD sel_huge(DWORD w32, DWORD len)
{
    WORD n = (WORD)((len + 0xFFFFUL) >> 16), i, s;
    DWORD lin = W32S_W32_TO_LIN(w32);
    s = dpmi_alloc_desc(n);
    if (!s)
        return 0;
    for (i = 0; i < n; i++) {
        WORD t = s + (i << 3);
        DWORD off = (DWORD)i << 16;
        SetSelectorBase(t, lin + off);
        SetSelectorLimit(t, len - off - 1);
    }
    return s;
}

DWORD W32S16API op_ptr16(DWORD w32, DWORD len)
{
    WORD s;
    if (!w32)
        return 0;
    if (len >= 0x10000UL)
        s = sel_huge(w32, len);
    else
        s = sel_over(w32, len ? (WORD)len : 1u);
    return s ? MAKELONG(0, s) : 0;
}

DWORD W32S16API op_freeptr16(DWORD p)
{
#ifdef W32S16_TRACE
    if (HIWORD(p) && GetSelectorLimit(HIWORD(p)) >= 7) {
        DWORD FAR *d = (DWORD FAR *)MAKELP(HIWORD(p), 0);
        dbg_hex("W32S16 free ", p);
        dbg_hex("W32S16  base ", GetSelectorBase(HIWORD(p)));
        dbg_hex("W32S16  w0 ", d[0]);
        dbg_hex("W32S16  w1 ", d[1]);
    }
#endif
    if (HIWORD(p)) {
        DWORD lim = GetSelectorLimit(HIWORD(p));
        WORD n = lim > 0xFFFFUL ? (WORD)((lim >> 16) + 1) : 1u, i;
        for (i = 0; i < n; i++)
            FreeSelector(HIWORD(p) + (i << 3));
    }
    return 0;
}

/* a 16-bit procedure that calls a Win32 one (thunk.c: W32S_CB_WNDPROC
   for window procedures, W32S_CB_WORDS for others) */
DWORD W32S16API op_cb16(DWORD target32, DWORD nwords, DWORD mode, DWORD data)
{
    DWORD r;
    cb16_next_data = data;
    r = (DWORD)thunk_cb16_alloc(target32, (WORD)nwords, (WORD)mode, 0);
#ifdef W32S16_TRACE
    dbg_hex("W32S16 cb16 ", r);
#endif
    return r;
}

/* a DOS call for KERNEL32 (W32SKRNL's struct w16_dosreq): the registers,
   and up to two Win32 buffers of up to 512 bytes copied in and back:
   mode 1 DS:DX the first, 2 DS:SI the first, 4 ES:DI the second, 8 the
   DTA the second for the call (FindFirst, FindNext). CF back. */
typedef struct {
    WORD ax, bx, cx, dx, si, di, flags, mode;
    DWORD buf1, len1, buf2, len2;
} DOSREQ;
static char dosb1[512], dosb2[512];

DWORD W32S16API op_dos(DWORD req)
{
    DOSREQ q;
    W32S_DOSREGS r, t;
    WORD l1, l2;
    DWORD odta = 0;
    int cf;
    w32s_flat_read(w32s_flat_ds, req, (void FAR *)&q, sizeof q);
    l1 = q.len1 > 512 ? 512 : (WORD)q.len1;
    l2 = q.len2 > 512 ? 512 : (WORD)q.len2;
    if (q.buf1 && l1)
        w32s_flat_read(w32s_flat_ds, q.buf1, (void FAR *)dosb1, l1);
    if (q.buf2 && l2)
        w32s_flat_read(w32s_flat_ds, q.buf2, (void FAR *)dosb2, l2);
    if (q.mode & 8) {
        w32s_zero(&t, sizeof t);
        t.ax = 0x2F00;                  /* the DTA now */
        w32s_int21(&t);
        odta = MAKELONG(t.bx, t.es);
        w32s_zero(&t, sizeof t);
        t.ax = 0x1A00;
        t.ds = SELECTOROF((char FAR *)dosb2);
        t.dx = OFFSETOF((char FAR *)dosb2);
        w32s_int21(&t);
    }
    w32s_zero(&r, sizeof r);
    r.ax = q.ax; r.bx = q.bx; r.cx = q.cx; r.dx = q.dx; r.si = q.si; r.di = q.di;
    r.ds = SELECTOROF((char FAR *)dosb1);
    r.es = SELECTOROF((char FAR *)dosb2);
    if (q.mode & 1)
        r.dx = OFFSETOF((char FAR *)dosb1);
    if (q.mode & 2)
        r.si = OFFSETOF((char FAR *)dosb1);
    if (q.mode & 4)
        r.di = OFFSETOF((char FAR *)dosb2);
    cf = w32s_int21(&r);
    if (q.mode & 8) {
        w32s_zero(&t, sizeof t);
        t.ax = 0x1A00;
        t.ds = HIWORD(odta);
        t.dx = LOWORD(odta);
        w32s_int21(&t);
    }
    if (q.buf1 && l1)
        w32s_flat_write(w32s_flat_ds, q.buf1, (const void FAR *)dosb1, l1);
    if (q.buf2 && l2)
        w32s_flat_write(w32s_flat_ds, q.buf2, (const void FAR *)dosb2, l2);
    q.ax = r.ax; q.bx = r.bx; q.cx = r.cx; q.dx = r.dx; q.si = r.si; q.di = r.di;
    q.flags = r.flags;
    w32s_flat_write(w32s_flat_ds, req, (const void FAR *)&q, sizeof q);
    return (DWORD)cf;
}

/* the Win32 code at [from, to) is gone: calls to it from 16-bit code give 0 */
DWORD W32S16API op_cbdead(DWORD from, DWORD to)
{
    thunk_cb16_dead(from, to);
    return 0;
}

extern int __cdecl __far w32s_timer(DWORD FAR *out);
/* the timer's clocks, 8 bytes at out (Win32): 1, or 0 without them */
DWORD W32S16API op_clocks(DWORD out)
{
    DWORD t[2];
    if (!w32s_timer(t))
        return 0;
    w32s_flat_write(w32s_flat_ds, out, (const void FAR *)t, sizeof t);
    return 1;
}

/* a 16:16 pointer's Win32 address (0: none) */
DWORD W32S16API op_flat16(DWORD p16)
{
    if (!HIWORD(p16))
        return 0;
    return W32S_LIN_TO_W32(GetSelectorBase(HIWORD(p16)) + LOWORD(p16));
}

/* the program's FS, for the 32-bit code that 16-bit code calls back */
DWORD W32S16API op_setfs(DWORD fs)
{
    thunk_set_thread_stack(0, (WORD)fs);
    return 0;
}

/* their order: W32SKRNL's W16OP_* */
static FARPROC const ops[] = {
    (FARPROC)op_open, (FARPROC)op_create, (FARPROC)op_read, (FARPROC)op_write,
    (FARPROC)op_seek, (FARPROC)op_close, (FARPROC)op_delete, (FARPROC)op_attr,
    (FARPROC)op_dup, (FARPROC)op_commit, (FARPROC)op_version, (FARPROC)op_ticks,
    (FARPROC)op_windir, (FARPROC)op_sysdir, (FARPROC)op_curdir, (FARPROC)op_setdir,
    (FARPROC)op_yield, (FARPROC)op_debugstr, (FARPROC)op_fatal, (FARPROC)op_regdll,
    (FARPROC)op_unregdll, (FARPROC)op_fssel, (FARPROC)op_getproc16, (FARPROC)op_ptr16,
    (FARPROC)op_freeptr16, (FARPROC)op_cb16, (FARPROC)op_setfs,
    (FARPROC)op_flat16, (FARPROC)op_dos, (FARPROC)op_clocks, (FARPROC)op_cbdead
};

/* ---- the boot block (W32SKRNL's struct w32s_boot_info) ---- */

typedef struct {
    DWORD size, vxd_thunk_off, vxd_thunk_sel;
    WORD flat_cs, flat_ds;
    DWORD kernel_dos_proc, cur_tdb_ptr, arena_base, krnl_base, win16;
    DWORD call16, nops16, ops16[64];
} BOOTINFO;

typedef struct {
    DWORD size, exe_path, cmdline, env_block;
    WORD htask16, pdb_sel, show_cmd, hinst16;
    DWORD stack_base, stack_limit;
} PROCPARAMS;

static BOOTINFO boot;
static PROCPARAMS pp;
static char exe_path[144], cmdline[256];

/* the Win32 address of something in this DGROUP (fixed) */
static DWORD w32_of(void FAR *p)
{
    return W32S_LIN_TO_W32(GetSelectorBase(SELECTOROF(p)) + OFFSETOF(p));
}

/* an export of the loaded W32SKRNL, by name (0: none) */
static DWORD krnl_export(const char *name)
{
    DWORD b = g_info.krnl_w32_base, nt, dir, n, names, ords, funcs, i;
    if (!b || !w32s_flat_ds)            /* (none, or the session has ended) */
        return 0;
    w32s_flat_read(w32s_flat_ds, b + 0x3C, &nt, 4);
    w32s_flat_read(w32s_flat_ds, b + nt + 0x78, &dir, 4);
    if (!dir)
        return 0;
    w32s_flat_read(w32s_flat_ds, b + dir + 0x18, &n, 4);
    w32s_flat_read(w32s_flat_ds, b + dir + 0x1C, &funcs, 4);
    w32s_flat_read(w32s_flat_ds, b + dir + 0x20, &names, 4);
    w32s_flat_read(w32s_flat_ds, b + dir + 0x24, &ords, 4);
    for (i = 0; i < n; i++) {
        DWORD np, f;
        WORD o;
        char s[32];
        w32s_flat_read(w32s_flat_ds, b + names + i * 4, &np, 4);
        str_in(b + np, s, sizeof s);
        if (lstrcmp(s, name))
            continue;
        w32s_flat_read(w32s_flat_ds, b + ords + i * 2, &o, 2);
        w32s_flat_read(w32s_flat_ds, b + funcs + (DWORD)o * 4, &f, 4);
        return b + f;
    }
    return 0;
}

/* ---- a Win32 process's task closed by KERNEL (after a fault: TOOLHELP's
   NFY_EXITTASK while its W32S_RunProcess has not come back) ---- */
#define LIVE_MAX 32
static WORD live[LIVE_MAX];             /* tasks inside W32S_RunProcess */
static HINSTANCE th_lib;
typedef BOOL (FAR PASCAL *NREGFN)(HANDLE, FARPROC, WORD);
typedef BOOL (FAR PASCAL *NUNREGFN)(HANDLE);

/** @brief The task's slot in live (LIVE_MAX: none). @param t the task
 *  @return its index */
static WORD live_at(WORD t)
{
    WORD i;
    for (i = 0; i < LIVE_MAX && live[i] != t; i++)
        ;
    return i;
}

/**
 * @brief TOOLHELP's notification callback (each Win32 task registers it):
 *        at NFY_EXITTASK for a task still in its program, the process ended
 *        in W32SKRNL (W32S_TaskDied: its objects, its Universal Thunks'
 *        16-bit DLLs) and its stack aliases dropped, then the process
 *        count as at a normal end. (Before, a Win32 program closed after a
 *        fault left both behind and every later one faulted at its first
 *        callback: W32UT's [W32UT] gp=1.)
 * @param id the notification @param data its data
 * @return 0: handed on
 */
static BOOL FAR PASCAL __loadds w32s16_notify(WORD id, DWORD data)
{
    WORD t = GetCurrentTask(), i = live_at(t);
    DWORD f, a;
    (void)data;
    if (id != 5 || i == LIVE_MAX)       /* NFY_EXITTASK */
        return 0;
    live[i] = 0;
    f = krnl_export("W32S_TaskDied");
    if (f) {
        a = t;
        thunk_call32(f, 0, &a, 1, 0);
    }
    w32s_stk16_purge(t);
    W32S16_EndProcess();
    return 0;
}

/** @brief The task marked running its program, TOOLHELP told to call
 *  w32s16_notify for it. @param t the task */
static void live_start(WORD t)
{
    WORD i = live_at(0);
    NREGFN nr;
    if (i == LIVE_MAX)
        return;
    live[i] = t;
    if (!th_lib) {
        UINT em = SetErrorMode(SEM_NOOPENFILEERRORBOX);
        HINSTANCE h = LoadLibrary("TOOLHELP.DLL");
        SetErrorMode(em);
        th_lib = (UINT)h >= 32 ? h : 0;
    }
    nr = th_lib ? (NREGFN)GetProcAddress(th_lib, "NotifyRegister") : 0;
    if (nr)
        nr((HANDLE)t, (FARPROC)w32s16_notify, 0);       /* NF_NORMAL */
}

/** @brief The task's program came back (its process ended normally): no
 *  longer marked, its registration ended. @param t the task */
static void live_end(WORD t)
{
    WORD i = live_at(t);
    NUNREGFN nu;
    if (i == LIVE_MAX)
        return;
    live[i] = 0;
    nu = th_lib ? (NUNREGFN)GetProcAddress(th_lib, "NotifyUnRegister") : 0;
    if (nu)
        nu((HANDLE)t);
}

/* WIN32S.EXE's task (ordinal 2, through entry.asm's WIN32S16_TASK after
   InitTask): the program named first in the command line runs; W32SYS's
   result word (PDB+5Ch's block points at it) says how the start went.
   UNVERIFIED: what Microsoft's sets there (w16's W32SYS reads only codes
   below 32 as errors). */
extern BOOL FAR PASCAL InitApp(HINSTANCE);     /* USER.5 */

void __cdecl __far __loadds w32s16_task(WORD hinst, WORD pdb, LPSTR cmd, WORD show)
{
    DWORD FAR *result = NULL;
    WORD i = 0, n = 0, k;
    DWORD init, run, code = 1, a;
    volatile BOOL started = FALSE;      /* (in memory: used after the program) */
    /* the task's message queue, as any Windows program's start makes it
       (without it GetMessage found no queue and returned at once) */
    InitApp((HINSTANCE)hinst);
    /* the block ExecPE gave (W32SYS, exec.c): at PDB+5Ch, its pointer at +60h */
    {
        WORD FAR *blk = (WORD FAR *)MAKELP(pdb, 0x5C);
        if (blk[0] == 0x000Cu && blk[3])
            result = (DWORD FAR *)MAKELP(blk[3], blk[2]);
        /* nCmdShow: the block's second word. InitTask's DX is 1 for a
           block not starting with 2 (KERNEL, task.c), so a program started
           minimised (WIN.INI's load=: 7) came up shown; 3.1's Win32s gives
           it 7 (W32UT startup=1: GetStartupInfo's wShowWindow) */
        if (blk[0] == 0x000Cu)
            show = blk[1];
    }
    /* "path args": the path first */
    while (cmd && cmd[i] == ' ')
        i++;
    while (cmd && cmd[i] && cmd[i] != ' ' && cmd[i] != '\r' && n + 1 < sizeof exe_path)
        exe_path[n++] = cmd[i++];
    exe_path[n] = 0;
    /* the command line from the path on (the tail's leading blank is
       DOS's: GetCommandLine gives "C:\PROG.EXE args") */
    for (i = 0; cmd && cmd[i] == ' '; i++)
        ;
    for (k = 0; cmd && cmd[i] && cmd[i] != '\r' && k + 1 < sizeof cmdline; i++)
        cmdline[k++] = cmd[i];
    cmdline[k] = 0;
#ifdef W32S16_TRACE
    OutputDebugString("W32S16 cmdline [");
    OutputDebugString(cmdline);
    OutputDebugString("]\r\n");
#endif
    if (exe_path[0] && W32S16_StartProcess((HINSTANCE)hinst, exe_path))
        started = TRUE;
    if (!started || !vxd_load_w32skrnl(NULL) || !thunk_task_start()) {
        if (result)
            *result = 11;               /* (ERROR_BAD_FORMAT) */
        goto out;
    }
    /* the 16-bit libraries Win32's DLLs call, loaded as 3.1's Win32s has
       them once a Win32 program runs (TK87's module list: COMMDLG, VER,
       LZEXPAND, DDEML, OLECLI, OLESVR); here, on the task's own stack (a
       LoadLibrary from a Win32 call faulted in KERNEL) */
    {
        static const char *const libs[] = { "COMMDLG.DLL", "VER.DLL", "LZEXPAND.DLL",
                                            "DDEML.DLL", "OLECLI.DLL", "OLESVR.DLL", 0 };
        UINT em = SetErrorMode(SEM_NOOPENFILEERRORBOX);
        WORD k;
        for (k = 0; libs[k]; k++)
            LoadLibrary(libs[k]);
        SetErrorMode(em);
    }
    init = krnl_export("W32S_Init");
    run = krnl_export("W32S_RunProcess");
    if (!init || !run) {
        if (result)
            *result = 11;
        goto out;
    }
    w32s_zero(&boot, sizeof boot);
    boot.size = sizeof boot;
    boot.vxd_thunk_off = g_info.thunk32_vxd;  /* (a near call in the flat code) */
    boot.vxd_thunk_sel = 0;
    boot.flat_cs = g_info.flat_cs;
    boot.flat_ds = g_info.flat_ds;
    boot.kernel_dos_proc = g_info.kernel_dos_proc;
    boot.cur_tdb_ptr = g_info.thhook_curtdb;
    boot.arena_base = g_info.arena_base;
    boot.krnl_base = g_info.krnl_w32_base;
    boot.call16 = g_info.thunk32_api16_std;
    boot.nops16 = sizeof ops / sizeof ops[0];
    if (boot.nops16 > sizeof boot.ops16 / sizeof boot.ops16[0])
        boot.nops16 = sizeof boot.ops16 / sizeof boot.ops16[0];
    for (k = 0; k < boot.nops16; k++)
        boot.ops16[k] = (DWORD)ops[k];
    a = w32_of(&boot);
    if (!thunk_call32(init, 0, &a, 1, 0)) {
        if (result)
            *result = 11;
        goto out;
    }
    w32s_zero(&pp, sizeof pp);
    pp.size = sizeof pp;
    pp.exe_path = w32_of(exe_path);
    pp.cmdline = w32_of(cmdline);
    /* the task's DOS environment, which the process copies (3.1's Win32s:
       GetEnvironmentVariable finds COMSPEC; without it a Win32 program
       had none, getenv nothing) */
    pp.env_block = w32_of(GetDOSEnvironment());
    pp.htask16 = GetCurrentTask();
    pp.pdb_sel = pdb;
    pp.show_cmd = show;
    pp.hinst16 = hinst;                 /* WIN32S.EXE's: the 16-bit instance of
                                           the program's windows and classes */
    if (result)
        *result = 0;                    /* started */
    a = w32_of(&pp);
    /* (this task, not pp's: pp is one for all, the next program's start
       writes its own there. With two running, the end of the one started
       first took the mark off the other: it was ended a second time at
       its exit, and the session went from under the other, whose stack
       is the session's: KERNEL faulted switching to it) */
    live_start(GetCurrentTask());
    code = thunk_call32(run, 0, &a, 1, 0);
    /* (asked again: ExitProcess jumps back to here, and what a register
       held before the call is gone) */
    live_end(GetCurrentTask());
out:
    thunk_task_end(GetCurrentTask());
    /* (only a start counted is ended: an end without one took the count
       of processes to the last and ended the whole session, every other
       Win32 program's stack aliases with it: W32UT's [W32UT] two=1) */
    if (started)
        W32S16_EndProcess();
    {
        W32S_DOSREGS r;
        w32s_zero(&r, sizeof r);
        r.ax = (WORD)(0x4C00u | (code & 0xFFu));
        r.ds = r.es = w32s_cur_ds();
        w32s_int21(&r);
    }
}

/* ---- Universal Thunks' 16-bit helpers (Win32s Programmer's Reference:
   a 16-bit DLL of a Universal Thunk converts pointers with them).
   Microsoft's WIN32S16 exports them as 48 and 49; Photoshop 4.0.1's
   PSUT16.DLL imports them by name. ---- */

/**
 * @brief UTSelectorOffsetToLinear: a 16:16 pointer as the Win32 address of
 *        the same byte.
 * @param p the 16:16 pointer (NULL: 0)
 * @return the Win32 (flat) address
 */
DWORD FAR PASCAL UTSelectorOffsetToLinear(void FAR *p)
{
    if (!p)
        return 0;
    return W32S_LIN_TO_W32(GetSelectorBase(SELECTOROF(p)) + OFFSETOF(p));
}

/* Win32s 1.30c keeps every selector it makes for a Universal Thunk's
   pointers (tests/win32s/w32ut.c: 100 regions 64 KB apart, 100 different
   selectors, the first address again its first selector): a program may
   keep a translated pointer (its translation list's fields stay 16:16).
   w16 keeps UT_SELS, the oldest given back only when all are in use.
   UNVERIFIED: Win32s's own limit and when it frees them. */
#define UT_SELS 2048
static struct { DWORD lin; WORD sel; } ut_sels[UT_SELS];
static WORD ut_next, ut_used;

/**
 * @brief UTLinearToSelectorOffset: a Win32 address as a 16:16 pointer:
 *        a selector of 64 KB from the address rounded down to 32 KB, its
 *        offset below 8000h (the selector kept, used again for the same
 *        32 KB; the newest looked at first).
 * @param w32 the Win32 address (0: NULL)
 * @return the 16:16 pointer
 */
void FAR * FAR PASCAL UTLinearToSelectorOffset(DWORD w32)
{
    DWORD lin, base;
    WORD i, k, s;
    if (!w32)
        return 0;
    lin = W32S_W32_TO_LIN(w32);
    for (k = 0, i = ut_next; k < ut_used; k++) {
        i = i ? i - 1 : UT_SELS - 1;
        if (ut_sels[i].sel && lin >= ut_sels[i].lin && lin - ut_sels[i].lin < 0x8000UL)
            return MAKELP(ut_sels[i].sel, (WORD)(lin - ut_sels[i].lin));
    }
    /* (Win32s 1.30c: the offset the Win32 address modulo 32 KB, the
       selector's 64 KB from there; tests/win32s/w32ut.c) */
    base = W32S_W32_TO_LIN(w32 & ~0x7FFFUL);
    i = ut_next;
    ut_next = (WORD)((ut_next + 1) % UT_SELS);
    if (ut_used < UT_SELS)
        ut_used++;
    if (ut_sels[i].sel)
        FreeSelector(ut_sels[i].sel);
    s = sel_over(W32S_LIN_TO_W32(base), 0);
    ut_sels[i].sel = 0;
    if (!s)
        return 0;
    SetSelectorLimit(s, 0xFFFFUL);
    ut_sels[i].sel = s;
    ut_sels[i].lin = base;
    return MAKELP(s, (WORD)(lin - base));
}
