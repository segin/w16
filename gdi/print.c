/**
 * @file print.c
 * @brief Printing as GDI does it for a printer driver: Escape, the 3.1
 *        printing calls over it (StartDoc ... AbortDoc), a page drawn band
 *        by band, ResetDC, and the environments drivers leave with GDI.
 *
 * Sources: the SDK (Escape and the escapes, StartDoc, ResetDC,
 * GetEnvironment), the DDK's printer driver chapters (Control, RC_BANDING,
 * NEXTBAND, RESETDEVICE), and Windows 3.1 watched from inside a driver:
 * GDP.DRV writes down every call GDI makes to it while GD20 prints
 * (tests/drv/gdp.c, tests/apps/gd20.c, tests/gdi/gd20ref.txt;
 * ARCHITECTURE.md 11.17). "GD20" below marks what is known from there.
 */
#include "gdi.h"

#define NEWFRAME 1
#define ABORTDOC 2
#define NEXTBAND 3
#define QUERYESCSUPPORT 8
#define SETABORTPROC 9
#define STARTDOC 10
#define ENDDOC 11
#define POSTSCRIPT_DATA 37
#define RESETDEVICE 128

#define SP_ERROR (-1)


BOOL GDIAPI PlayMetaFile(HDC, HANDLE);
BOOL GDIAPI DeleteMetaFile(HANDLE);
HDC GDIAPI CreateMetaFile(LPCSTR);
HANDLE GDIAPI CloseMetaFile(HDC);

/**
 * @brief The driver's Control for a DC.
 * @param hdc the DC (not a memory DC: 3.1 calls no driver for one, GD8)
 * @param fn  the escape
 * @param in  its input
 * @param out its output
 * @return the driver's answer, 0 without one
 */
static int control(HDC hdc, int fn, LPVOID in, LPVOID out)
{
    LPDC dc = dc_get(hdc);
    if (!dc || !dc->dev->fn[DRV_CONTROL] || (dc->flags & DCF_MEMORY))
        return 0;
    return (int)((DRVCONTROL)dc->dev->fn[DRV_CONTROL])(dc->lpPDevice, fn, in, out);
}

/**
 * @brief Calls a DC's abort procedure (SETABORTPROC), if it has one.
 * @param hdc the printer DC
 * @param err the code it gets: 0, or an SP_ error
 * @return its answer: FALSE to end the job; TRUE without one
 */
BOOL dc_abort(HDC hdc, int err)
{
    LPDC dc = dc_get(hdc);
    FARPROC f = dc ? dc->lpfnPrint : 0;
    WORD w[2];
    if (!f)
        return TRUE;
    w[0] = (WORD)hdc;
    w[1] = err;
    return (BOOL)call_program(f, 2, w);
}

/** @brief The same with no error to tell (the spooler, as data goes out). */
BOOL dc_abort_ok(HDC hdc)
{
    return dc_abort(hdc, 0);
}

/* ---- a page in bands ----

   A driver that prints a page band by band (RC_BANDING in dpRaster) cannot
   take a program's drawing as it comes. GD20 on 3.1: such a DC is an
   object of type 10; until the page ends, drawing on it only goes into a
   metafile. At NEWFRAME GDI asks the driver for one band after another
   (NEXTBAND), plays the metafile with the band as the visible region, the
   abort procedure asked before each, and sends NEWFRAME when the driver has
   no more. A program that asks for the bands itself draws straight to the
   driver, in the band only. */

/**
 * @brief Begins a page's metafile, the DC's state now kept for its bands.
 * @param hdc a DC of a driver with RC_BANDING
 */
void band_begin(HDC hdc)
{
    LPDC dc = dc_get(hdc);
    XP st;
    HDC mf;
    if (!dc || !(dc->flags & DCF_BANDING) || dc->hMetaFile)
        return;
    st = dc_snapshot(hdc);
    mf = st ? CreateMetaFile(0) : 0;
    dc = dc_get(hdc);
    if (dc->xPage)
        dc_snapshot_free(dc->xPage);
    dc->xPage = st;
    dc->hMetaFile = mf;                 /* (0, no memory: drawing goes to the driver) */
}

/**
 * @brief Ends a page's metafile without playing it.
 * @param hdc the DC
 */
void band_drop(HDC hdc)
{
    LPDC dc = dc_get(hdc);
    HANDLE mf;
    if (!dc)
        return;
    mf = dc->hMetaFile;
    dc->hMetaFile = 0;
    if (mf && (mf = CloseMetaFile(mf)) != 0)
        DeleteMetaFile(mf);
    dc = dc_get(hdc);
    if (dc->xPage)
        dc_snapshot_free(dc->xPage);
    dc->xPage = 0;
}

/**
 * @brief The DC's visible region becomes a band, or the whole page.
 * @param hdc the DC
 * @param r   the band in device coordinates, or 0
 */
static void band_visible(HDC hdc, const RECT *r)
{
    LPDC dc = dc_get(hdc);
    if (r)
        rgn_set_rect(dc->hVisRgn, r->left, r->top, r->right, r->bottom);
    else
        rgn_set_rect(dc->hVisRgn, 0, 0, dc->dev->info.dpHorzRes, dc->dev->info.dpVertRes);
    dc_rao_invalidate(dc);
}

/** @brief No band left (the driver's rectangle all zeros). */
static BOOL band_none(const RECT __far *r)
{
    return !(r->left | r->top | r->right | r->bottom);
}

/**
 * @brief Asks the driver for the next band.
 * @param hdc the DC
 * @param at  NEXTBAND's input, or NULL
 * @param rc  receives the band
 * @return the driver's answer
 */
static int band_ask(HDC hdc, LPVOID at, LPVOID rc)
{
    POINT none;
    none.x = none.y = 0;
    return control(hdc, NEXTBAND, at ? at : (LPVOID)&none, rc);
}

/**
 * @brief Plays a page's metafile into each band.
 * @param hdc  a banding DC, its drawing no longer recorded
 * @param mf   the metafile, 0 for none
 * @param page the DC's state at the page's start, 0 to leave it as it is
 * @return the last NEXTBAND's answer, or SP_ERROR when the abort procedure
 *         ended the job
 */
static int band_play(HDC hdc, HANDLE mf, XP page)
{
    for (;;) {
        RECT rc;
        int r;
        mem_set(&rc, 0, sizeof rc);
        r = band_ask(hdc, 0, (LPVOID)&rc);
        if (r <= 0 || band_none(&rc))
            return r;
        if (!dc_abort(hdc, 0)) {
            control(hdc, ABORTDOC, 0, 0);
            return SP_ERROR;
        }
        if (page)
            dc_apply(hdc, page);
        band_visible(hdc, &rc);
        if (mf)
            PlayMetaFile(hdc, mf);
    }
}

/**
 * @brief Prints the page drawn so far: its metafile into each band.
 * @param hdc a banding DC with a metafile
 * @return NEWFRAME's answer, or an SP_ error
 */
static int band_page(HDC hdc)
{
    XP now = dc_snapshot(hdc);
    LPDC dc = dc_get(hdc);
    HANDLE mf = dc->hMetaFile;
    int r;
    dc->hMetaFile = 0;                  /* (what is played goes to the driver) */
    mf = CloseMetaFile(mf);
    r = band_play(hdc, mf, dc_get(hdc)->xPage);
    if (now) {
        dc_apply(hdc, now);
        dc_snapshot_free(now);
    }
    band_visible(hdc, 0);
    if (mf)
        DeleteMetaFile(mf);
    if (r > 0)
        r = control(hdc, NEWFRAME, 0, 0);
    band_begin(hdc);
    return r;
}

/**
 * @brief NEXTBAND from a program that takes the bands itself: it draws
 *        straight to the driver, in the band only.
 * @param hdc a banding DC
 * @param in  NEXTBAND's input, or NULL
 * @param out receives the band
 * @return the driver's answer
 */
static int band_next(HDC hdc, LPCSTR in, void __far *out)
{
    int r;
    band_drop(hdc);
    r = band_ask(hdc, (LPVOID)in, out);
    if (r > 0 && out && !band_none(out)) {
        RECT b = *(RECT __far *)out;
        band_visible(hdc, &b);
    } else {
        band_visible(hdc, 0);
        band_begin(hdc);
    }
    return r;
}

/**
 * @brief Escape: a driver's special calls, some of them GDI's own part.
 *
 * GD20: SETABORTPROC stays with GDI, the driver is told of the DC (a
 * pointer to its handle, for OpenJob) just before STARTDOC; everything else
 * goes to the driver as it is. On a memory DC no driver is called and the
 * answer is 0 (GD8).
 *
 * @param hdc the DC
 * @param fn  the escape's number
 * @param n   the input's length
 * @param in  the input
 * @param out the output
 * @return the escape's answer; SETABORTPROC's 1, or 0 with no procedure
 *         (3.1's is a word of the procedure's address, whose sign a program
 *         may trip over)
 */
int GDIAPI Escape(HDC hdc, int fn, int n, LPCSTR in, void __far *out) /* GDI.38 */
{
    LPDC dc = dc_get(hdc);
    if (mf_dc(hdc))                     /* GD9: any escape, recorded, 1 */
        return mf_escape(hdc, fn, n, in);
    if (!dc || (dc->flags & DCF_MEMORY))
        return 0;
    switch (fn) {
    case SETABORTPROC:
        dc->lpfnPrint = (FARPROC)in;
        return in != 0;
    case STARTDOC: {
        HDC h = hdc;
        control(hdc, SETABORTPROC, (LPVOID)&h, 0);
        break;
    }
    case NEWFRAME:
        if (dc->hMetaFile)
            return band_page(hdc);
        break;
    case NEXTBAND:
        dc->flags |= DCF_MANBAND;
        if (dc->flags & DCF_BANDING)
            return band_next(hdc, in, out);
        break;
    case ENDDOC:
    case ABORTDOC:
        if (dc->flags & DCF_BANDING) {
            band_drop(hdc);
            band_visible(hdc, 0);
            band_begin(hdc);
            dc = dc_get(hdc);
            if (fn == ABORTDOC)         /* (GD20: only here; a plain device's stays) */
                dc->flags &= ~DCF_INPAGE;
        }
        break;
    case POSTSCRIPT_DATA:
        /* UNVERIFIED: a page in bands sends it with each band */
        if (dc->hMetaFile)
            return mf_escape(dc->hMetaFile, fn, n, in);
        break;
    }
    return control(hdc, fn, (LPVOID)in, out);
}

/* ---- the printing calls of 3.1 (SDK) ---- */

/** DOCINFO (SDK). */
typedef struct {
    short cbSize;
    LPCSTR lpszDocName;
    LPCSTR lpszOutput;
} W16DOCINFO;

/** @brief Is it a DC of either kind (else -1 from each call: US50)? */
static BOOL any_dc(HDC hdc)
{
    return dc_get(hdc) || mf_dc(hdc);
}

/**
 * @brief StartDoc: the driver's STARTDOC with the title and, for a driver
 *        made for 3.1 (dpVersion above 300h), the DOCINFO as the output
 *        (GD20: as the program gave them, a NULL title too).
 * @param hdc the DC
 * @param di  the DOCINFO
 * @return the driver's answer: the job, or an SP_ error
 */
int GDIAPI StartDoc(HDC hdc, const W16DOCINFO __far *di)           /* GDI.377 */
{
    LPDC dc = dc_get(hdc);
    LPCSTR name = di ? di->lpszDocName : 0;
    HDC h = hdc;
    if (mf_dc(hdc))
        return Escape(hdc, STARTDOC, name ? lstrlen(name) : 0, name, 0);
    if (!dc)
        return SP_ERROR;
    if (dc->flags & DCF_MEMORY)
        return 0;
    control(hdc, SETABORTPROC, (LPVOID)&h, 0);
    return control(hdc, STARTDOC, (LPVOID)name,
                   dc->dev->info.dpVersion > 0x300 ? (LPVOID)di : (LPVOID)0);
}

/** @brief EndDoc. @return the driver's answer, SP_ERROR for no DC */
int GDIAPI EndDoc(HDC hdc)                                         /* GDI.378 */
{
    return any_dc(hdc) ? Escape(hdc, ENDDOC, 0, 0, 0) : SP_ERROR;
}

/** @brief StartPage: only noted; no driver is asked (GD20). */
int GDIAPI StartPage(HDC hdc)                                      /* GDI.379 */
{
    LPDC dc = dc_get(hdc);
    if (!any_dc(hdc))
        return SP_ERROR;
    if (dc)
        dc->flags = (dc->flags | DCF_INPAGE) & ~DCF_MANBAND;
    return 1;
}

/**
 * @brief EndPage: NEWFRAME, once for each StartPage (GD20: -1 without one);
 *        nothing more for a page whose bands the program took itself.
 * @param hdc the DC
 * @return NEWFRAME's answer
 */
int GDIAPI EndPage(HDC hdc)                                        /* GDI.380 */
{
    LPDC dc = dc_get(hdc);
    WORD f;
    if (mf_dc(hdc))
        return Escape(hdc, NEWFRAME, 0, 0, 0);
    if (!dc || !(dc->flags & DCF_INPAGE))
        return SP_ERROR;
    f = dc->flags;
    dc->flags &= ~(DCF_INPAGE | DCF_MANBAND);
    return f & DCF_MANBAND ? 1 : Escape(hdc, NEWFRAME, 0, 0, 0);
}

/**
 * @brief SetAbortProc. @param f the procedure, or NULL @return 1, 0 for none, SP_ERROR for no DC
 */
int GDIAPI SetAbortProc(HDC hdc, FARPROC f)                        /* GDI.381 */
{
    return any_dc(hdc) ? Escape(hdc, SETABORTPROC, 0, (LPCSTR)f, 0) : SP_ERROR;
}

/** @brief AbortDoc. @return the driver's answer, SP_ERROR for no DC */
int GDIAPI AbortDoc(HDC hdc)                                       /* GDI.382 */
{
    return any_dc(hdc) ? Escape(hdc, ABORTDOC, 0, 0, 0) : SP_ERROR;
}

/**
 * @brief A port's name without its colon (GD20).
 * @param to   receives it
 * @param from the name
 * @param size to's size
 */
static void port_copy(char *to, LPCSTR from, int size)
{
    int i;
    for (i = 0; from[i] && i < size - 1; i++)
        to[i] = from[i];
    if (i && to[i - 1] == ':')
        i--;
    to[i] = 0;
}

/**
 * @brief ResetDC: a printer DC's device enabled again with another DEVMODE,
 *        between pages.
 *
 * GD20: the driver is asked whether it knows RESETDEVICE (0 without it),
 * a second device is enabled, told of the first one, which then goes. The
 * DC keeps its handle and comes out as a new one: its pens, mapping and
 * position are the defaults. Refused within a page and for the screen.
 *
 * @param hdc the DC
 * @param dm  the DEVMODE
 * @return hdc, or 0
 */
HDC GDIAPI ResetDC(HDC hdc, const void __far *dm)                  /* GDI.376 */
{
    LPDC dc = dc_get(hdc);
    int esc = RESETDEVICE;
    NPDEVICE old, d;
    char port[128];
    if (!dc || !(dc->flags & DCF_PRINTER) || (dc->flags & (DCF_INPAGE | DCF_MEMORY)))
        return 0;
    if (control(hdc, QUERYESCSUPPORT, (LPVOID)&esc, 0) <= 0)
        return 0;
    old = dc->dev;
    if (old->xOutput)
        port_copy(port, xptr(old->xOutput), sizeof port);
    d = dev_open_printer(old->name, old->xDevice ? (LPCSTR)xptr(old->xDevice) : 0,
                         old->xOutput ? (LPCSTR)port : 0, (LPVOID)dm,
                         (dc->flags & DCF_IC) != 0, TRUE);
    if (!d)
        return 0;
    ((DRVCONTROL)d->fn[DRV_CONTROL])(d->lpPDevice, RESETDEVICE, old->lpPDevice, 0);
    band_drop(hdc);
    dc_redevice(hdc, d);
    dev_close(old);
    band_begin(hdc);
    return hdc;
}

/* ---- environments: a DEVMODE for each port, kept by GDI ---- */

typedef struct {
    XP next;
    HGLOBAL h;                          /* the block (its size is KERNEL's: GD20) */
    char port[1];                       /* its name without a colon */
} ENVIRON;
static XP environs;
/** An environment. */
#define ENV(x) ((ENVIRON __far *)xptr(x))

/** @brief A port's name up to its colon, compared without regard to case. */
static BOOL port_is(const char __far *a, LPCSTR b)
{
    int n = 0;
    while (b[n] && b[n] != ':')
        n++;
    return lstrlen(a) == n && !str_nicmp(a, b, n);
}

/** @brief The port's entry, *prev the one before it (0: the first). */
static XP env_find(LPCSTR port, XP *prev)
{
    XP x;
    *prev = 0;
    for (x = environs; x; *prev = x, x = ENV(x)->next)
        if (port_is(ENV(x)->port, port))
            return x;
    return 0;
}

/**
 * @brief GetEnvironment: a copy of what SetEnvironment left for a port.
 * @param port its name, with or without a colon
 * @param env  receives it, or NULL to ask its size
 * @param max  the most bytes to copy
 * @return the bytes copied, or the block's size (rounded up as KERNEL
 *         rounds it: GD20); 0 for none
 */
int GDIAPI GetEnvironment(LPCSTR port, void __far *env, WORD max)  /* GDI.133 */
{
    XP prev, x = port ? env_find(port, &prev) : 0;
    HGLOBAL h;
    WORD n;
    if (!x)
        return 0;
    h = ENV(x)->h;
    n = (WORD)GlobalSize(h);
    if (!env)
        return n;
    if (n > max)
        n = max;
    mem_copy(env, GlobalLock(h), n);
    GlobalUnlock(h);
    return n;
}

/** @brief Removes a port's environment, if there is one. */
static void env_remove(LPCSTR port)
{
    XP prev, x = env_find(port, &prev), next;
    if (!x)
        return;
    next = ENV(x)->next;
    if (prev)
        ENV(prev)->next = next;
    else
        environs = next;
    GlobalFree(ENV(x)->h);
    xfree(x);
}

/**
 * @brief SetEnvironment: keeps a copy of a port's environment, in place of
 *        the one before.
 * @param port its name
 * @param env  the environment
 * @param n    its length; 0 only removes the port's
 * @return n, 0 when there is no memory, -1 for no length (GD20)
 */
int GDIAPI SetEnvironment(LPCSTR port, const void __far *env, WORD n) /* GDI.132 */
{
    XP x;
    ENVIRON __far *e;
    HGLOBAL h;
    int k;
    if (!port)
        return 0;
    env_remove(port);
    if (!n)
        return -1;
    if (!env)
        return n;
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, n);
    if (!h)
        return 0;
    for (k = 0; port[k] && port[k] != ':'; k++)
        ;
    x = xalloc(sizeof(ENVIRON) + k);
    if (!x) {
        GlobalFree(h);
        return 0;
    }
    mem_copy(GlobalLock(h), env, n);
    GlobalUnlock(h);
    e = xptr(x);
    e->h = h;
    mem_copy(e->port, port, k);
    e->port[k] = 0;
    e->next = environs;
    environs = x;
    return n;
}

/** @brief What the driver calls for each object: the program's callback, with the program's DS. */
int __far __pascal __loadds __export enum_object(LPVOID obj, struct program_enum __far *p)
{
    WORD w[4];
    w[0] = HIWORD((DWORD)obj); w[1] = LOWORD((DWORD)obj);
    w[2] = HIWORD((DWORD)p->data); w[3] = LOWORD((DWORD)p->data);
    return (int)call_program(p->proc, 4, w);
}

/**
 * @brief EnumObjects: a device's pens or brushes, as its driver lists them
 *        (GD20: 80 pens and 221 brushes on the VGA).
 * @param hdc  the DC
 * @param type OBJ_PEN or OBJ_BRUSH
 * @param proc the program's callback, handed to the driver
 * @param data its data
 * @return the last callback's value; 0 for no DC
 */
int GDIAPI EnumObjects(HDC hdc, int type, FARPROC proc, DWORD data) /* GDI.71 */
{
    LPDC dc = dc_get(hdc);
    DRVENUMOBJ fn = dc ? (DRVENUMOBJ)dc->dev->fn[DRV_ENUMOBJ] : 0;
    struct program_enum p;
    p.proc = proc;
    p.data = (LPVOID)data;
    return fn && proc ? (int)fn(dc->lpPDevice, type, (FARPROC)enum_object, &p) : 0;
}
