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

void *t32_alloc(u32 n)
{
    return HeapAlloc(GetProcessHeap(), 8 /* HEAP_ZERO_MEMORY */, n ? n : 1);
}

void t32_mfree(void *p)
{
    if (p)
        HeapFree(GetProcessHeap(), 0, p);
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
