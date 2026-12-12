/**
 * @file pr1.c
 * @brief PR1: printing through a printer driver (ARCHITECTURE.md 11).
 *
 * A PostScript printer ("PSCRIPT", "PostScript Printer") in a DC on a
 * file, C:\PR1.PS:
 * - an IC's device capabilities (GetDeviceCaps of each index) and what
 *   QUERYESCSUPPORT says of the escapes;
 * - a page printed through the escapes (SETABORTPROC, STARTDOC, text, a
 *   rectangle, an ellipse, a line, NEWFRAME, ENDDOC), each one's result,
 *   and the abort procedure's calls;
 * - the file the driver wrote: its size (C:\PR1.PS is fetched to compare).
 *
 * Run as the shell of Windows 3.1 with the driver beside it, with
 * Microsoft's GDI (the reference) and with w16's (tests/gdiheap.sh -p,
 * REFRUN_FILES the driver). Sources: the SDK (Escape, the printing
 * functions) for what the calls are; the values are what 3.1 gives.
 */
#include <windows.h>

#define TK_REF "pr1ref.h"
#include "tklog.h"

extern WORD FAR PASCAL WaitEvent(HTASK);

extern BOOL FAR PASCAL InitApp(HINSTANCE);

static int aborts;

/**
 * @brief The abort procedure: counted, never aborting.
 * @param hdc the printer DC
 * @param err the spooler's error (0)
 * @return TRUE to go on
 */
BOOL FAR PASCAL _export abort_proc(HDC hdc, int err)
{
    (void)hdc;
    if (!aborts++)
        obs("pr.abort.first.err", err);
    return TRUE;
}

/**
 * @brief Logs a window's text and its children's (a box the driver shows).
 * @param h the window
 * @param l unused
 * @return TRUE to go on
 */
BOOL FAR PASCAL _export child_text(HWND h, LPARAM l)
{
    char t[80], c[32];
    (void)l;
    GetClassName(h, c, sizeof c);
    GetWindowText(h, t, sizeof t);
    obs_str(c, t);
    return TRUE;
}

/**
 * @brief A timer that fires in a modal loop the driver runs: the active
 *        window logged, then answered with OK.
 */
void FAR PASCAL _export watch(HWND hw, UINT m, UINT id, DWORD t)
{
    HWND a = GetActiveWindow();
    char s[80];
    FARPROC f;
    (void)hw, (void)m, (void)id, (void)t;
    if (!a)
        return;
    GetWindowText(a, s, sizeof s);
    obs_str("pr.box", s);
    f = MakeProcInstance((FARPROC)child_text, (HINSTANCE)init_regs[5]);
    EnumChildWindows(a, (WNDENUMPROC)f, 0);
    FreeProcInstance(f);
    PostMessage(a, WM_COMMAND, IDOK, 0);
}

/**
 * @brief Logs an IC's device capabilities, every even index to 108.
 * @param ic the printer IC
 */
static void caps(HDC ic)
{
    int i;
    char n[24];
    for (i = 0; i <= 108; i += 2) {
        wsprintf(n, "pr.caps.%d", i);
        obs(n, GetDeviceCaps(ic, i));
    }
}

/**
 * @brief Logs what QUERYESCSUPPORT says of escapes 1 to 40 and a few more.
 * @param ic the printer IC
 */
static void escapes(HDC ic)
{
    static const int more[] = { 256, 4096, 4097, 4098, 4099, 4100, 4101, 0 };
    int e, k;
    char n[24];
    for (e = 1; e <= 40; e++) {
        wsprintf(n, "pr.esc.%d", e);
        obs(n, Escape(ic, QUERYESCSUPPORT, sizeof e, (LPSTR)&e, NULL));
    }
    for (k = 0; more[k]; k++) {
        e = more[k];
        wsprintf(n, "pr.esc.%d", e);
        obs(n, Escape(ic, QUERYESCSUPPORT, sizeof e, (LPSTR)&e, NULL));
    }
}

/**
 * @brief Logs the font a printer DC realizes for a request: its face and
 *        text metrics, and a string's extent.
 * @param ic   the printer IC
 * @param tag  the name's middle part
 * @param font the font to select, or 0 for the DC's default
 */
static void font_obs(HDC ic, const char *tag, HFONT font)
{
    TEXTMETRIC tm;
    char n[40], face[40];
    HFONT old = font ? SelectObject(ic, font) : 0;
    GetTextMetrics(ic, &tm);
    GetTextFace(ic, sizeof face, face);
    wsprintf(n, "pr.font.%s.face", (LPSTR)tag);
    obs_str(n, face);
    wsprintf(n, "pr.font.%s.height", (LPSTR)tag);
    obs(n, tm.tmHeight);
    wsprintf(n, "pr.font.%s.ascent", (LPSTR)tag);
    obs(n, tm.tmAscent);
    wsprintf(n, "pr.font.%s.intlead", (LPSTR)tag);
    obs(n, tm.tmInternalLeading);
    wsprintf(n, "pr.font.%s.extlead", (LPSTR)tag);
    obs(n, tm.tmExternalLeading);
    wsprintf(n, "pr.font.%s.avew", (LPSTR)tag);
    obs(n, tm.tmAveCharWidth);
    wsprintf(n, "pr.font.%s.maxw", (LPSTR)tag);
    obs(n, tm.tmMaxCharWidth);
    wsprintf(n, "pr.font.%s.pitch", (LPSTR)tag);
    obs(n, tm.tmPitchAndFamily);
    wsprintf(n, "pr.font.%s.first", (LPSTR)tag);
    obs(n, tm.tmFirstChar | (tm.tmLastChar << 8));
    wsprintf(n, "pr.font.%s.extent", (LPSTR)tag);
    obs(n, LOWORD(GetTextExtent(ic, "Hello, printer", 14)));
    if (font) {
        SelectObject(ic, old);
        DeleteObject(font);
    }
}

/**
 * @brief The fonts of a printer DC: the default, the stock ones, and
 *        named faces at 50 dots.
 * @param ic the printer IC
 */
static void fonts(HDC ic)
{
    static const char *faces[] = { "Courier", "Helvetica", "Times", "Arial", "Times New Roman",
                                   "Courier New", "MS Sans Serif", "System", "Symbol", 0 };
    char tag[24];
    int i;
    font_obs(ic, "default", 0);
    font_obs(ic, "ansifixed", GetStockObject(ANSI_FIXED_FONT));
    font_obs(ic, "ansivar", GetStockObject(ANSI_VAR_FONT));
    font_obs(ic, "devdefault", GetStockObject(DEVICE_DEFAULT_FONT));
    for (i = 0; faces[i]; i++) {
        wsprintf(tag, "f%d", i);
        font_obs(ic, tag, CreateFont(-50, 0, 0, 0, 400, 0, 0, 0, ANSI_CHARSET, 0, 0, 0, 0, faces[i]));
    }
}

/**
 * @brief Prints one page through the escapes and logs each result.
 * @param hinst the probe's instance
 */
static void page(HINSTANCE hinst)
{
    HDC dc = CreateDC("PSCRIPT", "PostScript Printer", "C:\\PR1.PS", NULL);
    FARPROC ab;
    char title[] = "PR1";
    obs("pr.dc", dc != 0);
    if (!dc)
        return;
    ab = MakeProcInstance((FARPROC)abort_proc, hinst);
    obs("pr.setabort", Escape(dc, SETABORTPROC, 0, (LPSTR)ab, NULL));
    obs("pr.startdoc", Escape(dc, STARTDOC, sizeof title - 1, title, NULL));
    obs("pr.textout", TextOut(dc, 300, 300, "Hello, printer", 14));
    {
        static const char *faces[] = { "Courier", "Helvetica", "Arial", "Times New Roman", 0 };
        int i;
        for (i = 0; faces[i]; i++) {
            HFONT f = CreateFont(-60, 0, 0, 0, i == 2 ? 700 : 400, i == 3, 0, 0, ANSI_CHARSET, 0, 0, 0, 0, faces[i]);
            HFONT o = SelectObject(dc, f);
            TextOut(dc, 300, 1500 + i * 100, faces[i], lstrlen(faces[i]));
            SelectObject(dc, o);
            DeleteObject(f);
        }
    }
    obs("pr.rect", Rectangle(dc, 300, 450, 1200, 900));
    obs("pr.ellipse", Ellipse(dc, 1300, 450, 2100, 900));
    MoveTo(dc, 300, 1000);
    obs("pr.lineto", LineTo(dc, 2100, 1300));
    obs("pr.newframe", Escape(dc, NEWFRAME, 0, NULL, NULL));
    obs("pr.enddoc", Escape(dc, ENDDOC, 0, NULL, NULL));
    obs("pr.aborts.some", aborts > 0);
    obs("pr.deletedc", DeleteDC(dc));
    FreeProcInstance(ab);
}

/**
 * @brief The file the driver wrote: whether it is there, and its size.
 */
static void file(void)
{
    OFSTRUCT of;
    HFILE f = OpenFile("C:\\PR1.PS", &of, OF_READ);
    obs("pr.file", f != HFILE_ERROR);
    if (f != HFILE_ERROR) {
        obs("pr.file.size.some", _llseek(f, 0, 2) > 100);
        _lclose(f);
    }
}

/**
 * @brief The probe's start (start.asm calls it after InitTask).
 * @return 0
 */
int __cdecl tmain(void)
{
    HINSTANCE hinst = (HINSTANCE)init_regs[5];
    HDC ic;
    WaitEvent(0);
    InitApp(hinst);
    out("PR1 start\r\n");
    SetTimer(NULL, 0, 3000, (TIMERPROC)MakeProcInstance((FARPROC)watch, hinst));
    ic = CreateIC("PSCRIPT", "PostScript Printer", "C:\\PR1.PS", NULL);
    obs("pr.ic", ic != 0);
    if (ic) {
        caps(ic);
        escapes(ic);
        fonts(ic);
        DeleteDC(ic);
    }
    page(hinst);
    file();
    out("PR1 end\r\n");
    return 0;
}
