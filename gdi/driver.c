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
 * @return the device (one reference), or 0
 */
static NPDEVICE dev_load(LPCSTR name, LPCSTR device, LPCSTR output, LPVOID init)
{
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
    r = ((DRVENABLE)d->fn[DRV_ENABLE])(&d->info, 1, device, output, init);
    gdi_loghex("dev_open: Enable(1) returned", LOWORD(r));
    if (!LOWORD(r))
        goto fail;
    d->hPDevice = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE,
                              d->info.dpDEVICEsize ? d->info.dpDEVICEsize : 2);
    d->lpPDevice = GlobalLock(d->hPDevice);
    if (!d->lpPDevice)
        goto fail;
    r = ((DRVENABLE)d->fn[DRV_ENABLE])(d->lpPDevice, 0, device, output, init);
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
        if (!str_icmp(d->name, key)) {
            d->refs++;
            return d;
        }
    d = dev_load(name, 0, 0, 0);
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

/**
 * @brief A printer's device: its own, not shared, enabled with the device
 *        name, output and DEVMODE the DC was made with (DDK: a printer
 *        driver's PDEVICE holds the job's state, one per DC).
 * @param driver the driver's module name
 * @param device the device name
 * @param output the port or file
 * @param init   the DEVMODE, or NULL for the driver's own
 * @return the device (closed by dev_close with its DC), or 0
 */
NPDEVICE dev_open_printer(LPCSTR driver, LPCSTR device, LPCSTR output, LPVOID init)
{
    NPDEVICE d = dev_load(driver, device, output, init);
    if (d)
        d->printer = 1;
    return d;
}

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
    GlobalUnlock(d->hPDevice);
    GlobalFree(d->hPDevice);
    BAIT_FreeLibrary(d->hDriver);
    LocalFree((HLOCAL)d);
}

typedef struct { BYTE peRed, peGreen, peBlue, peFlags; } PALENTRY;
WORD GDIAPI GetPaletteEntries(HPALETTE, WORD, WORD, PALENTRY __far *);

/* a logical colour to the DC's physical one (ColorInfo). On the VGA (no
   palette) PALETTEINDEX(i) is the DC's palette's entry i (entry 0 past
   its end: UNVERIFIED) and PALETTERGB the plain RGB (GD15 on 3.1: a
   source DC's background colour PALETTEINDEX(7) picks the default
   palette's silver in a colour -> monochrome BitBlt). */
DWORD dev_colorinfo(LPDC dc, COLORREF c)
{
    DWORD pc = 0;
    if (pal_on(dc))                     /* a palette device: pal.c */
        c = pal_color(dc, c);
    else if ((BYTE)(c >> 24) == 1) {
        PALENTRY e;
        HPALETTE pal = dc->hPal;
        if (!GetPaletteEntries(pal, LOWORD(c), 1, &e) && !GetPaletteEntries(pal, 0, 1, &e))
            e.peRed = e.peGreen = e.peBlue = 0;
        c = RGB(e.peRed, e.peGreen, e.peBlue);
    } else if ((BYTE)(c >> 24) == 2)
        c &= 0xFFFFFFL;
    if (dc->dev->fn[DRV_COLORINFO])
        ((DRVCOLORINFO)dc->dev->fn[DRV_COLORINFO])(dc->lpPDevice, c, &pc);
    return pc;
}
