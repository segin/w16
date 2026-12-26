/*
 * win16.c - W32SKRNL's 16-bit services (DOS files, directories, KERNEL),
 * reached through w16's WIN32S16: W32S_Init's boot block gives the Win32
 * address of WIN32S16's 32 -> 16 call (thunk32_api16_std, a W32S_CALL16
 * descriptor) and the 16:16 addresses of its services, FAR PASCAL
 * functions of DWORD arguments (win32s/win32s16/ops16.c). Pointers go as
 * Win32 addresses: WIN32S16 copies through its flat selector or makes a
 * selector over the buffer. This is w16's own contract between its two
 * parts, not Microsoft's (whose WIN32S16 and W32SKRNL talk otherwise:
 * docs/notes/win32s16-dispatch.md).
 */
#include "w32skrnl.h"

typedef struct {
    u32 target16;
    u16 nwords;
    u16 flags;
    u32 result;
    u16 out_es;
    u16 reserved;
    u16 args[16];
} CALL16;

typedef u32 (__stdcall *CALL16FN)(CALL16 *);

/* a service with n DWORD arguments (Pascal: the first pushed first, each
   its high word first) */
u32 win16_call(u32 op, u32 n, u32 a0, u32 a1, u32 a2, u32 a3)
{
    CALL16 c;
    u32 a[4], i;
    if (!w32s_boot.call16 || op >= w32s_boot.nops16 || op >= 64 || !w32s_boot.ops16[op])
        return 0xFFFFFFFFu;
    a[0] = a0;
    a[1] = a1;
    a[2] = a2;
    a[3] = a3;
    c.target16 = w32s_boot.ops16[op];
    c.nwords = (u16)(n * 2u);
    c.flags = 0;
    c.result = 0;
    c.out_es = 0;
    c.reserved = 0;
    for (i = 0; i < n; i++) {
        c.args[2 * i] = (u16)(a[i] >> 16);
        c.args[2 * i + 1] = (u16)a[i];
    }
    ((CALL16FN)w32s_boot.call16)(&c);
    return c.result;
}

#define P(x) ((u32)(x))

static u32 __cdecl k_open(const char *path, u32 mode, u32 *err)
{ return win16_call(W16OP_OPEN, 3, P(path), mode, P(err), 0); }
static u32 __cdecl k_create(const char *path, u32 attr, u32 *err)
{ return win16_call(W16OP_CREATE, 3, P(path), attr, P(err), 0); }
static u32 __cdecl k_read(u32 h, void *buf, u32 len, u32 *err)
{ return win16_call(W16OP_READ, 4, h, P(buf), len, P(err)); }
static u32 __cdecl k_write(u32 h, const void *buf, u32 len, u32 *err)
{ return win16_call(W16OP_WRITE, 4, h, P(buf), len, P(err)); }
static u32 __cdecl k_seek(u32 h, s32 off, u32 origin, u32 *err)
{ return win16_call(W16OP_SEEK, 4, h, (u32)off, origin, P(err)); }
static u32 __cdecl k_close(u32 h, u32 *err)
{ return win16_call(W16OP_CLOSE, 2, h, P(err), 0, 0); }
static u32 __cdecl k_delete(const char *path, u32 *err)
{ return win16_call(W16OP_DELETE, 2, P(path), P(err), 0, 0); }
static u32 __cdecl k_attr(const char *path, u32 set, u32 val, u32 *err)
{ return win16_call(W16OP_ATTR, 4, P(path), set, val, P(err)); }
static u32 __cdecl k_dup(u32 h, u32 *err)
{ return win16_call(W16OP_DUP, 2, h, P(err), 0, 0); }
static u32 __cdecl k_commit(u32 h, u32 *err)
{ return win16_call(W16OP_COMMIT, 2, h, P(err), 0, 0); }
static u32 __cdecl k_version(void)
{ return win16_call(W16OP_VERSION, 0, 0, 0, 0, 0); }
static u32 __cdecl k_ticks(void)
{ return win16_call(W16OP_TICKS, 0, 0, 0, 0, 0); }
static u32 __cdecl k_windir(char *buf, u32 n)
{ return win16_call(W16OP_WINDIR, 2, P(buf), n, 0, 0); }
static u32 __cdecl k_sysdir(char *buf, u32 n)
{ return win16_call(W16OP_SYSDIR, 2, P(buf), n, 0, 0); }
static u32 __cdecl k_curdir(char *buf, u32 n)
{ return win16_call(W16OP_CURDIR, 2, P(buf), n, 0, 0); }
static u32 __cdecl k_setdir(const char *path)
{ return win16_call(W16OP_SETDIR, 1, P(path), 0, 0, 0); }
static void __cdecl k_yield(void)
{ win16_call(W16OP_YIELD, 0, 0, 0, 0, 0); }
static void __cdecl k_debugstr(const char *s)
{ win16_call(W16OP_DEBUGSTR, 1, P(s), 0, 0, 0); }
static void __cdecl k_fatal(const char *s)
{ win16_call(W16OP_FATAL, 1, P(s), 0, 0, 0); }
static u32 __cdecl k_regdll(const char *name, u32 base)
{ return win16_call(W16OP_REGDLL, 2, P(name), base, 0, 0); }
static void __cdecl k_unregdll(u32 h)
{ win16_call(W16OP_UNREGDLL, 1, h, 0, 0, 0); }

/* ExitProcess does not end the task from here: it comes back to
   W32S_RunProcess (w32s_exit_jump), which returns to WIN32S16 */
static void __cdecl k_exit(u32 code)
{
    u32 f = w32s_run_frame();
    if (f)
        w32s_exit_jump(code, f);
}

static struct w32s_win16_ops k_ops;

const struct w32s_win16_ops *win16_ops_build(void)
{
    if (!w32s_boot.call16 || w32s_boot.nops16 < W16OP_COUNT)
        return 0;
    k_ops.file_open = k_open;
    k_ops.file_create = k_create;
    k_ops.file_read = k_read;
    k_ops.file_write = k_write;
    k_ops.file_seek = k_seek;
    k_ops.file_close = k_close;
    k_ops.file_delete = k_delete;
    k_ops.file_attr = k_attr;
    k_ops.file_dup = k_dup;
    k_ops.file_commit = k_commit;
    k_ops.get_version = k_version;
    k_ops.get_tick_count = k_ticks;
    k_ops.get_win_dir = k_windir;
    k_ops.get_sys_dir = k_sysdir;
    k_ops.get_cur_dir = k_curdir;
    k_ops.set_cur_dir = k_setdir;
    k_ops.yield = k_yield;
    k_ops.output_debug_string = k_debugstr;
    k_ops.fatal_app_exit = k_fatal;
    k_ops.register_dll16 = k_regdll;
    k_ops.unregister_dll16 = k_unregdll;
    k_ops.exit_task = k_exit;
    return &k_ops;
}

/* a data selector over [base, base + size) for FS (the TIB): 0 if none */
u32 win16_fs_selector(void *base, u32 size)
{
    return win16_call(W16OP_FSSEL, 2, P(base), size, 0, 0) & 0xFFFFu;
}

/* ---- for w16's USER32 and GDI32 (W32S_* exports) ----
   The instance of the program's 16-bit windows and classes, a 16-bit
   procedure by module and name (or ordinal below 10000h), any 16-bit
   function called with its words (Pascal), 16:16 pointers over Win32
   buffers, and 16-bit procedures that call Win32 ones. */

u16 w32s_hinst16;

/**
 * @brief W32S_Instance16: the current process's WIN32S.EXE instance, the
 *        16-bit hInstance of its windows and classes. (One for all, the
 *        last started's, gave a second program's instance to the first:
 *        Photoshop 4.0.1's document window, of a class of its own
 *        instance, was not made while W32UT ran.)
 * @return the instance (0: no process)
 */
u32 W32API W32S_Instance16(void)
{
    struct w32_process *p = w32s_cur_proc;
    return p && p->hinst16 ? p->hinst16 : w32s_hinst16;
}

u32 W32API W32S_GetProc16(const char *module, const char *name)
{
    return win16_call(W16OP_GETPROC16, 2, P(module), P(name), 0, 0);
}

/* the words in push order (the first pushed first); DX:AX back. Bit 15
   of nwords: a cdecl callee (16-bit OLE 2's interface methods), whose
   arguments the caller removes */
u32 W32API W32S_Call16(u32 target16, u32 nwords, const u16 *words)
{
    struct {
        u32 target16;
        u16 nwords;
        u16 flags;
        u32 result;
        u16 out_es;
        u16 reserved;
        u16 args[32];
    } c;
    u32 i, cdc = (nwords >> 15) & 1u;
    nwords &= 0x7FFFu;
#ifdef W32SKRNL_TRACE
    if (target16 && !(target16 >> 16)) {
        /* a 16-bit target with a null selector: who asked (the return
           address above the first argument) */
        char b[24];
        u32 v = (&target16)[-1], k;
        for (k = 0; k < 8; k++)
            b[k] = "0123456789ABCDEF"[(v >> (28 - 4 * k)) & 15];
        b[8] = ' ';
        for (k = 0; k < 8; k++)
            b[9 + k] = "0123456789ABCDEF"[(target16 >> (28 - 4 * k)) & 15];
        b[17] = '\r'; b[18] = '\n'; b[19] = 0;
        OutputDebugStringA("W32SKRNL Call16 null selector from ");
        OutputDebugStringA(b);
    }
#endif
    if (!target16 || nwords > 32 || !w32s_boot.call16)
        return 0;
    c.target16 = target16;
    c.nwords = (u16)nwords;
    c.flags = (u16)cdc;                 /* W32S_C16_CDECL */
    c.result = 0;
    c.out_es = 0;
    c.reserved = 0;
    for (i = 0; i < nwords; i++)
        c.args[i] = words[i];
    ((CALL16FN)w32s_boot.call16)((CALL16 *)&c);
    return c.result;
}

u32 W32API W32S_Ptr16(const void *p, u32 len)
{
    return win16_call(W16OP_PTR16, 2, P(p), len, 0, 0);
}

void W32API W32S_FreePtr16(u32 p16)
{
    if (p16)
        win16_call(W16OP_FREEPTR16, 1, p16, 0, 0, 0);
}

u32 W32API W32S_Callback16(u32 target32, u32 nwords16, u32 mode)
{
    return win16_call(W16OP_CB16, 4, target32, nwords16, mode, 0);
}

/* the same, data the Win32 procedure's first argument (modes 2 and 3:
   WIN32S16's W32S_CB_WNDPROC_DATA, W32S_CB_WORDS_DATA) */
u32 W32API W32S_Callback16Ex(u32 target32, u32 nwords16, u32 mode, u32 data)
{
    return win16_call(W16OP_CB16, 4, target32, nwords16, mode, data);
}

u32 win16_dos(struct w16_dosreq *q)
{
    return win16_call(W16OP_DOS, 1, P(q), 0, 0, 0);
}

/* a Win32 file handle's DOS handle (FFFFFFFFh: none), and a DOS handle
   made a Win32 file handle (LZ32: LZEXPAND's handles are DOS handles
   below 400) */
u32 W32API W32S_DosHandle(u32 h)
{
    struct w32_handle *e = handle_get(h);
    return e && (e->kind == HND_FILE || e->kind == HND_STD) ? e->dos_h : 0xFFFFFFFFu;
}

u32 W32API W32S_WrapDos(u32 dos_h, u32 access)
{
    return handle_alloc(HND_FILE, w32s_cur_proc ? w32s_cur_proc->pid : 0, dos_h,
                        access ? access : 0xC0000000u, 0);
}

/* a 16:16 pointer's Win32 address */
u32 W32API W32S_Flat16(u32 p16)
{
    return p16 >> 16 ? win16_call(W16OP_FLAT16, 1, p16, 0, 0, 0) : 0;
}
