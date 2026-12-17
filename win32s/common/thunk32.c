/*
 * thunk32.c - see thunk32.h. KERNEL32 (W32SKRNL) imported: GetModuleHandleA,
 * GetProcAddress, HeapAlloc, HeapFree, GetProcessHeap.
 */
#include "thunk32.h"

typedef u32 (__stdcall *F0)(void);
typedef u32 (__stdcall *FGETPROC)(const char *, const char *);
typedef u32 (__stdcall *FCALL)(u32, u32, const u16 *);
typedef u32 (__stdcall *FPTR)(const void *, u32);
typedef void (__stdcall *FFREE)(u32);
typedef u32 (__stdcall *FCB)(u32, u32, u32);
typedef u32 (__stdcall *FCBX)(u32, u32, u32, u32);
typedef u32 (__stdcall *F1)(u32);

u32 __stdcall GetModuleHandleA(const char *);
void *__stdcall GetProcAddress(u32, const char *);
u32 __stdcall GetProcessHeap(void);
void *__stdcall HeapAlloc(u32, u32, u32);
int __stdcall HeapFree(u32, u32, void *);

static F0 k_instance;
static FGETPROC k_getproc;
static FCALL k_call;
static FPTR k_ptr;
static FFREE k_free;
static FCB k_cb;
static FCBX k_cbx;
static F1 k_flat;

#ifdef T32_IN_KERNEL
/* compiled into W32SKRNL itself: its W32S_* functions directly */
u32 __stdcall W32S_Instance16(void);
u32 __stdcall W32S_GetProc16(const char *, const char *);
u32 __stdcall W32S_Call16(u32, u32, const u16 *);
u32 __stdcall W32S_Ptr16(const void *, u32);
void __stdcall W32S_FreePtr16(u32);
u32 __stdcall W32S_Callback16(u32, u32, u32);
u32 __stdcall W32S_Callback16Ex(u32, u32, u32, u32);
u32 __stdcall W32S_Flat16(u32);
#endif

int t32_init(void)
{
#ifndef T32_IN_KERNEL
    u32 k;
#endif
    if (k_call)
        return 1;
#ifdef T32_IN_KERNEL
    k_instance = W32S_Instance16;
    k_getproc = W32S_GetProc16;
    k_ptr = W32S_Ptr16;
    k_free = W32S_FreePtr16;
    k_cb = W32S_Callback16;
    k_cbx = W32S_Callback16Ex;
    k_flat = W32S_Flat16;
    k_call = W32S_Call16;
    return 1;
#else
    k = GetModuleHandleA("W32SKRNL");
    if (!k)
        k = GetModuleHandleA("KERNEL32");
    if (!k)
        return 0;
    k_instance = (F0)GetProcAddress(k, "W32S_Instance16");
    k_getproc = (FGETPROC)GetProcAddress(k, "W32S_GetProc16");
    k_ptr = (FPTR)GetProcAddress(k, "W32S_Ptr16");
    k_free = (FFREE)GetProcAddress(k, "W32S_FreePtr16");
    k_cb = (FCB)GetProcAddress(k, "W32S_Callback16");
    k_cbx = (FCBX)GetProcAddress(k, "W32S_Callback16Ex");
    k_flat = (F1)GetProcAddress(k, "W32S_Flat16");
    k_call = (FCALL)GetProcAddress(k, "W32S_Call16");
    return k_call && k_getproc && k_ptr && k_free && k_cb && k_instance && k_cbx && k_flat;
#endif
}

#ifdef T32_TRACE
void __stdcall OutputDebugStringA(const char *);
static void tr_hex(u32 v)
{
    char b[10];
    int i;
    for (i = 0; i < 8; i++)
        b[i] = "0123456789ABCDEF"[(v >> (28 - 4 * i)) & 15];
    b[8] = ' ';
    b[9] = 0;
    OutputDebugStringA(b);
}
#endif

u32 t32_proc(const char *module, const char *name)
{
    u32 r = t32_init() ? k_getproc(module, name) : 0;
#ifdef T32_TRACE
    OutputDebugStringA("T32 proc ");
    tr_hex(r);
    OutputDebugStringA(module);
    OutputDebugStringA(".");
    if ((u32)name >> 16)
        OutputDebugStringA(name);
    else
        tr_hex((u32)name);
    OutputDebugStringA("\r\n");
#endif
    return r;
}

u32 t32_procc(const char *module, const char *name, u32 *cache)
{
    if (!*cache)
        *cache = t32_proc(module, name);
    return *cache;
}

u32 t32_call(u32 proc, const T16ARGS *a)
{
    u32 r;
    if (!proc || !k_call)
        return 0;
    r = k_call(proc, a->n, a->w);
#ifdef T32_TRACE
    OutputDebugStringA("T32 call ");
    tr_hex(proc);
    tr_hex(r);
    OutputDebugStringA("\r\n");
#endif
    return r;
}

/* a cdecl callee: the words built in the order cdecl pushes them (the
   last argument first) */
u32 t32_callc(u32 proc, const T16ARGS *a)
{
    return proc && t32_init() ? k_call(proc, a->n | 0x8000u, a->w) : 0;
}

u32 t32_ptr(const void *p, u32 len)
{
    if (!p || !t32_init())
        return 0;
    return k_ptr(p, len ? len : 1);
}

void t32_free(u32 p16)
{
    if (p16 && k_free)
        k_free(p16);
}

u32 t32_cb(u32 target32, u32 nwords16, u32 mode)
{
    return target32 && t32_init() ? k_cb(target32, nwords16, mode) : 0;
}

u32 t32_cbx(u32 target32, u32 nwords16, u32 mode, u32 data)
{
    return target32 && t32_init() ? k_cbx(target32, nwords16, mode, data) : 0;
}

u32 t32_flat(u32 p16)
{
    return (p16 >> 16) && t32_init() ? k_flat(p16) : 0;
}

u16 t32_inst16(void)
{
    return t32_init() ? (u16)k_instance() : 0;
}

/**
 * @brief The heap the DLL's own memory comes from: W32SKRNL's shared one,
 *        which no process owns (the DLLs' data is every process's: in the
 *        process heap of the one that happened to be current it went
 *        with that process), else the process heap.
 * @return the heap
 */
static u32 t32_heap(void)
{
#ifdef T32_IN_KERNEL
    void *__stdcall W32S_SharedHeap(void);
    return (u32)W32S_SharedHeap();
#else
    typedef u32 (__stdcall *FHEAP)(void);
    static FHEAP sh;
    static int looked;
    if (!looked) {
        u32 k = GetModuleHandleA("W32SKRNL");
        if (!k)
            k = GetModuleHandleA("KERNEL32");
        sh = k ? (FHEAP)GetProcAddress(k, "W32S_SharedHeap") : 0;
        looked = 1;
    }
    {
        u32 h = sh ? sh() : 0;
        return h ? h : GetProcessHeap();
    }
#endif
}

void *t32_alloc(u32 n)
{
    return HeapAlloc(t32_heap(), 8 /* HEAP_ZERO_MEMORY */, n ? n : 1);
}

void t32_mfree(void *p)
{
    if (p)
        HeapFree(t32_heap(), 0, p);
}

u32 t32_slen(const char *s)
{
    u32 n = 0;
    while (s[n])
        n++;
    return n;
}

void t32_copy(void *d, const void *s, u32 n)
{
    u8 *dd = (u8 *)d;
    const u8 *ss = (const u8 *)s;
    while (n--)
        *dd++ = *ss++;
}

void t32_zero(void *d, u32 n)
{
    u8 *dd = (u8 *)d;
    while (n--)
        *dd++ = 0;
}

u32 t32_str(const char *s)
{
    if (!((u32)s >> 16))
        return (u32)s;
    return t32_ptr(s, t32_slen(s) + 1);
}

void t32_unstr(u32 p16, const char *s)
{
    if ((u32)s >> 16)
        t32_free(p16);
}

void t32_rect_in(RECT16 *d, u32 r32)
{
    const s32 *r = (const s32 *)r32;
    d->left = (s16)r[0];
    d->top = (s16)r[1];
    d->right = (s16)r[2];
    d->bottom = (s16)r[3];
}

void t32_rect_out(u32 r32, const RECT16 *s)
{
    s32 *r = (s32 *)r32;
    r[0] = s->left;
    r[1] = s->top;
    r[2] = s->right;
    r[3] = s->bottom;
}

void t32_pt_in(POINT16 *d, u32 p32)
{
    const s32 *p = (const s32 *)p32;
    d->x = (s16)p[0];
    d->y = (s16)p[1];
}

void t32_pt_out(u32 p32, const POINT16 *s)
{
    s32 *p = (s32 *)p32;
    p[0] = s->x;
    p[1] = s->y;
}

/* Win32 MSG: hwnd, message, wParam, lParam, time, pt (x, y) */
void t32_msg_in(MSG16 *d, u32 m32)
{
    const u32 *m = (const u32 *)m32;
    d->hwnd = (u16)m[0];
    d->message = (u16)m[1];
    d->wParam = (u16)m[2];
    d->lParam = m[3];
    d->time = m[4];
    d->x = (s16)m[5];
    d->y = (s16)m[6];
}

void t32_msg_out(u32 m32, const MSG16 *s)
{
    u32 *m = (u32 *)m32;
    m[0] = s->hwnd;
    m[1] = s->message;
    m[2] = s->wParam;
    m[3] = s->lParam;
    m[4] = s->time;
    m[5] = (u32)(s32)s->x;
    m[6] = (u32)(s32)s->y;
}

/* ---- global memory blocks between KERNEL32 and 16-bit KERNEL ---- */

u32 __stdcall GlobalAlloc(u32, u32);
void *__stdcall GlobalLock(u32);
u32 __stdcall GlobalUnlock(u32);
u32 __stdcall GlobalSize(u32);

static u32 kern16(const char *name, u32 *cache)
{
    return t32_procc("KERNEL", name, cache);
}

u32 t32_g16_new(u32 n, u32 *p16)
{
    static u32 ga, gl;
    T16ARGS a;
    u32 h;
    *p16 = 0;
    a.n = 0;
    t32_w(&a, 0x2042);                  /* GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT */
    t32_d(&a, n ? n : 1);
    h = t32_call(kern16("GLOBALALLOC", &ga), &a) & 0xFFFFu;
    if (h) {
        a.n = 0;
        t32_w(&a, h);
        *p16 = t32_call(kern16("GLOBALLOCK", &gl), &a);
    }
    return h;
}

void t32_g16_unlock(u32 h16)
{
    static u32 gu;
    T16ARGS a;
    a.n = 0;
    t32_w(&a, h16);
    t32_call(kern16("GLOBALUNLOCK", &gu), &a);
}

void t32_g16_free(u32 h16)
{
    static u32 gf;
    T16ARGS a;
    if (!h16)
        return;
    a.n = 0;
    t32_w(&a, h16);
    t32_call(kern16("GLOBALFREE", &gf), &a);
}

u32 t32_g16_from32(u32 h32)
{
    u32 n, h, p16;
    void *p;
    if (!h32)
        return 0;
    n = GlobalSize(h32);
    p = GlobalLock(h32);
    h = t32_g16_new(n, &p16);
    if (p16 && p)
        t32_copy((void *)t32_flat(p16), p, n);
    if (h)
        t32_g16_unlock(h);
    GlobalUnlock(h32);
    return h;
}

u32 t32_g32_from16(u32 h16)
{
    static u32 gl, gs;
    T16ARGS a;
    u32 n, p16, h;
    void *d;
    if (!h16)
        return 0;
    a.n = 0;
    t32_w(&a, h16);
    n = t32_call(kern16("GLOBALSIZE", &gs), &a);
    a.n = 0;
    t32_w(&a, h16);
    p16 = t32_call(kern16("GLOBALLOCK", &gl), &a);
    if (!p16)
        return 0;
    h = GlobalAlloc(0x2042, n);
    d = h ? GlobalLock(h) : 0;
    if (d) {
        t32_copy(d, (const void *)t32_flat(p16), n);
        GlobalUnlock(h);
    }
    t32_g16_unlock(h16);
    return h;
}

/* METAFILEPICT: {LONG mm, xExt, yExt; HMETAFILE} in Win32, {int mm,
   xExt, yExt; HMETAFILE} in 16 bits; the metafile handle is 16-bit
   GDI's in both (GDI32's) */
u32 t32_mfp16_from32(u32 h32)
{
    const s32 *m = h32 ? (const s32 *)GlobalLock(h32) : 0;
    u32 h, p16;
    s16 *d;
    if (!m)
        return 0;
    h = t32_g16_new(8, &p16);
    d = p16 ? (s16 *)t32_flat(p16) : 0;
    if (d) {
        d[0] = (s16)m[0];
        d[1] = (s16)m[1];
        d[2] = (s16)m[2];
        d[3] = (s16)m[3];
    }
    if (h)
        t32_g16_unlock(h);
    GlobalUnlock(h32);
    return h;
}

u32 t32_mfp32_from16(u32 h16)
{
    static u32 gl;
    T16ARGS a;
    u32 p16, h;
    const s16 *m;
    s32 *d;
    if (!h16)
        return 0;
    a.n = 0;
    t32_w(&a, h16);
    p16 = t32_call(kern16("GLOBALLOCK", &gl), &a);
    m = p16 ? (const s16 *)t32_flat(p16) : 0;
    if (!m)
        return 0;
    h = GlobalAlloc(0x2042, 16);
    d = h ? (s32 *)GlobalLock(h) : 0;
    if (d) {
        d[0] = m[0];
        d[1] = m[1];
        d[2] = m[2];
        d[3] = (u16)m[3];
        GlobalUnlock(h);
    }
    t32_g16_unlock(h16);
    return h;
}

/* a data handle of clipboard format fmt, to 16 bits and back: memory
   formats copied, METAFILEPICT converted, GDI objects as they are */
static int t32_memfmt(u32 fmt)
{
    return fmt != 2 && fmt != 3 && fmt != 9 && fmt != 0x82 && fmt != 0x83 &&
           !(fmt >= 0x300 && fmt <= 0x3FF);
}

u32 t32_data16(u32 fmt, u32 h32)
{
    if (!h32)
        return 0;
    if (fmt == 3 || fmt == 0x83)
        return t32_mfp16_from32(h32);
    return t32_memfmt(fmt) ? t32_g16_from32(h32) : h32 & 0xFFFFu;
}

u32 t32_data32(u32 fmt, u32 h16)
{
    h16 &= 0xFFFFu;
    if (!h16)
        return 0;
    if (fmt == 3 || fmt == 0x83)
        return t32_mfp32_from16(h16);
    return t32_memfmt(fmt) ? t32_g32_from16(h16) : h16;
}

int t32_data_copied(u32 fmt)
{
    return t32_memfmt(fmt) || fmt == 3 || fmt == 0x83;
}
