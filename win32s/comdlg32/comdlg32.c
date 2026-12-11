/*
 * comdlg32.c - w16's COMDLG32.DLL for its own Win32s: Windows 3.1's
 * COMMDLG.DLL, its structures converted (OPENFILENAME, CHOOSECOLOR,
 * CHOOSEFONT and its LOGFONT, PRINTDLG and its DEVMODE and DEVNAMES
 * blocks, FINDREPLACE), a custom template made 16-bit (USER32's
 * W32sTemplate16), a hook a 16-bit procedure through USER32 (its messages
 * converted there; WM_INITDIALOG's lParam made the program's structure
 * here). The Find and Replace dialogs are modeless: their 16-bit
 * FINDREPLACE stays until the dialog ends, and the message they send
 * the owner (FINDMSGSTRING) gets the program's structure, brought up to
 * date (USER32's W32sMapMessage). PageSetupDlg, which 3.1 has not, is
 * the Print Setup dialog with the page's size and default margins.
 */
#include "thunk32.h"

u32 __stdcall GetModuleHandleA(const char *);
void *__stdcall GetProcAddress(u32, const char *);
u32 __stdcall GlobalAlloc(u32, u32);
void *__stdcall GlobalLock(u32);
u32 __stdcall GlobalUnlock(u32);
u32 __stdcall GlobalSize(u32);
u32 __stdcall GlobalFree(u32);
u32 __stdcall GlobalReAlloc(u32, u32, u32);
u32 __stdcall RegisterWindowMessageA(const char *);
u32 __stdcall GetDeviceCaps(u32, u32);
u32 __stdcall DeleteDC(u32);

typedef u32 (__stdcall *F1)(u32);
u32 __stdcall PrintDlgA(void *);       /* (PrintDlgA__ below, local57) */
typedef u32 (__stdcall *F2)(u32, u32);
typedef u32 (__stdcall *F3)(u32, u32, u32);
typedef u32 (__stdcall *HOOK)(u32, u32, u32, u32);

static F1 proc_to16;
static F2 map_message;
static F3 template16;

static int init(void)
{
    u32 u;
    if (proc_to16)
        return 1;
    u = GetModuleHandleA("USER32");
    if (!u)
        return 0;
    proc_to16 = (F1)GetProcAddress(u, "W32sProcTo16");
    map_message = (F2)GetProcAddress(u, "W32sMapMessage");
    template16 = (F3)GetProcAddress(u, "W32sTemplate16");
    return proc_to16 && map_message && template16 && t32_init();
}

static u32 cd(const char *name, u32 *cache)
{
    return t32_procc("COMMDLG", name, cache);
}

/* ---- 16-bit global blocks ---- */

static u32 kern(const char *name, u32 *cache)
{
    return t32_procc("KERNEL", name, cache);
}

static u32 g16_from(const void *p, u32 n)
{
    static u32 ga, gl, gu;
    T16ARGS a;
    u32 h, p16;
    a.n = 0;
    t32_w(&a, 0x42);
    t32_d(&a, n ? n : 1);
    h = t32_call(kern("GLOBALALLOC", &ga), &a) & 0xFFFFu;
    if (!h)
        return 0;
    a.n = 0;
    t32_w(&a, h);
    p16 = t32_call(kern("GLOBALLOCK", &gl), &a);
    if (p16 && p)
        t32_copy((void *)t32_flat(p16), p, n);
    a.n = 0;
    t32_w(&a, h);
    t32_call(kern("GLOBALUNLOCK", &gu), &a);
    return h;
}

static void g16_free(u32 h)
{
    static u32 gf;
    T16ARGS a;
    if (!h)
        return;
    a.n = 0;
    t32_w(&a, h);
    t32_call(kern("GLOBALFREE", &gf), &a);
}

/* a 16-bit block's contents as a Win32 GlobalAlloc block (old reused) */
static u32 g32_from16(u32 h16, u32 old)
{
    static u32 gl, gu, gs;
    T16ARGS a;
    u32 n, p16, h;
    void *d;
    if (!h16)
        return 0;
    a.n = 0;
    t32_w(&a, h16);
    n = t32_call(kern("GLOBALSIZE", &gs), &a);
    a.n = 0;
    t32_w(&a, h16);
    p16 = t32_call(kern("GLOBALLOCK", &gl), &a);
    if (!p16)
        return old;
    h = old && GlobalSize(old) >= n ? old : (old ? GlobalReAlloc(old, n, 2) : GlobalAlloc(0x42, n));
    if (!h)
        h = GlobalAlloc(0x42, n);
    d = h ? GlobalLock(h) : 0;
    if (d) {
        t32_copy(d, (const void *)t32_flat(p16), n);
        GlobalUnlock(h);
    }
    a.n = 0;
    t32_w(&a, h16);
    t32_call(kern("GLOBALUNLOCK", &gu), &a);
    return h;
}

static u32 g16_from32(u32 h32)
{
    void *p;
    u32 h;
    if (!h32 || !(p = GlobalLock(h32)))
        return 0;
    h = g16_from(p, GlobalSize(h32));
    GlobalUnlock(h32);
    return h;
}

/* ---- hooks and templates ---- */

/* the dialog being run: its hook and structures (modal ones nest) */
typedef struct { u32 hook, s32, p16; } HCTX;
static HCTX hstack[8];
static int hdepth;

static u32 __stdcall hook_in(u32 hwnd, u32 msg, u32 wp, u32 lp)
{
    HCTX *c = hdepth ? &hstack[hdepth - 1] : 0;
    if (!c)
        return 0;
    if (msg == 0x110 || (msg >= 0xC000u && lp == c->p16))  /* WM_INITDIALOG, FILEOKSTRING ... */
        lp = c->s32;
    return ((HOOK)c->hook)(hwnd, msg, wp, lp);
}

/* the 16-bit hook (0: none), and the template: a module's (made 16-bit
   and given as a handle: *flags gets ENABLETEMPLATEHANDLE), or one in
   memory (the same) */
static u32 setup(u32 flags_hook, u32 flags_tmpl, u32 flags_handle, u32 *flags, u32 hook,
                 u32 hinst, u32 tmpl, u32 *hinst16, u32 *tmpl16, u32 *g)
{
    u32 h16 = 0;
    *g = 0;
    *hinst16 = 0;
    *tmpl16 = 0;
    if (*flags & flags_handle) {
        u32 *p = (u32 *)GlobalLock(hinst);
        *g = p ? template16(0, (u32)p, 1) : 0;
        if (p)
            GlobalUnlock(hinst);
        *hinst16 = *g;
    } else if (*flags & flags_tmpl) {
        *g = template16(hinst, tmpl, 0);
        if (*g) {
            *flags = (*flags & ~flags_tmpl) | flags_handle;
            *hinst16 = *g;
        }
    }
    if ((*flags & flags_hook) && hook)
        h16 = proc_to16((u32)hook_in);
    return h16;
}

static void push_hook(u32 hook, u32 s32, u32 p16)
{
    if (hdepth < 8) {
        hstack[hdepth].hook = hook;
        hstack[hdepth].s32 = s32;
        hstack[hdepth].p16 = p16;
    }
    hdepth++;
}

static void pop_hook(void)
{
    if (hdepth)
        hdepth--;
}

/* a double-NUL list's bytes */
static u32 list_len(const char *s)
{
    u32 n = 0;
    if (!s)
        return 0;
    while (s[n] || s[n + 1])
        n++;
    return n + 2;
}

/* ---- GetOpenFileName, GetSaveFileName ---- */

#pragma pack(push, 1)
typedef struct {
    u32 lStructSize;
    u16 hwndOwner, hInstance;
    u32 lpstrFilter, lpstrCustomFilter, nMaxCustFilter, nFilterIndex, lpstrFile, nMaxFile,
        lpstrFileTitle, nMaxFileTitle, lpstrInitialDir, lpstrTitle, Flags;
    u16 nFileOffset, nFileExtension;
    u32 lpstrDefExt, lCustData, lpfnHook, lpTemplateName;
} OFN16;
typedef struct {
    u32 lStructSize, hwndOwner, hInstance, lpstrFilter, lpstrCustomFilter, nMaxCustFilter,
        nFilterIndex, lpstrFile, nMaxFile, lpstrFileTitle, nMaxFileTitle, lpstrInitialDir,
        lpstrTitle, Flags;
    u16 nFileOffset, nFileExtension;
    u32 lpstrDefExt, lCustData, lpfnHook, lpTemplateName;
} OFN32;
#pragma pack(pop)

static u32 file_dlg(const char *name, u32 *cache, OFN32 *o)
{
    OFN16 f;
    T16ARGS a;
    u32 p, r, g, flags, hi16, t16;
    if (!o || !init())
        return 0;
    /* (a wrong lStructSize goes to COMMDLG as 0: its CDERR_STRUCTSIZE, which
       CommDlgExtendedError then gives) */
    t32_zero(&f, sizeof f);
    flags = o->Flags;
    f.lpfnHook = setup(0x20, 0x40, 0x80, &flags, o->lpfnHook, o->hInstance, o->lpTemplateName,
                       &hi16, &t16, &g);
    f.lStructSize = o->lStructSize == sizeof(OFN32) ? sizeof f : 0;
    f.hwndOwner = (u16)o->hwndOwner;
    f.hInstance = (u16)hi16;
    f.lpstrFilter = o->lpstrFilter ? t32_ptr((const void *)o->lpstrFilter, list_len((const char *)o->lpstrFilter)) : 0;
    f.lpstrCustomFilter = o->lpstrCustomFilter ? t32_ptr((const void *)o->lpstrCustomFilter, o->nMaxCustFilter) : 0;
    f.nMaxCustFilter = o->nMaxCustFilter;
    f.nFilterIndex = o->nFilterIndex;
    f.lpstrFile = o->lpstrFile ? t32_ptr((const void *)o->lpstrFile, o->nMaxFile) : 0;
    f.nMaxFile = o->nMaxFile;
    f.lpstrFileTitle = o->lpstrFileTitle ? t32_ptr((const void *)o->lpstrFileTitle, o->nMaxFileTitle) : 0;
    f.nMaxFileTitle = o->nMaxFileTitle;
    f.lpstrInitialDir = t32_str((const char *)o->lpstrInitialDir);
    f.lpstrTitle = t32_str((const char *)o->lpstrTitle);
    f.Flags = flags;
    f.lpstrDefExt = t32_str((const char *)o->lpstrDefExt);
    f.lCustData = o->lCustData;
    p = t32_ptr(&f, sizeof f);
    push_hook(o->lpfnHook, (u32)o, p);
    a.n = 0;
    t32_d(&a, p);
    r = t32_call(cd(name, cache), &a) & 0xFFFFu;
    pop_hook();
    o->nFilterIndex = f.nFilterIndex;
    o->Flags = (f.Flags & ~0xC0u) | (o->Flags & 0xC0u);
    o->nFileOffset = f.nFileOffset;
    o->nFileExtension = f.nFileExtension;
    t32_free(p);
    t32_free(f.lpstrFilter);
    t32_free(f.lpstrCustomFilter);
    t32_free(f.lpstrFile);
    t32_free(f.lpstrFileTitle);
    t32_unstr(f.lpstrInitialDir, (const char *)o->lpstrInitialDir);
    t32_unstr(f.lpstrTitle, (const char *)o->lpstrTitle);
    t32_unstr(f.lpstrDefExt, (const char *)o->lpstrDefExt);
    g16_free(g);
    return r;
}

u32 __stdcall GetOpenFileNameA__(OFN32 *o)
{
    static u32 f;
    return file_dlg("GETOPENFILENAME", &f, o);
}

u32 __stdcall GetSaveFileNameA__(OFN32 *o)
{
    static u32 f;
    return file_dlg("GETSAVEFILENAME", &f, o);
}

u32 __stdcall GetFileTitleA__(const char *file, char *buf, u32 n)
{
    static u32 f;
    T16ARGS a;
    u32 pf = t32_str(file), pb = buf ? t32_ptr(buf, n) : 0, r;
    a.n = 0;
    t32_d(&a, pf);
    t32_d(&a, pb);
    t32_w(&a, n > 0xFFFFu ? 0xFFFFu : n);
    r = (u32)(s32)(s16)t32_call(cd("GETFILETITLE", &f), &a);
    t32_unstr(pf, file);
    t32_free(pb);
    return (s32)r < 0 ? 0 : r;          /* (a bad name: 0, 3.1's Win32s) */
}

u32 __stdcall CommDlgExtendedError__(void)
{
    static u32 f;
    T16ARGS a;
    a.n = 0;
    return t32_call(cd("COMMDLGEXTENDEDERROR", &f), &a);
}

/* ---- ChooseColor ---- */

#pragma pack(push, 1)
typedef struct {
    u32 lStructSize;
    u16 hwndOwner, hInstance;
    u32 rgbResult, lpCustColors, Flags, lCustData, lpfnHook, lpTemplateName;
} CC16;
#pragma pack(pop)
typedef struct {
    u32 lStructSize, hwndOwner, hInstance, rgbResult, lpCustColors, Flags, lCustData, lpfnHook,
        lpTemplateName;
} CC32;

u32 __stdcall ChooseColorA__(CC32 *c)
{
    static u32 fn;
    CC16 f;
    T16ARGS a;
    u32 p, r, g, flags, hi16, t16;
    if (!c || !init())
        return 0;
    t32_zero(&f, sizeof f);
    flags = c->Flags;
    f.lpfnHook = setup(0x10, 0x20, 0x40, &flags, c->lpfnHook, c->hInstance, c->lpTemplateName,
                       &hi16, &t16, &g);
    f.lStructSize = c->lStructSize == sizeof(CC32) ? sizeof f : 0;
    f.hwndOwner = (u16)c->hwndOwner;
    f.hInstance = (u16)hi16;
    f.rgbResult = c->rgbResult;
    f.lpCustColors = c->lpCustColors ? t32_ptr((const void *)c->lpCustColors, 64) : 0;
    f.Flags = flags;
    f.lCustData = c->lCustData;
    p = t32_ptr(&f, sizeof f);
    push_hook(c->lpfnHook, (u32)c, p);
    a.n = 0;
    t32_d(&a, p);
    r = t32_call(cd("CHOOSECOLOR", &fn), &a) & 0xFFFFu;
    pop_hook();
    c->rgbResult = f.rgbResult;
    c->Flags = (f.Flags & ~0x60u) | (c->Flags & 0x60u);
    t32_free(p);
    t32_free(f.lpCustColors);
    g16_free(g);
    return r;
}

/* ---- ChooseFont ---- */

#pragma pack(push, 1)
typedef struct {
    s16 h, w, esc, orient, weight;
    u8 rest[8 + 32];
} LF16;
typedef struct {
    u32 lStructSize;
    u16 hwndOwner, hDC;
    u32 lpLogFont;
    s16 iPointSize;
    u32 Flags, rgbColors, lCustData, lpfnHook, lpTemplateName;
    u16 hInstance;
    u32 lpszStyle;
    u16 nFontType;
    s16 nSizeMin, nSizeMax;
} CF16;
#pragma pack(pop)
typedef struct { s32 h, w, esc, orient, weight; u8 rest[8 + 32]; } LF32;
typedef struct {
    u32 lStructSize, hwndOwner, hDC, lpLogFont;
    s32 iPointSize;
    u32 Flags, rgbColors, lCustData, lpfnHook, lpTemplateName, hInstance, lpszStyle;
    u16 nFontType, pad;
    s32 nSizeMin, nSizeMax;
} CF32;

u32 __stdcall ChooseFontA__(CF32 *c)
{
    static u32 fn;
    CF16 f;
    LF16 l16;
    LF32 *l32;
    T16ARGS a;
    u32 p, pl = 0, r, g, flags, hi16, t16;
    if (!c || !init())
        return 0;
    t32_zero(&f, sizeof f);
    flags = c->Flags;
    f.lpfnHook = setup(0x8, 0x10, 0x20, &flags, c->lpfnHook, c->hInstance, c->lpTemplateName,
                       &hi16, &t16, &g);
    f.lStructSize = c->lStructSize == sizeof(CF32) ? sizeof f : 0;
    f.hwndOwner = (u16)c->hwndOwner;
    f.hDC = (u16)c->hDC;
    l32 = (LF32 *)c->lpLogFont;
    if (l32) {
        l16.h = (s16)l32->h; l16.w = (s16)l32->w; l16.esc = (s16)l32->esc;
        l16.orient = (s16)l32->orient; l16.weight = (s16)l32->weight;
        t32_copy(l16.rest, l32->rest, sizeof l16.rest);
        f.lpLogFont = pl = t32_ptr(&l16, sizeof l16);
    }
    f.iPointSize = (s16)c->iPointSize;
    f.Flags = flags;
    f.rgbColors = c->rgbColors;
    f.lCustData = c->lCustData;
    f.hInstance = (u16)hi16;
    f.lpszStyle = c->lpszStyle ? t32_ptr((const void *)c->lpszStyle, 32) : 0;
    f.nFontType = c->nFontType;
    f.nSizeMin = (s16)c->nSizeMin;
    f.nSizeMax = (s16)c->nSizeMax;
    p = t32_ptr(&f, sizeof f);
    push_hook(c->lpfnHook, (u32)c, p);
    a.n = 0;
    t32_d(&a, p);
    r = t32_call(cd("CHOOSEFONT", &fn), &a) & 0xFFFFu;
    pop_hook();
    if (l32) {
        l32->h = l16.h; l32->w = l16.w; l32->esc = l16.esc;
        l32->orient = l16.orient; l32->weight = l16.weight;
        t32_copy(l32->rest, l16.rest, sizeof l16.rest);
    }
    c->iPointSize = f.iPointSize;
    c->rgbColors = f.rgbColors;
    c->nFontType = f.nFontType;
    c->Flags = (f.Flags & ~0x30u) | (c->Flags & 0x30u);
    t32_free(p);
    t32_free(pl);
    t32_free(f.lpszStyle);
    g16_free(g);
    return r;
}

/* ---- PrintDlg ---- */

#pragma pack(push, 1)
typedef struct {
    u32 lStructSize;
    u16 hwndOwner, hDevMode, hDevNames, hDC;
    u32 Flags;
    u16 nFromPage, nToPage, nMinPage, nMaxPage, nCopies, hInstance;
    u32 lCustData, lpfnPrintHook, lpfnSetupHook, lpPrintTemplateName, lpSetupTemplateName;
    u16 hPrintTemplate, hSetupTemplate;
} PD16;
typedef struct {
    u32 lStructSize, hwndOwner, hDevMode, hDevNames, hDC, Flags;
    u16 nFromPage, nToPage, nMinPage, nMaxPage, nCopies;
    u32 hInstance, lCustData, lpfnPrintHook, lpfnSetupHook, lpPrintTemplateName,
        lpSetupTemplateName, hPrintTemplate, hSetupTemplate;
} PD32;
#pragma pack(pop)

/* the print hook and the setup hook share the context: the one whose
   dialog is up is the print one unless PD_PRINTSETUP */
u32 __stdcall PrintDlgA__(PD32 *d)
{
    static u32 fn;
    PD16 f;
    T16ARGS a;
    u32 p, r, gp = 0, gs = 0, flags, hi;
    if (!d || !init())
        return 0;
    t32_zero(&f, sizeof f);
    flags = d->Flags;
    f.lStructSize = d->lStructSize == sizeof(PD32) ? sizeof f : 0;
    f.hwndOwner = (u16)d->hwndOwner;
    f.hDevMode = (u16)g16_from32(d->hDevMode);
    f.hDevNames = (u16)g16_from32(d->hDevNames);
    f.nFromPage = d->nFromPage; f.nToPage = d->nToPage; f.nMinPage = d->nMinPage;
    f.nMaxPage = d->nMaxPage; f.nCopies = d->nCopies;
    f.lCustData = d->lCustData;
    /* templates: PD_ENABLEPRINTTEMPLATE 4000h (handle 10000h), PD_ENABLESETUPTEMPLATE
       8000h (handle 20000h) */
    if (flags & 0x10000u) {
        void *t = GlobalLock(d->hPrintTemplate);
        gp = t ? template16(0, (u32)t, 1) : 0;
        if (t) GlobalUnlock(d->hPrintTemplate);
    } else if (flags & 0x4000u) {
        gp = template16(d->hInstance, d->lpPrintTemplateName, 0);
        if (gp) flags = (flags & ~0x4000u) | 0x10000u;
    }
    if (flags & 0x20000u) {
        void *t = GlobalLock(d->hSetupTemplate);
        gs = t ? template16(0, (u32)t, 1) : 0;
        if (t) GlobalUnlock(d->hSetupTemplate);
    } else if (flags & 0x8000u) {
        gs = template16(d->hInstance, d->lpSetupTemplateName, 0);
        if (gs) flags = (flags & ~0x8000u) | 0x20000u;
    }
    f.hPrintTemplate = (u16)gp;
    f.hSetupTemplate = (u16)gs;
    hi = (flags & 0x40u) ? d->lpfnSetupHook : d->lpfnPrintHook;
    if ((flags & 0x1000u) && d->lpfnPrintHook)         /* PD_ENABLEPRINTHOOK */
        f.lpfnPrintHook = proc_to16((u32)hook_in);
    if ((flags & 0x2000u) && d->lpfnSetupHook)         /* PD_ENABLESETUPHOOK */
        f.lpfnSetupHook = proc_to16((u32)hook_in);
    f.Flags = flags;
    p = t32_ptr(&f, sizeof f);
    push_hook(hi, (u32)d, p);
    a.n = 0;
    t32_d(&a, p);
    r = t32_call(cd("PRINTDLG", &fn), &a) & 0xFFFFu;
    pop_hook();
    d->hDevMode = g32_from16(f.hDevMode, d->hDevMode);
    d->hDevNames = g32_from16(f.hDevNames, d->hDevNames);
    d->hDC = f.hDC;
    d->Flags = (f.Flags & ~0x3C000u) | (d->Flags & 0x3C000u);
    d->nFromPage = f.nFromPage; d->nToPage = f.nToPage; d->nCopies = f.nCopies;
    g16_free(f.hDevMode);
    g16_free(f.hDevNames);
    g16_free(gp);
    g16_free(gs);
    t32_free(p);
    return r;
}

/* PAGESETUPDLG: lStructSize, hwndOwner, hDevMode, hDevNames, Flags,
   ptPaperSize, rtMinMargin, rtMargin, hInstance, lCustData, hooks,
   template, hTemplate (84 bytes). 3.1 has no Page Setup dialog: its
   Print Setup one, then the paper's size and the default margins (one
   inch, thousandths of an inch; UNVERIFIED Win32s's own) */
u32 __stdcall PageSetupDlgA(u32 *ps)
{
    PD32 d;
    u32 r;
    if (!ps || ps[0] != 84)
        return 0;                       /* (no last error: 3.1's Win32s) */
    t32_zero(&d, sizeof d);
    d.lStructSize = sizeof d;
    d.hwndOwner = ps[1];
    d.hDevMode = ps[2];
    d.hDevNames = ps[3];
    d.Flags = 0x40u | 0x100u;           /* PD_PRINTSETUP | PD_RETURNDC */
    if (ps[4] & 0x80000u)               /* PSD_RETURNDEFAULT */
        d.Flags |= 0x400u;              /* PD_RETURNDEFAULT */
    r = PrintDlgA(&d);
    if (!r)
        return 0;
    ps[2] = d.hDevMode;
    ps[3] = d.hDevNames;
    if (d.hDC) {
        u32 w = GetDeviceCaps(d.hDC, 4), h = GetDeviceCaps(d.hDC, 6);   /* HORZSIZE, VERTSIZE: mm */
        ps[5] = w * 1000u * 10u / 254u;
        ps[6] = h * 1000u * 10u / 254u;
        DeleteDC(d.hDC);
    }
    if (!(ps[4] & 2))                   /* PSD_MARGINS: the program's own */
        ps[11] = ps[12] = ps[13] = ps[14] = 1000;
    return 1;
}

/* ---- FindText, ReplaceText ---- */

#pragma pack(push, 1)
typedef struct {
    u32 lStructSize;
    u16 hwndOwner, hInstance;
    u32 Flags, lpstrFindWhat, lpstrReplaceWith;
    u16 wFindWhatLen, wReplaceWithLen;
    u32 lCustData, lpfnHook, lpTemplateName;
} FR16;
typedef struct {
    u32 lStructSize, hwndOwner, hInstance, Flags, lpstrFindWhat, lpstrReplaceWith;
    u16 wFindWhatLen, wReplaceWithLen;
    u32 lCustData, lpfnHook, lpTemplateName;
} FR32;
#pragma pack(pop)

/* each dialog up: its program's structure and its own, in a 16-bit
   block that lives until the dialog ends */
typedef struct { FR32 *fr; u32 h16, p16, sf, sr, g, hook, hwnd; } FRCTX;
static FRCTX frs[8];
static u32 findmsg;

static FRCTX *fr_of16(u32 p16)
{
    u32 i;
    for (i = 0; i < 8; i++)
        if (frs[i].fr && frs[i].p16 == p16)
            return &frs[i];
    return 0;
}

/* FINDMSGSTRING's lParam: the program's structure, its flags brought up
   to date; on FR_DIALOGTERM the 16-bit one goes */
static u32 __stdcall fr_map(u32 lp, u32 to32)
{
    FRCTX *c;
    u32 i;
    if (!to32) {
        for (i = 0; i < 8; i++)
            if (frs[i].fr && (u32)frs[i].fr == lp)
                return frs[i].p16;
        return lp;
    }
    c = fr_of16(lp);
    if (!c)
        return lp;
    {
        const FR16 *f = (const FR16 *)t32_flat(c->p16);
        FR32 *fr = c->fr;
        fr->Flags = f->Flags;
        if (f->Flags & 0x40u) {         /* FR_DIALOGTERM: the dialog is gone */
            u32 r = (u32)fr;
            t32_free(c->sf);
            t32_free(c->sr);
            g16_free(c->h16);           /* (its pointer GlobalLock's: freed with it) */
            g16_free(c->g);
            c->fr = 0;
            return r;
        }
        return (u32)fr;
    }
}

static u32 __stdcall fr_hook_in(u32 hwnd, u32 msg, u32 wp, u32 lp)
{
    u32 i;
    FRCTX *c = 0;
    if (msg == 0x110) {                 /* WM_INITDIALOG: lParam the 16-bit structure */
        c = fr_of16(lp);
        if (c) {
            c->hwnd = hwnd;
            lp = (u32)c->fr;
        }
    } else {
        for (i = 0; i < 8; i++)
            if (frs[i].fr && frs[i].hwnd == hwnd)
                c = &frs[i];
    }
    if (!c)
        return 0;
    return ((HOOK)c->hook)(hwnd, msg, wp, lp);
}

static u32 find_dlg(const char *name, u32 *cache, FR32 *fr)
{
    static u32 gl;
    FRCTX *c = 0;
    FR16 f;
    T16ARGS a;
    u32 i, r, flags, hi16, t16, g;
    if (!fr || !init())
        return 0;
    for (i = 0; i < 8; i++)
        if (!frs[i].fr) {
            c = &frs[i];
            break;
        }
    if (!c)
        return 0;
    if (!findmsg) {
        findmsg = RegisterWindowMessageA("commdlg_FindReplace");
        map_message(findmsg, (u32)fr_map);
    }
    t32_zero(&f, sizeof f);
    flags = fr->Flags;
    setup(0x100, 0x200, 0x400, &flags, 0, fr->hInstance, fr->lpTemplateName, &hi16, &t16, &g);
    f.lStructSize = fr->lStructSize == sizeof(FR32) ? sizeof f : 0;
    f.hwndOwner = (u16)fr->hwndOwner;
    f.hInstance = (u16)hi16;
    f.Flags = flags;
    f.lpstrFindWhat = c->sf = fr->lpstrFindWhat ? t32_ptr((const void *)fr->lpstrFindWhat, fr->wFindWhatLen) : 0;
    f.lpstrReplaceWith = c->sr = fr->lpstrReplaceWith ? t32_ptr((const void *)fr->lpstrReplaceWith, fr->wReplaceWithLen) : 0;
    f.wFindWhatLen = fr->wFindWhatLen;
    f.wReplaceWithLen = fr->wReplaceWithLen;
    f.lCustData = fr->lCustData;
    c->hook = (flags & 0x100u) ? fr->lpfnHook : 0;
    if (c->hook)
        f.lpfnHook = proc_to16((u32)fr_hook_in);
    /* the 16-bit structure lives on with the dialog */
    c->h16 = g16_from(&f, sizeof f);
    a.n = 0;
    t32_w(&a, c->h16);
    c->p16 = t32_call(kern("GLOBALLOCK", &gl), &a);
    c->fr = fr;
    c->g = g;
    c->hwnd = 0;
    a.n = 0;
    t32_d(&a, c->p16);
    r = t32_call(cd(name, cache), &a) & 0xFFFFu;
    if (!r) {
        t32_free(c->sf);
        t32_free(c->sr);
        g16_free(c->h16);
        g16_free(g);
        c->fr = 0;
    }
    return r;
}

u32 __stdcall FindTextA__(FR32 *fr)
{
    static u32 f;
    return find_dlg("FINDTEXT", &f, fr);
}

u32 __stdcall ReplaceTextA__(FR32 *fr)
{
    static u32 f;
    return find_dlg("REPLACETEXT", &f, fr);
}

u32 __stdcall comdlg32_entry(u32 hi, u32 reason, u32 res)
{
    (void)hi, (void)res;
    if (reason == 1)
        return t32_init();
    return 1;
}
