/*
 * driver.c - binding a device driver (the display, later printers).
 *
 * Observed on 3.1 (GD1, tests/gdi): the display driver is enabled by the
 * first CreateDC("DISPLAY") (USER's), not by GDI's initialisation: Enable
 * is called first with style 1 and a GDIINFO buffer in GDI's data segment
 * (it returned 6Eh, the GDIINFO size), then with style 0 and a PDEVICE of
 * dpDEVICEsize bytes in its own global segment (offset 0), the type,
 * output and data pointers being NULL for the display. GDI finds the
 * driver's functions by ordinal (GetProcAddress; GDI imports nothing from
 * DISPLAY). LoadLibrary, GetProcAddress and FreeLibrary are called through
 * CreateDC's far calls (atm.asm), as Adobe Type Manager expects. DDK: Device Driver Adaptation Guide, "Enabling and Disabling
 * the Display Driver" and the function reference.
 */
#include "gdi.h"

NPDEVICE display;
static NPDEVICE devices;

/**
 * @brief Loads a driver ("<name>.drv") and enables a device of it.
 *
 * Enable is called twice: style 1 with GDIINFO in GDI's data, then style 0
 * with a PDEVICE of dpDEVICEsize bytes in its own global segment. A
 * printer's device name, output (port or file) and DEVMODE go to both
 * calls; the display's are NULL.
 *
 * @param name   the driver's module name (15 characters kept)
 * @param device the device name (a printer's, e.g. "PostScript Printer"), or NULL
 * @param output the output (a port, "LPT1:", or a file), or NULL
 * @param init   the device's DEVMODE, or NULL
 * @param ic     for an information context: 8000h in the styles (DDK; GD20)
 * @return the device (one reference), or 0
 */
static NPDEVICE dev_load(LPCSTR name, LPCSTR device, LPCSTR output, LPVOID init, BOOL ic)
{
    WORD icf = ic ? 0x8000 : 0;
    NPDEVICE d;
    HINSTANCE h;
    char file[32];
    int i, n;
    DWORD r;
    /* GD2: 3.1 loads "<name>.drv" (BOOTLOG: LoadStart = DISPLAY.drv at
       USER's INIT=Display) from a copy: the caller's buffer was the same
       before and after CreateDC */
    for (n = 0; name[n] && n < 20; n++)
        file[n] = name[n];
    file[n] = 0;
    lstrcat(file, ".drv");
    h = BAIT_LoadLibrary(file);
    if (h < 32)
        return 0;
    d = (NPDEVICE)LocalAlloc(LMEM_FIXED | LMEM_ZEROINIT, sizeof(DEVICE));
    if (!d) {
        BAIT_FreeLibrary(h);
        return 0;
    }
    d->hDriver = h;
    for (i = 0; i < 15 && name[i]; i++)
        d->name[i] = name[i];
    for (i = 1; i < DRV_NENTRIES; i++)
        d->fn[i] = BAIT_GetProcAddress(h, MAKEINTRESOURCE(i));
    gdi_loghex("dev_open: module", h);
    gdi_loghex("dev_open: Enable at offset", OFFSETOF(d->fn[DRV_ENABLE]));
    if (!d->fn[DRV_ENABLE]) {
        LocalFree((HLOCAL)d);
        BAIT_FreeLibrary(h);
        return 0;
    }
    r = ((DRVENABLE)d->fn[DRV_ENABLE])(&d->info, 1 | icf, device, output, init);
    gdi_loghex("dev_open: Enable(1) returned", LOWORD(r));
    if (!LOWORD(r))
        goto fail;
    /* a driver that leaves the spot size out has 0000B505h, 1 over the
       square root of 2, from GDI (GD18, "attr": GetDeviceCaps 60h, 64h) */
    if (!d->info.dpSpotSizeX && !d->info.dpSpotSizeY)
        d->info.dpSpotSizeX = d->info.dpSpotSizeY = 0xB505L;
    d->hPDevice = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE,
                              d->info.dpDEVICEsize ? d->info.dpDEVICEsize : 2);
    d->lpPDevice = GlobalLock(d->hPDevice);
    if (!d->lpPDevice)
        goto fail;
    r = ((DRVENABLE)d->fn[DRV_ENABLE])(d->lpPDevice, icf, device, output, init);
    gdi_loghex("dev_open: Enable(0) returned", LOWORD(r));
    if (!LOWORD(r))
        goto fail;
    d->refs = 1;
    return d;
fail:
    if (d->hPDevice)
        GlobalFree(d->hPDevice);
    LocalFree((HLOCAL)d);
    BAIT_FreeLibrary(h);
    return 0;
}

/**
 * @brief The device of a shared driver (the display's), enabled once and
 *        counted.
 * @param name the driver's module name; the table keeps 15 characters (a
 *             longer one was loaded again at every CreateDC)
 * @return the device (a reference more), or 0
 */
NPDEVICE dev_open(LPCSTR name)
{
    NPDEVICE d;
    char key[16];
    int i;
    for (i = 0; i < 15 && name[i]; i++)
        key[i] = name[i];
    key[i] = 0;
    for (d = devices; d; d = d->next)
        if (!d->printer && !str_icmp(d->name, key)) {
            d->refs++;
            return d;
        }
    d = dev_load(name, 0, 0, 0, FALSE);
    if (!d)
        return 0;
    d->next = devices;
    devices = d;
    if (!str_icmp(name, "DISPLAY")) {
        display = d;
        pal_open(d);
    }
    return d;
}

/** @brief A string kept in GDI's heaps; 0 for none, or no memory. */
static XP str_keep(LPCSTR t)
{
    WORD n;
    XP x;
    if (!t)
        return 0;
    n = lstrlen(t) + 1;
    x = xalloc(n);
    if (x)
        mem_copy(xptr(x), t, n);
    return x;
}

/** @brief Is a kept string the one given (without regard to case)? */
static BOOL str_kept(XP x, LPCSTR t)
{
    if (!x || !t)
        return !x && !t;
    return !str_icmp((LPCSTR)xptr(x), t);
}

/**
 * @brief A printer's device, for a DC on it.
 *
 * Whether DCs share one is the driver's to say, in dpDCManage (DDK; GD20):
 * DC_SPDevice (1) a device of its own for every DC, DC_1PDevice (2) one
 * only, a second DC on the same device and output refused, otherwise one
 * for every device and output, information contexts too.
 *
 * @param driver the driver's module name
 * @param device the device name
 * @param output the port or file
 * @param init   the DEVMODE, or NULL for the driver's own
 * @param ic     for an information context
 * @param fresh  never a shared one (ResetDC)
 * @return the device (closed by dev_close with its DC), or 0
 */
NPDEVICE dev_open_printer(LPCSTR driver, LPCSTR device, LPCSTR output, LPVOID init, BOOL ic,
                          BOOL fresh)
{
    NPDEVICE d;
    char key[16];
    int i;
    for (i = 0; i < 15 && driver[i]; i++)
        key[i] = driver[i];
    key[i] = 0;
    if (!fresh)
        for (d = devices; d; d = d->next)
            if (d->printer && !(d->info.dpDCManage & 1) && !str_icmp(d->name, key) &&
                str_kept(d->xDevice, device) && str_kept(d->xOutput, output)) {
                if (d->info.dpDCManage & 2)
                    return 0;
                d->refs++;
                return d;
            }
    d = dev_load(driver, device, output, init, ic);
    if (!d)
        return 0;
    d->printer = 1;
    d->xDevice = str_keep(device);
    d->xOutput = str_keep(output);
    d->next = devices;
    devices = d;
    return d;
}

/**
 * @brief A DC's device let go: disabled with its last DC.
 * @param d the device
 */
void dev_close(NPDEVICE d)
{
    NPDEVICE *pp;
    if (!d || --d->refs)
        return;
    if (d == display) {                 /* the display stays enabled */
        d->refs = 1;
        return;
    }
    if (d->fn[DRV_DISABLE])
        ((DRVDISABLE)d->fn[DRV_DISABLE])(d->lpPDevice);
    for (pp = &devices; *pp; pp = &(*pp)->next)
        if (*pp == d) {
            *pp = d->next;
            break;
        }
    if (d->xDevice)
        xfree(d->xDevice);
    if (d->xOutput)
        xfree(d->xOutput);
    GlobalUnlock(d->hPDevice);
    GlobalFree(d->hPDevice);
    BAIT_FreeLibrary(d->hDriver);
    LocalFree((HLOCAL)d);
}

typedef struct { BYTE peRed, peGreen, peBlue, peFlags; } PALENTRY;
WORD GDIAPI GetPaletteEntries(HPALETTE, WORD, WORD, PALENTRY __far *);

/* the colours a PC_EXPLICIT entry's index names on a device without a
   palette (GD18, "pal": index 13 is magenta), and GetSystemPaletteEntries'
   there */
const DWORD vga16[16] = {
    0x000000L, 0x000080L, 0x008000L, 0x008080L, 0x800000L, 0x800080L, 0x808000L, 0x808080L,
    0xC0C0C0L, 0x0000FFL, 0x00FF00L, 0x00FFFFL, 0xFF0000L, 0xFF00FFL, 0xFFFF00L, 0xFFFFFFL
};

/**
 * @brief A logical colour as the driver gets it.
 *
 * On a device without a palette (GD18, "pal"): PALETTEINDEX(i) is the DC's
 * palette's entry i (entry 0 past its end: UNVERIFIED, 3.1 reads past the
 * table), or, when the entry is PC_EXPLICIT, the colour its index names;
 * PALETTERGB and any other high byte are the plain RGB. (GD15: a source
 * DC's background colour PALETTEINDEX(7) picks the default palette's
 * silver in a colour -> monochrome BitBlt.)
 *
 * @param dc the DC
 * @param c  the COLORREF
 * @return an RGB, or on a palette device what pal_color gives
 */
COLORREF dev_rgb(LPDC dc, COLORREF c)
{
    PALENTRY e;
    if (pal_on(dc))                     /* pal.c */
        return pal_color(dc, c);
    if ((BYTE)(c >> 24) != 1)
        return c & 0xFFFFFFL;
    if (!GetPaletteEntries(dc->hPal, LOWORD(c), 1, &e) && !GetPaletteEntries(dc->hPal, 0, 1, &e))
        return 0;
    if (e.peFlags & PC_EXPLICIT)
        return vga16[e.peRed & 15];
    return RGB(e.peRed, e.peGreen, e.peBlue);
}

/** @brief A logical colour's physical one in a DC (the driver's ColorInfo). */
DWORD dev_colorinfo(LPDC dc, COLORREF c)
{
    DWORD pc = 0;
    if (dc->dev->fn[DRV_COLORINFO])
        ((DRVCOLORINFO)dc->dev->fn[DRV_COLORINFO])(dc->lpPDevice, dev_rgb(dc, c), &pc);
    return pc;
}
