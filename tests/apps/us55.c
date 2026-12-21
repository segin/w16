/**
 * @file us55.c
 * @brief Probe US55: dialog templates cut short (the USER audit's C14).
 *
 * Templates copied into a block just large enough for their first bytes,
 * so that something create_dialog reads (the menu name, the class, the
 * caption, the font's name, an item's fixed part, its class or text, its
 * extra bytes) runs past the segment's end, given to
 * CreateDialogIndirect, CreateDialogIndirectParam and DialogBoxIndirect.
 * Windows 3.1 faults there and ends the task; w16's USER makes no dialog
 * (0, and -1 from DialogBoxIndirect) and goes on: w16 only (boot-test case
 * dlgtrunc), the expected values in us55ref.h. The whole template, in a
 * block of its own size, must still make its dialog.
 */
#include <windows.h>

#define TK_REF "us55ref.h"
#include "tklog.h"

extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);
extern DWORD FAR PASCAL GetSelectorLimit(UINT);

static HINSTANCE hinst;

/* a template (no DS_SETFONT unless said): style, 2 items, 10,10 100x60,
   menu "", class "", caption "Cut"; item 1: Button "OK" id 1 with 2 extra
   bytes; item 2: Static "Hello" id 2 */
static const BYTE tmpl[] = {
    0x00, 0x00, 0xC8, 0x80,             /* WS_POPUP | WS_CAPTION | DS_MODALFRAME-ish */
    2, 10, 0, 10, 0, 100, 0, 60, 0,
    0,                                  /* menu: none */
    0,                                  /* class: the dialog class */
    'C', 'u', 't', 0,                   /* caption */
    /* item 1 */
    5, 0, 40, 0, 40, 0, 14, 0, 1, 0, 0x00, 0x00, 0x01, 0x50,
    0x80, 'O', 'K', 0, 2, 0xAA, 0xBB,
    /* item 2 */
    5, 0, 5, 0, 60, 0, 10, 0, 2, 0, 0x00, 0x00, 0x00, 0x50,
    0x82, 'H', 'e', 'l', 'l', 'o', 0, 0
};

/* a template with DS_SETFONT: point size and face after the caption */
static const BYTE ftmpl[] = {
    0x40, 0x00, 0xC8, 0x80,             /* DS_SETFONT */
    0, 10, 0, 10, 0, 100, 0, 60, 0,
    0, 0, 'F', 0,
    8, 0, 'H', 'e', 'l', 'v', 0
};

/* the dialogs' procedure: a dialog that is made closes itself */
static BOOL CALLBACK dlg_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)wp, (void)lp;
    if (msg == WM_INITDIALOG) {
        PostMessage(h, WM_COMMAND, IDCANCEL, 0);
        return TRUE;
    }
    if (msg == WM_COMMAND && wp == IDCANCEL) {
        EndDialog(h, 7);
        return TRUE;
    }
    return FALSE;
}

/**
 * @brief Tries the first n bytes of a template placed so that its last
 * byte is the last its block's selector reaches (KERNEL gives a block
 * more than was asked for: its limit, GetSelectorLimit, decides where
 * the template is put), so that whatever follows them is past the
 * segment's end. In DOSBox a read there does not fault (segment limits
 * are not checked for it): w16's USER must not make the dialog anyway, as
 * on a processor the read would fault (Windows 3.1's USER does, and ends
 * the task there).
 * @param name the case's name
 * @param t the template
 * @param n how many of its bytes are there
 * @param whole the whole template (its dialog is made; DialogBoxIndirect
 *        is tried on a block of its own too)
 */
static void cut(const char *name, const BYTE *t, WORD n, BOOL whole)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, n);
    BYTE FAR *p;
    WORD lim, pad, i;
    HWND h;
    int r;
    char nm[40];
    if (!g) {
        obs(name, 0xEEEE);
        return;
    }
    p = (BYTE FAR *)GlobalLock(g);
    lim = (WORD)GetSelectorLimit(SELECTOROF(p));
    pad = lim + 1 - n;
    for (i = 0; i < n; i++)
        p[pad + i] = t[i];
    h = CreateDialogIndirect(hinst, p + pad, NULL, (DLGPROC)dlg_proc);
    wsprintf(nm, "%s.create", (LPSTR)name);
    obs(nm, h != 0);
    if (h)
        DestroyWindow(h);
    h = CreateDialogIndirectParam(hinst, p + pad, NULL, (DLGPROC)dlg_proc, 0);
    wsprintf(nm, "%s.createp", (LPSTR)name);
    obs(nm, h != 0);
    if (h)
        DestroyWindow(h);
    GlobalUnlock(g);
    GlobalFree(g);
    if (whole) {
        g = GlobalAlloc(GMEM_MOVEABLE, n);
        p = (BYTE FAR *)GlobalLock(g);
        for (i = 0; i < n; i++)
            p[i] = t[i];
        GlobalUnlock(g);
        r = DialogBoxIndirect(hinst, g, NULL, (DLGPROC)dlg_proc);
        wsprintf(nm, "%s.box", (LPSTR)name);
        obs(nm, (WORD)r);
        GlobalFree(g);
    }
}

/**
 * @brief The probe.
 * @return 0
 */
int __cdecl tmain(void)
{
    MSG msg;
    hinst = (HINSTANCE)init_regs[5];
    WaitEvent(0);
    InitApp(hinst);
    out("US55 start\r\n");
    cut("caption", tmpl, 17, FALSE);    /* "Cut" without its NUL */
    cut("item1", tmpl, 24, FALSE);      /* the first item's fixed part cut */
    cut("item1cls", tmpl, 32, FALSE);   /* ... its class byte the last */
    cut("item1text", tmpl, 35, FALSE);  /* "OK" without its NUL */
    cut("item1extra", tmpl, 38, FALSE); /* its 2 extra bytes cut to 1 */
    cut("item2text", tmpl, 54, FALSE);  /* "Hello" without its NUL */
    cut("item2end", tmpl, 55, FALSE);   /* all but its extra count */
    cut("font", ftmpl, 21, FALSE);      /* "Helv" without its NUL */
    cut("whole", tmpl, sizeof tmpl, TRUE);          /* all of it */
    cut("wholefont", ftmpl, sizeof ftmpl, TRUE);
    while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
        DispatchMessage(&msg);
    out("US55 end\r\n");
    return failures;
}
