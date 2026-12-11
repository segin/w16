/*
 * winmm.c - w16's WINMM.DLL for its own Win32s: Windows 3.1's MMSYSTEM.DLL
 * (and USER's installable drivers), what the generated thunks
 * (winmm.spec) do not do.
 *
 * Devices: a wave or MIDI device is opened with its callback our hidden
 * window's (CALLBACK_WINDOW), whatever the program asked; there each
 * MM_* message brings the program's header up to date and goes on to the
 * program's own callback: a window (posted), a function (called, at
 * task time: UNVERIFIED Win32s's timing) or a thread (posted). A header
 * has a 16-bit copy in fixed memory from PrepareHeader to
 * UnprepareHeader, its data a 16:16 pointer over the program's buffer
 * (tiled past 64 KB). timeSetEvent's callback, at interrupt time in 16
 * bits, is WIN32S16's W32S16_TimeCB, which posts the hidden window.
 * Structures with UINTs (capabilities, MMTIME, joystick positions,
 * MMIOINFO) are converted; MCI's command structures get 16:16 pointers
 * for their strings and 16-bit RECTs. The wide-character functions
 * Win32s has go through the ANSI ones.
 */
#include "thunk32.h"

u32 __stdcall GetModuleHandleA(const char *);
u32 __stdcall RegisterClassA(const void *);
u32 __stdcall CreateWindowExA(u32, const char *, const char *, u32, s32, s32, s32, s32, u32,
                              u32, u32, void *);
u32 __stdcall DefWindowProcA(u32, u32, u32, u32);
u32 __stdcall PostMessageA(u32, u32, u32, u32);
u32 __stdcall PostThreadMessageA(u32, u32, u32, u32);
u32 __stdcall FindResourceA(u32, const char *, const char *);
u32 __stdcall LoadResource(u32, u32);
void *__stdcall LockResource(u32);
void __stdcall SetLastError(u32);
int __stdcall IsBadReadPtr(const void *, u32);
u32 __stdcall GetPrivateProfileIntA(const char *, const char *, s32, const char *);

#define LOW(v)  ((u32)(v) & 0xFFFFu)
#define HIGH(v) (((u32)(v) >> 16) & 0xFFFFu)

static u32 mm(const char *name, u32 *cache)
{
    return t32_procc("MMSYSTEM", name, cache);
}

static u32 kern(const char *name, u32 *cache)
{
    return t32_procc("KERNEL", name, cache);
}

/* ---- 16-bit memory ---- */

/* a fixed 16-bit block (its handle at *h) and its 16:16 address */
static u32 fixed16(u32 n, u32 *h)
{
    static u32 ga, gl;
    T16ARGS a;
    a.n = 0;
    t32_w(&a, 0x2040);                  /* GMEM_FIXED | GMEM_SHARE | GMEM_ZEROINIT */
    t32_d(&a, n);
    *h = t32_call(kern("GLOBALALLOC", &ga), &a) & 0xFFFFu;
    if (!*h)
        return 0;
    a.n = 0;
    t32_w(&a, *h);
    return t32_call(kern("GLOBALLOCK", &gl), &a);
}

static void free16(u32 h)
{
    static u32 gu, gf;
    T16ARGS a;
    if (!h)
        return;
    a.n = 0;
    t32_w(&a, h);
    t32_call(kern("GLOBALUNLOCK", &gu), &a);
    a.n = 0;
    t32_w(&a, h);
    t32_call(kern("GLOBALFREE", &gf), &a);
}

static void wtoa(char *d, const u16 *s, u32 n)
{
    u32 i;
    for (i = 0; s && s[i] && i + 1 < n; i++)
        d[i] = (char)s[i];
    d[i] = 0;
}

static void atow(u16 *d, const char *s, u32 n)
{
    u32 i;
    for (i = 0; s && s[i] && i + 1 < n; i++)
        d[i] = (u8)s[i];
    d[i] = 0;
}

/* ---- devices and their headers ---- */

enum { WAVEOUT, WAVEIN, MIDIOUT, MIDIIN };

typedef struct {
    u32 used, kind, h16, cb, inst, flags;
} DEV;
static DEV devs[32];

typedef struct {
    u32 used, hdr32, h, p16, data16, dev16;
} HDR;
static HDR hdrs[64];

#pragma pack(push, 1)
typedef struct {                        /* WAVEHDR and MIDIHDR in 16 bits */
    u32 lpData, dwBufferLength, dwBytesRecorded, dwUser, dwFlags, dwLoops, lpNext, reserved;
} MMHDR16;
#pragma pack(pop)

static u32 hwnd_mm;

static DEV *dev_of16(u32 h16)
{
    u32 i;
    for (i = 0; i < 32; i++)
        if (devs[i].used && devs[i].h16 == (h16 & 0xFFFFu))
            return &devs[i];
    return 0;
}

static HDR *hdr_of32(u32 hdr32)
{
    u32 i;
    for (i = 0; i < 64; i++)
        if (hdrs[i].used && hdrs[i].hdr32 == hdr32)
            return &hdrs[i];
    return 0;
}

static HDR *hdr_of16(u32 p16)
{
    u32 i;
    for (i = 0; i < 64; i++)
        if (hdrs[i].used && hdrs[i].p16 == p16)
            return &hdrs[i];
    return 0;
}

/* the program's header from the 16-bit one (flags, bytes recorded) */
static void hdr_sync(HDR *x)
{
    const MMHDR16 *s = (const MMHDR16 *)t32_flat(x->p16);
    u32 *d = (u32 *)x->hdr32;
    d[2] = s->dwBytesRecorded;
    d[4] = s->dwFlags;
}

/* timeSetEvent's events */
typedef struct { u32 used, proc, user, id, oneshot; } TEV;
static TEV tevs[16];

typedef void (__stdcall *MMCB)(u32, u32, u32, u32, u32);
typedef void (__stdcall *TIMECB)(u32, u32, u32, u32, u32);

static u32 __stdcall mm_wndproc(u32 hwnd, u32 msg, u32 wp, u32 lp)
{
    DEV *d;
    HDR *x;
    if (msg == 0x500) {                 /* a timer event (W32S16_TimeCB) */
        u32 i = LOW(lp);
        if (i < 16 && tevs[i].used && tevs[i].id == LOW(wp)) {
            TEV t = tevs[i];
            if (t.oneshot)
                tevs[i].used = 0;
            ((TIMECB)t.proc)(t.id, 0, t.user, 0, 0);
        }
        return 0;
    }
    if (msg < 0x3BB || msg > 0x3C9)
        return DefWindowProcA(hwnd, msg, wp, lp);
    d = dev_of16(wp);
    if (!d)
        return 0;
    /* a header's lParam: the program's header, brought up to date */
    if (msg == 0x3BD || msg == 0x3C0 || msg == 0x3C4 || msg == 0x3C6 || msg == 0x3C9) {
        x = hdr_of16(lp);
        if (x) {
            hdr_sync(x);
            lp = x->hdr32;
        }
    }
    switch (d->flags & 0x70000u) {
    case 0x10000u:                      /* CALLBACK_WINDOW */
        PostMessageA(d->cb, msg, d->h16, lp);
        break;
    case 0x20000u:                      /* CALLBACK_THREAD (TASK) */
        PostThreadMessageA(d->cb, msg, d->h16, lp);
        break;
    case 0x30000u:                      /* CALLBACK_FUNCTION: the MM_ number is the message */
        if (d->cb)
            ((MMCB)d->cb)(d->h16, msg, d->inst, lp, 0);
        break;
    }
    if (msg == 0x3BC || msg == 0x3BF || msg == 0x3C2 || msg == 0x3C8)    /* *_CLOSE */
        d->used = 0;
    return 0;
}

static u32 mm_window(void)
{
    if (!hwnd_mm) {
        u32 wc[10];
        t32_zero(wc, sizeof wc);
        wc[1] = (u32)mm_wndproc;
        wc[4] = GetModuleHandleA(0);
        wc[9] = (u32)"W32sWinMM";
        RegisterClassA(wc);
        hwnd_mm = CreateWindowExA(0, "W32sWinMM", "", 0, 0, 0, 0, 0, 0, 0, GetModuleHandleA(0), 0);
    }
    return hwnd_mm;
}

/* waveOutOpen and the others: our window the callback */
static u32 dev_open(const char *name, u32 *cache, u32 kind, u32 *ph, u32 id, const void *fmt,
                    u32 fmtlen, u32 cb, u32 inst, u32 flags)
{
    T16ARGS a;
    u16 h16 = 0;
    u32 ph16, pf = 0, r, i;
    DEV *d = 0;
    if (!(flags & 1)) {                 /* not WAVE_FORMAT_QUERY */
        for (i = 0; i < 32 && devs[i].used; i++)
            ;
        if (i == 32)
            return 4;                   /* MMSYSERR_NOMEM (UNVERIFIED) */
        d = &devs[i];
    }
    ph16 = ph ? t32_ptr(&h16, 2) : 0;
    if (fmt)
        pf = t32_ptr(fmt, fmtlen);
    a.n = 0;
    t32_d(&a, ph16);
    t32_w(&a, id);
    if (kind == WAVEOUT || kind == WAVEIN)
        t32_d(&a, pf);
    t32_d(&a, d ? mm_window() : 0);
    t32_d(&a, 0);
    t32_d(&a, d ? ((flags & ~0x70000u) | 0x10000u) : (flags & ~0x70000u));
    r = t32_call(mm(name, cache), &a) & 0xFFFFu;
    t32_free(ph16);
    t32_free(pf);
    if (ph)
        *ph = h16;
    if (!r && d) {
        d->used = 1;
        d->kind = kind;
        d->h16 = h16;
        d->cb = cb;
        d->inst = inst;
        d->flags = flags;
    }
    return r;
}

static u32 fmt_len(const u16 *f)
{
    return f && f[0] != 1 ? 18u + f[8] : 16u;  /* WAVEFORMATEX's cbSize, but for PCM */
}

u32 __stdcall waveOutOpen(u32 *ph, u32 id, const u16 *fmt, u32 cb, u32 inst, u32 flags)
{
    static u32 f;
    return dev_open("WAVEOUTOPEN", &f, WAVEOUT, ph, id, fmt, fmt_len(fmt), cb, inst, flags);
}

u32 __stdcall waveInOpen(u32 *ph, u32 id, const u16 *fmt, u32 cb, u32 inst, u32 flags)
{
    static u32 f;
    return dev_open("WAVEINOPEN", &f, WAVEIN, ph, id, fmt, fmt_len(fmt), cb, inst, flags);
}

u32 __stdcall midiOutOpen(u32 *ph, u32 id, u32 cb, u32 inst, u32 flags)
{
    static u32 f;
    return dev_open("MIDIOUTOPEN", &f, MIDIOUT, ph, id, 0, 0, cb, inst, flags);
}

u32 __stdcall midiInOpen(u32 *ph, u32 id, u32 cb, u32 inst, u32 flags)
{
    static u32 f;
    return dev_open("MIDIINOPEN", &f, MIDIIN, ph, id, 0, 0, cb, inst, flags);
}

/* PrepareHeader: the 16-bit copy made; UnprepareHeader: gone; Write and
   AddBuffer: the copy brought up to date first */
static u32 hdr_call(const char *name, u32 *cache, u32 h, u32 *hdr, u32 op)
{
    T16ARGS a;
    HDR *x = hdr_of32((u32)hdr);
    MMHDR16 *s;
    u32 r, i;
    if (!hdr)
        return 11;                      /* MMSYSERR_INVALPARAM */
    if (op == 0 && !x) {                /* prepare */
        for (i = 0; i < 64 && hdrs[i].used; i++)
            ;
        if (i == 64)
            return 4;
        x = &hdrs[i];
        x->p16 = fixed16(sizeof(MMHDR16), &x->h);
        if (!x->p16)
            return 4;
        x->data16 = hdr[0] ? t32_ptr((const void *)hdr[0], hdr[1]) : 0;
        x->hdr32 = (u32)hdr;
        x->dev16 = h;
        x->used = 1;
    }
    if (!x)
        return 0x21;                    /* WAVERR_UNPREPARED */
    s = (MMHDR16 *)t32_flat(x->p16);
    s->lpData = x->data16;
    s->dwBufferLength = hdr[1];
    s->dwUser = hdr[3];
    if (op != 2)
        s->dwFlags = hdr[4];
    s->dwLoops = hdr[5];
    a.n = 0;
    t32_w(&a, h);
    t32_d(&a, x->p16);
    t32_w(&a, sizeof(MMHDR16));
    r = t32_call(t32_procc("MMSYSTEM", name, cache), &a) & 0xFFFFu;
    hdr[2] = s->dwBytesRecorded;
    hdr[4] = s->dwFlags;
    if (op == 2 && !r) {                /* unprepared */
        t32_free(x->data16);
        free16(x->h);
        x->used = 0;
    }
    return r;
}

/* a header smaller than WAVEHDR's or MIDIHDR's 32 bytes: MMSYSERR_INVALPARAM
   (3.1's Win32s, first) */
#define HDRFN(fn, name, op) \
    u32 __stdcall fn(u32 h, u32 *hdr, u32 cb) { static u32 f; return cb < 28 ? 11 : hdr_call(name, &f, h, hdr, op); }

HDRFN(waveOutPrepareHeader, "WAVEOUTPREPAREHEADER", 0)
HDRFN(waveOutWrite, "WAVEOUTWRITE", 1)
HDRFN(waveOutUnprepareHeader, "WAVEOUTUNPREPAREHEADER", 2)
HDRFN(waveInPrepareHeader, "WAVEINPREPAREHEADER", 0)
HDRFN(waveInAddBuffer, "WAVEINADDBUFFER", 1)
HDRFN(waveInUnprepareHeader, "WAVEINUNPREPAREHEADER", 2)
HDRFN(midiOutPrepareHeader, "MIDIOUTPREPAREHEADER", 0)
HDRFN(midiOutLongMsg, "MIDIOUTLONGMSG", 1)
HDRFN(midiOutUnprepareHeader, "MIDIOUTUNPREPAREHEADER", 2)
HDRFN(midiInPrepareHeader, "MIDIINPREPAREHEADER", 0)
HDRFN(midiInAddBuffer, "MIDIINADDBUFFER", 1)
HDRFN(midiInUnprepareHeader, "MIDIINUNPREPAREHEADER", 2)

/* ---- IDs: UINT pointers ---- */

static u32 get_id(const char *name, u32 *cache, u32 h, u32 *id)
{
    T16ARGS a;
    u16 v = 0;
    u32 p = id ? t32_ptr(&v, 2) : 0, r;
    a.n = 0;
    t32_w(&a, h);
    t32_d(&a, p);
    r = t32_call(mm(name, cache), &a) & 0xFFFFu;
    t32_free(p);
    if (id)
        *id = v == 0xFFFF ? 0xFFFFFFFFu : v;
    return r;
}

u32 __stdcall waveOutGetID(u32 h, u32 *id) { static u32 f; return get_id("WAVEOUTGETID", &f, h, id); }
u32 __stdcall waveInGetID(u32 h, u32 *id) { static u32 f; return get_id("WAVEINGETID", &f, h, id); }
u32 __stdcall midiOutGetID(u32 h, u32 *id) { static u32 f; return get_id("MIDIOUTGETID", &f, h, id); }
u32 __stdcall midiInGetID(u32 h, u32 *id) { static u32 f; return get_id("MIDIINGETID", &f, h, id); }

u32 __stdcall joyGetThreshold(u32 id, u32 *t)
{
    static u32 f;
    T16ARGS a;
    u16 v = 0;
    u32 p = t ? t32_ptr(&v, 2) : 0, r;
    a.n = 0;
    t32_w(&a, id);
    t32_d(&a, p);
    r = t32_call(mm("JOYGETTHRESHOLD", &f), &a) & 0xFFFFu;
    t32_free(p);
    if (t)
        *t = v;
    return r;
}

/* ---- MMTIME: UINT wType, then 4 bytes (or SMPTE's 6) ---- */

static u32 get_pos(const char *name, u32 *cache, u32 h, u32 *t, u32 cb)
{
    T16ARGS a;
    u8 m[8];
    u32 p, r;
    (void)cb;
    if (!t)
        return 11;
    t32_zero(m, sizeof m);
    *(u16 *)m = (u16)t[0];
    p = t32_ptr(m, sizeof m);
    a.n = 0;
    t32_w(&a, h);
    t32_d(&a, p);
    t32_w(&a, sizeof m);
    r = t32_call(mm(name, cache), &a) & 0xFFFFu;
    t32_free(p);
    t[0] = *(u16 *)m;
    t32_copy(&t[1], m + 2, 6);
    return r;
}

u32 __stdcall waveOutGetPosition(u32 h, u32 *t, u32 cb) { static u32 f; return get_pos("WAVEOUTGETPOSITION", &f, h, t, cb); }
u32 __stdcall waveInGetPosition(u32 h, u32 *t, u32 cb) { static u32 f; return get_pos("WAVEINGETPOSITION", &f, h, t, cb); }

u32 __stdcall timeGetSystemTime(u32 *t, u32 cb)
{
    static u32 f;
    T16ARGS a;
    u8 m[8];
    u32 p, r;
    if (!t)
        return 11;
    if (cb < 12)                        /* TIMERR_STRUCT (3.1's Win32s, a size of 0; */
        return 0x81;                    /* UNVERIFIED for 1 to 11) */
    p = t32_ptr(m, sizeof m);
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, sizeof m);
    r = t32_call(mm("TIMEGETSYSTEMTIME", &f), &a) & 0xFFFFu;
    t32_free(p);
    t[0] = *(u16 *)m;
    t[1] = *(u32 *)(m + 2);
    return r;
}

u32 __stdcall timeGetDevCaps(u32 *tc, u32 cb)
{
    static u32 f;
    T16ARGS a;
    u16 v[2];
    u32 p, r;
    if (!tc || cb < 8)
        return 97;                      /* TIMERR_NOCANDO (3.1's Win32s) */
    p = t32_ptr(v, 4);
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, 4);
    r = t32_call(mm("TIMEGETDEVCAPS", &f), &a) & 0xFFFFu;
    t32_free(p);
    tc[0] = v[0];
    tc[1] = v[1];
    return r;
}

u32 __stdcall timeSetEvent(u32 delay, u32 res, u32 proc, u32 user, u32 flags)
{
    static u32 f, cb16;
    T16ARGS a;
    u32 i, id;
    if (!proc)
        return 0;
    /* Win32s 1.30c's timeSetEvent fails (0: W32X on 3.1, a one-shot
       event of 100 ms); w16's delivers it, an enhancement; [w16]
       Win32sTimeEvents=0 in SYSTEM.INI gives 3.1's */
    if (!GetPrivateProfileIntA("w16", "Win32sTimeEvents", 1, "SYSTEM.INI"))
        return 0;
    for (i = 0; i < 16 && tevs[i].used; i++)
        ;
    if (i == 16)
        return 0;
    if (!cb16)
        cb16 = t32_proc("WIN32S16", "W32S16_TIMECB");
    if (!cb16 || !mm_window())
        return 0;
    tevs[i].used = 1;
    tevs[i].proc = proc;
    tevs[i].user = user;
    tevs[i].oneshot = !(flags & 1);     /* TIME_PERIODIC */
    a.n = 0;
    t32_w(&a, delay > 0xFFFFu ? 0xFFFFu : delay);
    t32_w(&a, res);
    t32_d(&a, cb16);
    t32_d(&a, (hwnd_mm << 16) | i);
    t32_w(&a, flags & 1);
    id = t32_call(mm("TIMESETEVENT", &f), &a) & 0xFFFFu;
    if (!id)
        tevs[i].used = 0;
    tevs[i].id = id;
    return id;
}

u32 __stdcall timeKillEvent(u32 id)
{
    static u32 f;
    T16ARGS a;
    u32 i;
    if (!id)
        return 97;                      /* TIMERR_NOCANDO (3.1's Win32s) */
    for (i = 0; i < 16; i++)
        if (tevs[i].used && tevs[i].id == id)
            tevs[i].used = 0;
    a.n = 0;
    t32_w(&a, id);
    return t32_call(mm("TIMEKILLEVENT", &f), &a) & 0xFFFFu;
}

/* ---- capabilities: UINT vDriverVersion and the like widened ---- */

static u32 caps16(const char *name, u32 *cache, u32 id, u8 *b, u32 n)
{
    T16ARGS a;
    u32 p = t32_ptr(b, n), r;
    t32_zero(b, n);
    a.n = 0;
    t32_w(&a, id);
    t32_d(&a, p);
    t32_w(&a, n);
    r = t32_call(mm(name, cache), &a) & 0xFFFFu;
    t32_free(p);
    return r;
}

/* the common part: wMid, wPid, vDriverVersion, szPname[32] (16: 38
   bytes; Win32: 40) */
static void caps_head(u8 *d, const u8 *s)
{
    *(u16 *)d = *(const u16 *)s;
    *(u16 *)(d + 2) = *(const u16 *)(s + 2);
    *(u32 *)(d + 4) = *(const u16 *)(s + 4);
    t32_copy(d + 8, s + 6, 32);
}

#define NOROOM(cb) do { if (!(cb)) return 0; } while (0)

static void copy_out(void *dst, const u8 *src, u32 n, u32 cb)
{
    t32_copy(dst, src, cb < n ? cb : n);
}

u32 __stdcall waveOutGetDevCapsA(u32 id, void *c, u32 cb)
{
    static u32 f;
    u8 s[46], d[52];
    u32 r;
    NOROOM(cb);
    r = caps16("WAVEOUTGETDEVCAPS", &f, id, s, sizeof s);
    if (r || !c)
        return r ? r : 11;
    t32_zero(d, sizeof d);
    caps_head(d, s);
    *(u32 *)(d + 40) = *(u32 *)(s + 38);    /* dwFormats */
    *(u16 *)(d + 44) = *(u16 *)(s + 42);    /* wChannels */
    *(u32 *)(d + 48) = *(u32 *)(s + 44);    /* dwSupport */
    copy_out(c, d, sizeof d, cb);
    return 0;
}

u32 __stdcall waveInGetDevCapsA(u32 id, void *c, u32 cb)
{
    static u32 f;
    u8 s[44], d[48];
    u32 r;
    NOROOM(cb);
    r = caps16("WAVEINGETDEVCAPS", &f, id, s, sizeof s);
    if (r || !c)
        return r ? r : 11;
    t32_zero(d, sizeof d);
    caps_head(d, s);
    *(u32 *)(d + 40) = *(u32 *)(s + 38);
    *(u16 *)(d + 44) = *(u16 *)(s + 42);
    copy_out(c, d, sizeof d, cb);
    return 0;
}

u32 __stdcall midiOutGetDevCapsA(u32 id, void *c, u32 cb)
{
    static u32 f;
    u8 s[50], d[52];
    u32 r;
    NOROOM(cb);
    r = caps16("MIDIOUTGETDEVCAPS", &f, id, s, sizeof s);
    if (r || !c)
        return r ? r : 11;
    t32_zero(d, sizeof d);
    caps_head(d, s);
    t32_copy(d + 40, s + 38, 8);        /* wTechnology, wVoices, wNotes, wChannelMask */
    *(u32 *)(d + 48) = *(u32 *)(s + 46);
    copy_out(c, d, sizeof d, cb);
    return 0;
}

u32 __stdcall midiInGetDevCapsA(u32 id, void *c, u32 cb)
{
    static u32 f;
    u8 s[38], d[40];
    u32 r;
    NOROOM(cb);
    r = caps16("MIDIINGETDEVCAPS", &f, id, s, sizeof s);
    if (r || !c)
        return r ? r : 11;
    caps_head(d, s);
    copy_out(c, d, sizeof d, cb);
    return 0;
}

u32 __stdcall auxGetDevCapsA(u32 id, void *c, u32 cb)
{
    static u32 f;
    u8 s[44], d[48];
    u32 r;
    NOROOM(cb);
    r = caps16("AUXGETDEVCAPS", &f, id, s, sizeof s);
    if (r || !c)
        return r ? r : 11;
    t32_zero(d, sizeof d);
    caps_head(d, s);
    *(u16 *)(d + 40) = *(u16 *)(s + 38);    /* wTechnology */
    *(u32 *)(d + 44) = *(u32 *)(s + 40);    /* dwSupport */
    copy_out(c, d, sizeof d, cb);
    return 0;
}

/* JOYCAPS: wMid, wPid, szPname[32], then nine UINTs */
u32 __stdcall joyGetDevCapsA(u32 id, void *c, u32 cb)
{
    static u32 f;
    u8 s[54], d[72];
    u32 r, i;
    NOROOM(cb);
    r = caps16("JOYGETDEVCAPS", &f, id, s, sizeof s);
    if (r || !c)
        return r ? r : 11;
    t32_copy(d, s, 36);
    for (i = 0; i < 9; i++)
        *(u32 *)(d + 36 + i * 4) = *(u16 *)(s + 36 + i * 2);
    copy_out(c, d, sizeof d, cb);
    return 0;
}

u32 __stdcall joyGetPos(u32 id, u32 *ji)
{
    static u32 f;
    T16ARGS a;
    u16 v[4];
    u32 p, r, i;
    if (!ji)
        return 11;
    p = t32_ptr(v, sizeof v);
    a.n = 0;
    t32_w(&a, id);
    t32_d(&a, p);
    r = t32_call(mm("JOYGETPOS", &f), &a) & 0xFFFFu;
    t32_free(p);
    for (i = 0; i < 4; i++)
        ji[i] = v[i];
    return r;
}

/* ---- sounds ---- */

static u32 snd_mem;                     /* the 16:16 pointer an asynchronous sound plays from */

static u32 snd(const void *s, u32 flags)
{
    static u32 f;
    T16ARGS a;
    u32 p, r;
    if (flags & 4) {                    /* SND_MEMORY: a RIFF image, its size in it */
        t32_free(snd_mem);
        snd_mem = 0;
        p = s ? t32_ptr(s, *((const u32 *)s + 1) + 8) : 0;
    } else {
        p = t32_str((const char *)s);
    }
    a.n = 0;
    t32_d(&a, p);
    t32_w(&a, flags & 0x1F);
    r = t32_call(mm("SNDPLAYSOUND", &f), &a) & 0xFFFFu;
    if (flags & 4) {
        if (flags & 1)
            snd_mem = p;                /* SND_ASYNC: it plays on */
        else
            t32_free(p);
    } else {
        t32_unstr(p, (const char *)s);
    }
    return r;
}

u32 __stdcall sndPlaySoundA(const char *s, u32 flags)
{
    return snd(s, flags);
}

/* PlaySound: SND_RESOURCE (40004h) a WAVE resource of the module,
   SND_ALIAS and SND_FILENAME what sndPlaySound finds by itself */
u32 __stdcall PlaySoundA(const char *s, u32 hmod, u32 flags)
{
    if ((flags & 0x40004u) == 0x40004u) {
        u32 r = FindResourceA(hmod, s, "WAVE");
        const void *w = r ? LockResource(LoadResource(hmod, r)) : 0;
        return w ? snd(w, (flags & 0x1B) | 4) : 0;
    }
    return snd(s, flags & 0x1F);
}

static u32 __stdcall sndPlaySoundW_w(const u16 *s, u32 flags)
{
    char b[260];
    if (flags & 4)
        return snd(s, flags);
    wtoa(b, s, sizeof b);
    return snd(s ? b : 0, flags);
}

static u32 __stdcall PlaySoundW_w(const u16 *s, u32 hmod, u32 flags)
{
    char b[260];
    if ((flags & 4) && !(flags & 0x40000u))
        return snd(s, flags & 0x1F);
    wtoa(b, s, sizeof b);
    return PlaySoundA((u32)s >> 16 ? b : (const char *)s, hmod, flags);
}

/* ---- MCI ---- */

static u32 cmd16;

/* the command's structure as MMSYSTEM takes it: strings as 16:16
   pointers (MCI_OPEN's type, element and alias; MCI_INFO's and
   MCI_SYSINFO's buffer; MCI_LOAD's and MCI_SAVE's file; MCI_WINDOW's
   text), RECTs 16-bit (MCI_PUT, MCI_WHERE: after the callback) */
u32 __stdcall mciSendCommandA(u32 dev, u32 msg, u32 flags, u32 *p)
{
    T16ARGS a;
    u32 q[16], ptrs[4], np = 0, i, r, p16 = 0;
    s16 *rc = 0;
    if (p) {
        for (i = 0; i < 16; i++)
            q[i] = !IsBadReadPtr(p + i, 4) ? p[i] : 0;
        switch (msg) {
        case 0x803:                     /* MCI_OPEN */
            for (i = 2; i <= 4; i++) {
                u32 bit = i == 2 ? 0x2000u : i == 3 ? 0x200u : 0x400u;   /* _TYPE, _ELEMENT, _ALIAS */
                if ((flags & bit) && q[i] >> 16 &&
                    !(i == 2 && (flags & 0x1000u)) && !(i == 3 && (flags & 0x800u)))  /* _TYPE_ID, _ELEMENT_ID */
                    q[i] = ptrs[np++] = t32_str((const char *)q[i]);
            }
            break;
        case 0x80A:                     /* MCI_INFO */
        case 0x810:                     /* MCI_SYSINFO */
            if (q[1])
                q[1] = ptrs[np++] = t32_ptr((const void *)p[1], p[2]);
            break;
        case 0x850:                     /* MCI_LOAD */
        case 0x813:                     /* MCI_SAVE */
            if ((flags & 0x100u) && q[1] >> 16)     /* MCI_LOAD_FILE */
                q[1] = ptrs[np++] = t32_str((const char *)p[1]);
            break;
        case 0x841:                     /* MCI_WINDOW */
            if ((flags & 0x80000u) && q[3] >> 16)   /* MCI_ANIM_WINDOW_TEXT */
                q[3] = ptrs[np++] = t32_str((const char *)p[3]);
            break;
        case 0x842:                     /* MCI_PUT */
        case 0x843:                     /* MCI_WHERE */
            rc = (s16 *)&q[1];
            for (i = 0; i < 4; i++)
                rc[i] = (s16)p[1 + i];
            break;
        }
        p16 = t32_ptr(q, sizeof q);
    }
    a.n = 0;
    t32_w(&a, dev);
    t32_w(&a, msg);
    t32_d(&a, flags);
    t32_d(&a, p16);
    r = t32_call(mm("MCISENDCOMMAND", &cmd16), &a);
    if (p) {
        /* the results: back where they were (UINT device ID, DWORD return) */
        if (msg == 0x843 && rc)
            for (i = 0; i < 4; i++)
                p[1 + i] = (u32)(s32)rc[i];
        else if (msg == 0x803)
            p[1] = LOW(q[1]);
        else if (msg == 0x814 || msg == 0x80B)  /* MCI_STATUS, MCI_GETDEVCAPS: dwReturn */
            p[1] = q[1];
        t32_free(p16);
    }
    for (i = 0; i < np; i++)
        t32_free(ptrs[i]);
    return r;
}

/* MCI's yield procedures (UINT, DWORD): one stub, the procedure kept */
typedef u32 (__stdcall *YIELD)(u32, u32);
static struct { u32 dev, proc; } yields[8];

static u32 __stdcall yield_in(u32 id, u32 hi, u32 lo)
{
    u32 i;
    for (i = 0; i < 8; i++)
        if (yields[i].dev == id && yields[i].proc)
            return ((YIELD)yields[i].proc)(id, lo | (hi << 16));
    return 0;
}

u32 __stdcall mciSetYieldProc(u32 dev, u32 proc, u32 data)
{
    static u32 f, stub;
    T16ARGS a;
    u32 i;
    if (!stub)
        stub = t32_cb((u32)yield_in, 3, T32_CB_WORDS);
    for (i = 0; i < 8; i++)
        if (yields[i].dev == dev || !yields[i].proc)
            break;
    if (i < 8) {
        yields[i].dev = dev;
        yields[i].proc = proc;
    }
    a.n = 0;
    t32_w(&a, dev);
    t32_d(&a, proc ? stub : 0);
    t32_d(&a, data);
    return t32_call(mm("MCISETYIELDPROC", &f), &a) & 0xFFFFu;
}

u32 __stdcall mciGetYieldProc(u32 dev, u32 *data)
{
    static u32 f;
    T16ARGS a;
    u32 p = data ? t32_ptr(data, 4) : 0, r, i;
    a.n = 0;
    t32_w(&a, dev);
    t32_d(&a, p);
    r = t32_call(mm("MCIGETYIELDPROC", &f), &a);
    t32_free(p);
    if (!r)
        return 0;
    for (i = 0; i < 8; i++)
        if (yields[i].dev == dev && yields[i].proc)
            return yields[i].proc;
    return r;                           /* (a 16-bit procedure) */
}

/* ---- mmio ---- */

#pragma pack(push, 1)
typedef struct {
    u32 dwFlags, fccIOProc, pIOProc;
    u16 wErrorRet, htask;
    s32 cchBuffer;
    u32 pchBuffer, pchNext, pchEndRead, pchEndWrite;
    s32 lBufOffset, lDiskOffset;
    u32 adwInfo[3], dwReserved1, dwReserved2;
    u16 hmmio;
} MMIO16;
#pragma pack(pop)

/* each file's buffer: its 16:16 base and flat base, to move pointers
   between the two */
static struct { u32 h, base16, base32, sel; } bufs[16];

static u32 to16(u32 h, u32 p32)
{
    u32 i, off;
    for (i = 0; i < 16; i++)
        if (bufs[i].h == h && bufs[i].base32 && p32 >= bufs[i].base32) {
            off = p32 - bufs[i].base32 + LOW(bufs[i].base16);
            return (bufs[i].base16 & 0xFFFF0000u) + ((off >> 16) << 19) + LOW(off);
        }
    return 0;
}

static void info_in(u32 *d, const MMIO16 *s)
{
    d[0] = s->dwFlags; d[1] = s->fccIOProc; d[2] = s->pIOProc;
    d[3] = s->wErrorRet; d[4] = s->htask; d[5] = (u32)s->cchBuffer;
    d[6] = t32_flat(s->pchBuffer); d[7] = t32_flat(s->pchNext);
    d[8] = t32_flat(s->pchEndRead); d[9] = t32_flat(s->pchEndWrite);
    d[10] = (u32)s->lBufOffset; d[11] = (u32)s->lDiskOffset;
    d[12] = s->adwInfo[0]; d[13] = s->adwInfo[1]; d[14] = s->adwInfo[2];
    d[15] = s->dwReserved1; d[16] = s->dwReserved2; d[17] = s->hmmio;
}

static void note_buffer(u32 h, const MMIO16 *s)
{
    u32 i, k = 16;
    for (i = 0; i < 16; i++) {
        if (bufs[i].h == h) {
            k = i;
            break;
        }
        if (!bufs[i].h && k == 16)
            k = i;
    }
    if (k < 16) {
        bufs[k].h = h;
        bufs[k].base16 = s->pchBuffer;
        bufs[k].base32 = s->pchBuffer ? t32_flat(s->pchBuffer) : 0;
    }
}

static void info_out(MMIO16 *d, const u32 *s, u32 h)
{
    d->dwFlags = s[0]; d->fccIOProc = s[1]; d->pIOProc = s[2];
    d->wErrorRet = (u16)s[3]; d->htask = (u16)s[4]; d->cchBuffer = (s32)s[5];
    d->pchBuffer = to16(h, s[6]); d->pchNext = to16(h, s[7]);
    d->pchEndRead = to16(h, s[8]); d->pchEndWrite = to16(h, s[9]);
    d->lBufOffset = (s32)s[10]; d->lDiskOffset = (s32)s[11];
    d->adwInfo[0] = s[12]; d->adwInfo[1] = s[13]; d->adwInfo[2] = s[14];
    d->dwReserved1 = s[15]; d->dwReserved2 = s[16]; d->hmmio = (u16)s[17];
}

u32 __stdcall mmioOpenA(char *name, u32 *info, u32 flags)
{
    static u32 f;
    T16ARGS a;
    MMIO16 m;
    u32 pn, pm = 0, h, usebuf = 0, i;
    t32_zero(&m, sizeof m);
    if (info) {
        m.fccIOProc = info[1];
        m.cchBuffer = (s32)info[5];
        if (info[6]) {                  /* the program's buffer: for the file's life */
            m.pchBuffer = t32_ptr((const void *)info[6], info[5]);
            usebuf = m.pchBuffer;
        }
        m.adwInfo[0] = info[12]; m.adwInfo[1] = info[13]; m.adwInfo[2] = info[14];
        pm = t32_ptr(&m, sizeof m);
    }
    pn = name ? t32_ptr(name, 128) : 0;  /* (MMIO_PARSE and MMIO_GETTEMP write it) */
    a.n = 0;
    t32_d(&a, pn);
    t32_d(&a, pm);
    t32_d(&a, flags);
    h = t32_call(mm("MMIOOPEN", &f), &a) & 0xFFFFu;
    t32_free(pn);
    t32_free(pm);
    if (info)
        info[3] = m.wErrorRet;
    if (h) {
        for (i = 0; i < 16 && bufs[i].h; i++)
            ;
        if (i < 16) {
            bufs[i].h = h;
            bufs[i].sel = usebuf;
        }
    } else {
        t32_free(usebuf);
    }
    return h;
}

u32 __stdcall mmioGetInfo(u32 h, u32 *info, u32 flags)
{
    static u32 f;
    T16ARGS a;
    MMIO16 m;
    u32 p, r;
    if (!info)
        return 11;
    p = t32_ptr(&m, sizeof m);
    a.n = 0;
    t32_w(&a, h);
    t32_d(&a, p);
    t32_w(&a, flags);
    r = t32_call(mm("MMIOGETINFO", &f), &a) & 0xFFFFu;
    t32_free(p);
    if (!r) {
        note_buffer(h, &m);
        info_in(info, &m);
    }
    return r;
}

u32 __stdcall mmioSetInfo(u32 h, const u32 *info, u32 flags)
{
    static u32 f;
    T16ARGS a;
    MMIO16 m;
    u32 p, r;
    if (!info)
        return 11;
    info_out(&m, info, h);
    p = t32_ptr(&m, sizeof m);
    a.n = 0;
    t32_w(&a, h);
    t32_d(&a, p);
    t32_w(&a, flags);
    r = t32_call(mm("MMIOSETINFO", &f), &a) & 0xFFFFu;
    t32_free(p);
    return r;
}

u32 __stdcall mmioAdvance(u32 h, u32 *info, u32 flags)
{
    static u32 f;
    T16ARGS a;
    MMIO16 m;
    u32 p = 0, r;
    if (info) {
        info_out(&m, info, h);
        p = t32_ptr(&m, sizeof m);
    }
    a.n = 0;
    t32_w(&a, h);
    t32_d(&a, p);
    t32_w(&a, flags);
    r = t32_call(mm("MMIOADVANCE", &f), &a) & 0xFFFFu;
    if (info) {
        t32_free(p);
        note_buffer(h, &m);
        info_in(info, &m);
    }
    return r;
}

u32 __stdcall mmioSetBuffer(u32 h, void *buf, s32 n, u32 flags)
{
    static u32 f;
    T16ARGS a;
    u32 p = buf ? t32_ptr(buf, (u32)n) : 0, r, i;
    a.n = 0;
    t32_w(&a, h);
    t32_d(&a, p);
    t32_d(&a, (u32)n);
    t32_w(&a, flags);
    r = t32_call(mm("MMIOSETBUFFER", &f), &a) & 0xFFFFu;
    for (i = 0; i < 16; i++)
        if (bufs[i].h == h) {
            t32_free(bufs[i].sel);      /* the earlier buffer of ours, if one */
            bufs[i].sel = r ? 0 : p;
        }
    if (r)
        t32_free(p);
    return r;
}

u32 __stdcall mmioRenameA(const char *a1, const char *a2, const u32 *info, u32 flags)
{
    static u32 f;
    T16ARGS a;
    u32 p1 = t32_str(a1), p2 = t32_str(a2), r;
    (void)info;                         /* (an I/O procedure's: UNVERIFIED) */
    a.n = 0;
    t32_d(&a, p1);
    t32_d(&a, p2);
    t32_d(&a, 0);
    t32_d(&a, flags);
    r = t32_call(mm("MMIORENAME", &f), &a) & 0xFFFFu;
    t32_unstr(p1, a1);
    t32_unstr(p2, a2);
    return r;
}

/* an I/O procedure of the program's is not installed (UNVERIFIED: Win32s's
   calls it); finding and removing pass */
u32 __stdcall mmioInstallIOProcA(u32 fcc, u32 proc, u32 flags)
{
    static u32 f;
    T16ARGS a;
    if (proc && (flags & 0x10000u))     /* MMIO_INSTALLPROC */
        return 0;
    a.n = 0;
    t32_d(&a, fcc);
    t32_d(&a, 0);
    t32_d(&a, flags);
    return t32_call(mm("MMIOINSTALLIOPROC", &f), &a);
}

/* ---- installable drivers (USER's in 3.1) ---- */

u32 __stdcall OpenDriver(const u16 *name, const u16 *section, u32 lp)
{
    static u32 f;
    T16ARGS a;
    char n[128], s[128];
    u32 pn, ps, r;
    wtoa(n, name, sizeof n);
    wtoa(s, section, sizeof s);
    pn = t32_ptr(n, sizeof n);
    ps = section ? t32_ptr(s, sizeof s) : 0;
    a.n = 0;
    t32_d(&a, pn);
    t32_d(&a, ps);
    t32_d(&a, lp);
    r = t32_call(t32_procc("USER", "OPENDRIVER", &f), &a) & 0xFFFFu;
    t32_free(pn);
    t32_free(ps);
    return r;
}

u32 __stdcall CloseDriver(u32 h, u32 l1, u32 l2)
{
    static u32 f;
    T16ARGS a;
    a.n = 0;
    t32_w(&a, h);
    t32_d(&a, l1);
    t32_d(&a, l2);
    return t32_call(t32_procc("USER", "CLOSEDRIVER", &f), &a);
}

u32 __stdcall SendDriverMessage(u32 h, u32 msg, u32 l1, u32 l2)
{
    static u32 f;
    T16ARGS a;
    a.n = 0;
    t32_w(&a, h);
    t32_w(&a, msg);
    t32_d(&a, l1);
    t32_d(&a, l2);
    return t32_call(t32_procc("USER", "SENDDRIVERMESSAGE", &f), &a);
}

u32 __stdcall DefDriverProc(u32 id, u32 h, u32 msg, u32 l1, u32 l2)
{
    static u32 f;
    T16ARGS a;
    a.n = 0;
    t32_d(&a, id);
    t32_w(&a, h);
    t32_w(&a, msg);
    t32_d(&a, l1);
    t32_d(&a, l2);
    return t32_call(t32_procc("USER", "DEFDRIVERPROC", &f), &a);
}

u32 __stdcall DrvGetModuleHandle(u32 h)
{
    static u32 f;
    T16ARGS a;
    a.n = 0;
    t32_w(&a, h);
    return t32_call(t32_procc("USER", "GETDRIVERMODULEHANDLE", &f), &a) & 0xFFFFu;
}

/* ---- the wide-character ones: ANSI underneath ---- */

u32 __stdcall waveOutGetErrorTextA(u32, char *, u32);
u32 __stdcall waveInGetErrorTextA(u32, char *, u32);
u32 __stdcall midiOutGetErrorTextA(u32, char *, u32);
u32 __stdcall midiInGetErrorTextA(u32, char *, u32);
u32 __stdcall mciGetErrorStringA(u32, char *, u32);
u32 __stdcall mciSendStringA(const char *, char *, u32, u32);
u32 __stdcall mciGetDeviceIDA(const char *);
u32 __stdcall mciGetDeviceIDFromElementIDA(u32, const char *);
u32 __stdcall mmioStringToFOURCCA(const char *, u32);

typedef u32 (__stdcall *ERRTEXT)(u32, char *, u32);

static u32 errtext_w(ERRTEXT fn, u32 e, u16 *buf, u32 n)
{
    char b[256];
    u32 r;
    if (!n)
        return 8;                       /* (3.1's Win32s) */
    r = fn(e, b, n < sizeof b ? n : sizeof b);
    if (buf && n)
        atow(buf, b, n);
    return r;
}

static u32 __stdcall waveOutGetErrorTextW_w(u32 e, u16 *b, u32 n) { return errtext_w(waveOutGetErrorTextA, e, b, n); }
static u32 __stdcall waveInGetErrorTextW_w(u32 e, u16 *b, u32 n) { return errtext_w(waveInGetErrorTextA, e, b, n); }
static u32 __stdcall midiOutGetErrorTextW_w(u32 e, u16 *b, u32 n) { return errtext_w(midiOutGetErrorTextA, e, b, n); }
static u32 __stdcall midiInGetErrorTextW_w(u32 e, u16 *b, u32 n) { return errtext_w(midiInGetErrorTextA, e, b, n); }
static u32 __stdcall mciGetErrorStringW_w(u32 e, u16 *b, u32 n) { return errtext_w(mciGetErrorStringA, e, b, n); }

/* the capabilities: szPname at 8 (WCHAR in the W ones) */
typedef u32 (__stdcall *CAPS)(u32, void *, u32);

static u32 caps_w(CAPS fn, u32 id, u8 *c, u32 cb, u32 na, u32 nw, u32 name_at)
{
    u8 a[80], w[160];
    u32 r;
    if (!cb)
        return 8;                       /* MMSYSERR_NOTSUPPORTED (3.1's Win32s) */
    r = fn(id, a, na);
    if (r || !c)
        return r;
    t32_zero(w, sizeof w);
    t32_copy(w, a, name_at);
    atow((u16 *)(w + name_at), (const char *)a + name_at, 32);
    t32_copy(w + name_at + 64, a + name_at + 32, na - name_at - 32);
    t32_copy(c, w, cb < nw ? cb : nw);
    return 0;
}

static u32 __stdcall waveOutGetDevCapsW_w(u32 id, u8 *c, u32 cb) { return caps_w(waveOutGetDevCapsA, id, c, cb, 52, 84, 8); }
static u32 __stdcall waveInGetDevCapsW_w(u32 id, u8 *c, u32 cb) { return caps_w(waveInGetDevCapsA, id, c, cb, 48, 80, 8); }
static u32 __stdcall midiOutGetDevCapsW_w(u32 id, u8 *c, u32 cb) { return caps_w(midiOutGetDevCapsA, id, c, cb, 52, 84, 8); }
static u32 __stdcall midiInGetDevCapsW_w(u32 id, u8 *c, u32 cb) { return caps_w(midiInGetDevCapsA, id, c, cb, 40, 72, 8); }
static u32 __stdcall auxGetDevCapsW_w(u32 id, u8 *c, u32 cb) { return caps_w(auxGetDevCapsA, id, c, cb, 48, 80, 8); }
static u32 __stdcall joyGetDevCapsW_w(u32 id, u8 *c, u32 cb) { return caps_w(joyGetDevCapsA, id, c, cb, 72, 104, 4); }

static u32 __stdcall mciSendStringW_w(const u16 *cmd, u16 *ret, u32 n, u32 hwnd)
{
    char c[512], *r = 0;
    u32 res;
    wtoa(c, cmd, sizeof c);
    if (ret && n)
        r = (char *)t32_alloc(n);
    res = mciSendStringA(c, r, n, hwnd);
    if (r) {
        atow(ret, r, n);
        t32_mfree(r);
    }
    return res;
}

static u32 __stdcall mciGetDeviceIDW_w(const u16 *s)
{
    char b[128];
    wtoa(b, s, sizeof b);
    return mciGetDeviceIDA(b);
}

static u32 __stdcall mciGetDeviceIDFromElementIDW_w(u32 e, const u16 *s)
{
    char b[128];
    wtoa(b, s, sizeof b);
    return mciGetDeviceIDFromElementIDA(e, b);
}

/* MCI's W commands: the same structures, their strings narrowed (and
   MCI_INFO's and MCI_SYSINFO's results widened) */
static u32 __stdcall mciSendCommandW_w(u32 dev, u32 msg, u32 flags, u32 *p)
{
    char s[3][128], *buf = 0;
    u32 q[16], i, r, n;
    if (!p)
        return mciSendCommandA(dev, msg, flags, p);
    t32_copy(q, p, sizeof q);
    if (msg == 0x803) {
        for (i = 2; i <= 4; i++)
            if (q[i] >> 16) {
                wtoa(s[i - 2], (const u16 *)q[i], 128);
                q[i] = (u32)s[i - 2];
            }
    } else if ((msg == 0x850 || msg == 0x813) && q[1] >> 16) {
        wtoa(s[0], (const u16 *)q[1], 128);
        q[1] = (u32)s[0];
    } else if (msg == 0x841 && q[3] >> 16) {
        wtoa(s[0], (const u16 *)q[3], 128);
        q[3] = (u32)s[0];
    } else if ((msg == 0x80A || msg == 0x810) && q[1]) {
        n = q[2];
        buf = (char *)t32_alloc(n + 1);
        q[1] = (u32)buf;
    }
    r = mciSendCommandA(dev, msg, flags, q);
    for (i = 0; i < 16; i++)
        if (i < 2 || !(msg == 0x803 && i <= 4))
            p[i] = (msg == 0x80A || msg == 0x810) && i == 1 ? p[i] : q[i];
    if (buf) {
        atow((u16 *)p[1], buf, p[2]);
        t32_mfree(buf);
    }
    return r;
}

static u32 __stdcall mmioOpenW_w(u16 *name, u32 *info, u32 flags)
{
    char b[128];
    u32 h;
    wtoa(b, name, sizeof b);
    h = mmioOpenA(name ? b : 0, info, flags);
    if (name && (flags & 0x300u))       /* MMIO_PARSE, MMIO_GETTEMP: the name back */
        atow(name, b, 128);
    return h;
}

static u32 __stdcall mmioRenameW_w(const u16 *a1, const u16 *a2, const u32 *info, u32 flags)
{
    char b1[128], b2[128];
    wtoa(b1, a1, sizeof b1);
    wtoa(b2, a2, sizeof b2);
    return mmioRenameA(b1, b2, info, flags);
}

static u32 __stdcall mmioStringToFOURCCW_w(const u16 *s, u32 flags)
{
    char b[8];
    t32_zero(b, sizeof b);
    wtoa(b, s, sizeof b);
    return mmioStringToFOURCCA(b, flags);
}

static u32 __stdcall mmioInstallIOProcW_w(u32 fcc, u32 proc, u32 flags)
{
    return mmioInstallIOProcA(fcc, proc, flags);
}

u32 __stdcall winmm_entry(u32 hi, u32 reason, u32 res)
{
    (void)hi, (void)res;
    if (reason == 1)
        return t32_init();
    return 1;
}

/* The wide-character functions: Win32s 1.30c's fail whatever their
   arguments (W32X on 3.1: mciSendStringW MCIERR_UNSUPPORTED_FUNCTION,
   mmioOpenW 0, mmioRenameW 1, the capabilities and error texts
   MMSYSERR_NOTSUPPORTED, the rest 0; the values the null-argument sweep
   gave for the others); w16's convert to the ANSI ones, an enhancement:
   [w16] Win32sWideWinMM=0 in SYSTEM.INI gives Win32s's failures */
static int wide_mm(void)
{
    static int v = -1;
    if (v < 0)
        v = GetPrivateProfileIntA("w16", "Win32sWideWinMM", 1, "SYSTEM.INI") != 0;
    return v;
}

u32 __stdcall PlaySoundW(const u16 *s, u32 hmod, u32 flags)
{
    if (!wide_mm())
        return 0x0u;
    return PlaySoundW_w(s, hmod, flags);
}

u32 __stdcall auxGetDevCapsW(u32 id, u8 *c, u32 cb)
{
    if (!wide_mm())
        return 0x8u;
    return auxGetDevCapsW_w(id, c, cb);
}

u32 __stdcall joyGetDevCapsW(u32 id, u8 *c, u32 cb)
{
    if (!wide_mm())
        return 0x8u;
    return joyGetDevCapsW_w(id, c, cb);
}

u32 __stdcall mciGetDeviceIDFromElementIDW(u32 e, const u16 *s)
{
    if (!wide_mm())
        return 0x0u;
    return mciGetDeviceIDFromElementIDW_w(e, s);
}

u32 __stdcall mciGetDeviceIDW(const u16 *s)
{
    if (!wide_mm())
        return 0x0u;
    return mciGetDeviceIDW_w(s);
}

u32 __stdcall mciGetErrorStringW(u32 e, u16 *b, u32 n)
{
    if (!wide_mm())
        return 0x0u;
    return mciGetErrorStringW_w(e, b, n);
}

u32 __stdcall mciSendCommandW(u32 dev, u32 msg, u32 flags, u32 *p)
{
    if (!wide_mm())
        return 0x112u;
    return mciSendCommandW_w(dev, msg, flags, p);
}

u32 __stdcall mciSendStringW(const u16 *cmd, u16 *ret, u32 n, u32 hwnd)
{
    if (!wide_mm())
        return 0x112u;
    return mciSendStringW_w(cmd, ret, n, hwnd);
}

u32 __stdcall midiInGetDevCapsW(u32 id, u8 *c, u32 cb)
{
    if (!wide_mm())
        return 0x8u;
    return midiInGetDevCapsW_w(id, c, cb);
}

u32 __stdcall midiInGetErrorTextW(u32 e, u16 *b, u32 n)
{
    if (!wide_mm())
        return 0x8u;
    return midiInGetErrorTextW_w(e, b, n);
}

u32 __stdcall midiOutGetDevCapsW(u32 id, u8 *c, u32 cb)
{
    if (!wide_mm())
        return 0x8u;
    return midiOutGetDevCapsW_w(id, c, cb);
}

u32 __stdcall midiOutGetErrorTextW(u32 e, u16 *b, u32 n)
{
    if (!wide_mm())
        return 0x8u;
    return midiOutGetErrorTextW_w(e, b, n);
}

u32 __stdcall mmioInstallIOProcW(u32 fcc, u32 proc, u32 flags)
{
    if (!wide_mm())
        return 0x0u;
    return mmioInstallIOProcW_w(fcc, proc, flags);
}

u32 __stdcall mmioOpenW(u16 *name, u32 *info, u32 flags)
{
    if (!wide_mm())
        return 0x0u;
    return mmioOpenW_w(name, info, flags);
}

u32 __stdcall mmioRenameW(const u16 *a1, const u16 *a2, const u32 *info, u32 flags)
{
    if (!wide_mm())
        return 0x1u;
    return mmioRenameW_w(a1, a2, info, flags);
}

u32 __stdcall mmioStringToFOURCCW(const u16 *s, u32 flags)
{
    if (!wide_mm())
        return 0x0u;
    return mmioStringToFOURCCW_w(s, flags);
}

u32 __stdcall sndPlaySoundW(const u16 *s, u32 flags)
{
    if (!wide_mm())
        return 0x0u;
    return sndPlaySoundW_w(s, flags);
}

u32 __stdcall waveInGetDevCapsW(u32 id, u8 *c, u32 cb)
{
    if (!wide_mm())
        return 0x8u;
    return waveInGetDevCapsW_w(id, c, cb);
}

u32 __stdcall waveInGetErrorTextW(u32 e, u16 *b, u32 n)
{
    if (!wide_mm())
        return 0x8u;
    return waveInGetErrorTextW_w(e, b, n);
}

u32 __stdcall waveOutGetDevCapsW(u32 id, u8 *c, u32 cb)
{
    if (!wide_mm())
        return 0x8u;
    return waveOutGetDevCapsW_w(id, c, cb);
}

u32 __stdcall waveOutGetErrorTextW(u32 e, u16 *b, u32 n)
{
    if (!wide_mm())
        return 0x8u;
    return waveOutGetErrorTextW_w(e, b, n);
}
