/*
 * lz32.c - w16's LZ32.DLL for its own Win32s: Windows 3.1's LZEXPAND.DLL.
 * Its handles are LZ handles (400 and up, LZ_TABLE_BIAS) or DOS handles
 * (a file that is not compressed); a DOS handle given to the program is
 * made a Win32 file handle (W32S_WrapDos), and a Win32 file handle given
 * back becomes its DOS handle (W32S_DosHandle). OFSTRUCT is the same in
 * 16 bits.
 */
#include "thunk32.h"

u32 __stdcall GetModuleHandleA(const char *);
void *__stdcall GetProcAddress(u32, const char *);
void __stdcall SetLastError(u32);
typedef u32 (__stdcall *F1)(u32);
typedef u32 (__stdcall *F2)(u32, u32);

#define LZ_BIAS 400u

static u32 dos_of(u32 h)
{
    static F1 f;
    if (h >= LZ_BIAS && h < LZ_BIAS + 64u)
        return h;                       /* an LZ handle */
    if (!f)
        f = (F1)GetProcAddress(GetModuleHandleA("W32SKRNL"), "W32S_DosHandle");
    return f ? f(h) : h;
}

static u32 to32(u32 h16)
{
    static F2 f;
    h16 = (u32)(s32)(s16)h16;
    if ((s32)h16 < 0 || h16 >= LZ_BIAS)
        return h16;                     /* an error (LZERROR_*), or an LZ handle */
    if (!f)
        f = (F2)GetProcAddress(GetModuleHandleA("W32SKRNL"), "W32S_WrapDos");
    return f ? f(h16, 0) : h16;
}

static u32 lz(const char *name, u32 *cache)
{
    return t32_procc("LZEXPAND", name, cache);
}

u32 __stdcall LZOpenFileA(const char *name, u8 *of, u32 style)
{
    static u32 f;
    T16ARGS a;
    u32 p, po, r;
    if (!name || !of) {                 /* (3.1's Win32s: 57h, before LZEXPAND) */
        SetLastError(0x57);
        return 0xFFFFFFFFu;
    }
    p = t32_str(name);
    po = t32_ptr(of, 136);
    a.n = 0;
    t32_d(&a, p);
    t32_d(&a, po);
    t32_w(&a, style);
    r = t32_call(lz("LZOPENFILE", &f), &a);
    t32_unstr(p, name);
    t32_free(po);
    if (style & 0x4300u)                /* OF_EXIST, OF_PARSE, OF_DELETE: no handle */
        return (u32)(s32)(s16)r;
    return to32(r & 0xFFFFu);
}

/* a handle that is neither: -1, LZERROR_BADINHANDLE (3.1's Win32s; LZInit
   the last error 6, LZCopy 57h) */
#define BADH(h) (dos_of(h) == 0xFFFFFFFFu)

u32 __stdcall LZInit(u32 h)
{
    static u32 f;
    T16ARGS a;
    if (BADH(h)) {
        SetLastError(6);
        return 0xFFFFFFFFu;
    }
    a.n = 0;
    t32_w(&a, dos_of(h));
    return to32(t32_call(lz("LZINIT", &f), &a) & 0xFFFFu);
}

void __stdcall LZClose(u32 h)
{
    static u32 f;
    T16ARGS a;
    a.n = 0;
    t32_w(&a, dos_of(h));
    t32_call(lz("LZCLOSE", &f), &a);
}

u32 __stdcall LZRead(u32 h, char *buf, u32 n)
{
    static u32 f;
    T16ARGS a;
    u32 done = 0;
    if (BADH(h))
        return 0xFFFFFFFFu;
    /* 16-bit counts: the buffer in pieces under 32 KB */
    while (n) {
        u32 k = n > 0x7FF0u ? 0x7FF0u : n, p = t32_ptr(buf + done, k), r;
        a.n = 0;
        t32_w(&a, dos_of(h));
        t32_d(&a, p);
        t32_w(&a, k);
        r = (u32)(s32)(s16)t32_call(lz("LZREAD", &f), &a);
        t32_free(p);
        if ((s32)r < 0)
            return done ? done : r;
        done += r;
        if (r < k)
            break;
        n -= k;
    }
    return done;
}

u32 __stdcall LZSeek(u32 h, u32 off, u32 origin)
{
    static u32 f;
    T16ARGS a;
    if (BADH(h))
        return 0xFFFFFFFFu;
    a.n = 0;
    t32_w(&a, dos_of(h));
    t32_d(&a, off);
    t32_w(&a, origin);
    return t32_call(lz("LZSEEK", &f), &a);
}

static u32 copy(const char *name, u32 *cache, u32 s, u32 d)
{
    T16ARGS a;
    if (BADH(s) || BADH(d)) {
        SetLastError(0x57);
        return 0xFFFFFFFFu;
    }
    a.n = 0;
    t32_w(&a, dos_of(s));
    t32_w(&a, dos_of(d));
    return t32_call(lz(name, cache), &a);
}

u32 __stdcall LZCopy(u32 s, u32 d)
{
    static u32 f;
    return copy("LZCOPY", &f, s, d);
}

u32 __stdcall CopyLZFile(u32 s, u32 d)
{
    static u32 f;
    return copy("COPYLZFILE", &f, s, d);
}

u32 __stdcall GetExpandedNameA(const char *src, char *dst)
{
    static u32 f;
    T16ARGS a;
    u32 ps, pd, r;
    if (!src || !src[0] || !dst) {
        SetLastError(0x57);             /* (no name: 0, 57h, as 3.1's Win32s, before 16 bits) */
        return 0;
    }
    ps = t32_str(src);
    pd = t32_ptr(dst, 260);
    a.n = 0;
    t32_d(&a, ps);
    t32_d(&a, pd);
    r = (u32)(s32)(s16)t32_call(lz("GETEXPANDEDNAME", &f), &a);
    t32_unstr(ps, src);
    t32_free(pd);
    return r;
}

u32 __stdcall LZStart(void)
{
    static u32 f;
    T16ARGS a;
    a.n = 0;
    return (u32)(s32)(s16)t32_call(lz("LZSTART", &f), &a);
}

void __stdcall LZDone(void)
{
    static u32 f;
    T16ARGS a;
    a.n = 0;
    t32_call(lz("LZDONE", &f), &a);
}

u32 __stdcall lz32_entry(u32 hi, u32 reason, u32 res)
{
    (void)hi, (void)res;
    if (reason == 1)
        return t32_init();
    return 1;
}
