/**
 * @file dialogs.c
 * @brief w16 Paintbrush: the Options menu (Image Attributes, Brush Shapes,
 *        Edit Colors, Get Colors, Save Colors, Omit Picture Format).
 *
 * Image Attributes: the picture's size in inches (3.1's first unit, PB2:
 * 6.67 by 4.60 at its start: 640 by 442 at 96 dots an inch), centimetres
 * or pixels, two decimals; Default the screen's working area (UNVERIFIED
 * the rule: the full-screen client less a menu bar gives 442); black and
 * white or colours. OK with anything changed starts a new picture of it
 * (the old one saved first if asked). Brush Shapes: six owner-drawn
 * buttons, the chosen one framed. Edit Colors: the foreground's palette
 * entry, red, green and blue by scroll bar or number; Reset back to what
 * it was. Get and Save Colors: .PAL files in RIFF's palette form ("RIFF"
 * "PAL " "data": a LOGPALETTE of the 28 colours). Omit Picture Format:
 * kept in WIN.INI [Paintbrush] OmitPictureFormat.
 * The dialogs come up centred on the screen, as 3.1's do (PB2).
 */
#include "pbrush.h"

static int unit;                        /**< 0 in, 1 cm, 2 pels */
static int att_w, att_h;
static BOOL att_mono;

/**
 * @brief Centres a dialog on the screen.
 */
static void centre(HWND d)
{
    RECT r;
    GetWindowRect(d, &r);
    SetWindowPos(d, 0, (GetSystemMetrics(SM_CXSCREEN) - (r.right - r.left)) / 2,
                 (GetSystemMetrics(SM_CYSCREEN) - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}

/**
 * @brief The screen's dots an inch across (x) or down.
 */
static int dpi(BOOL x)
{
    HDC dc = GetDC(0);
    int r = GetDeviceCaps(dc, x ? LOGPIXELSX : LOGPIXELSY);
    ReleaseDC(0, dc);
    return r ? r : 96;
}

/**
 * @brief Shows a size in pixels in the current unit ("6.67", "16.93", "640").
 */
static void show_size(HWND d, int id, int px, BOOL x)
{
    char b[16];
    if (unit == 2)
        wsprintf(b, "%d", px);
    else {
        /* hundredths of an inch or of a centimetre, rounded */
        long v = unit == 0 ? ((long)px * 100 + dpi(x) / 2) / dpi(x)
                           : ((long)px * 254 + dpi(x) / 2) / dpi(x);
        /* the hundredths without a leading zero, as Windows 3.1's
           Paintbrush shows them: 200 pixels at 96 a inch, 2.08, as "2.8"
           (tests/scripts/pbrush/pbini.txt; 1.56 and 4.60 as they are);
           read back as written (read_size), so OK unchanged makes 200 by
           150 pixels 268 by 149 there and here */
        wsprintf(b, "%ld.%ld", v / 100, v % 100);
    }
    SetDlgItemText(d, id, b);
}

/**
 * @brief Reads a size in the current unit back into pixels.
 * @return the pixels, or 0 when it is not a number
 */
static int read_size(HWND d, int id, BOOL x)
{
    char b[16];
    long whole = 0, frac = 0, scale = 1;
    int i, dot = 0;
    GetDlgItemText(d, id, b, sizeof b);
    for (i = 0; b[i]; i++) {
        if (b[i] == '.' && !dot)
            dot = 1;
        else if (b[i] >= '0' && b[i] <= '9') {
            if (dot) {
                if (scale < 100) {
                    frac = frac * 10 + b[i] - '0';
                    scale *= 10;
                }
            } else
                whole = whole * 10 + b[i] - '0';
        } else if (b[i] != ' ')
            return 0;
    }
    if (unit == 2)
        return (int)whole;
    {
        long hund = whole * 100 + frac * (100 / scale);
        /* the fraction of a pixel dropped, as Windows 3.1 does: its
           "2.8" (200 pixels shown, above) and "1.56" read back unchanged
           on OK as 268 and 149 (tests/scripts/pbrush/pbini.txt) */
        return (int)(unit == 0 ? hund * dpi(x) / 100 : hund * dpi(x) / 254);
    }
}

/**
 * @brief The default picture size (Image Attributes > Default, the first
 *        start): the screen's width; its full-screen client's height less
 *        a menu bar (UNVERIFIED rule; 442 on VGA, as 3.1's).
 */
void pb_default_size(int *w, int *h)
{
    *w = GetSystemMetrics(SM_CXSCREEN);
    *h = GetSystemMetrics(SM_CYFULLSCREEN) - GetSystemMetrics(SM_CYMENU);
}

BOOL CALLBACK _export attribs_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    (void)l;
    switch (m) {
    case WM_INITDIALOG:
        centre(d);
        att_w = g_imgw;
        att_h = g_imgh;
        att_mono = g_mono;
        CheckRadioButton(d, ID_IN, ID_PELS, ID_IN + unit);
        CheckRadioButton(d, ID_BW, ID_COLOR, att_mono ? ID_BW : ID_COLOR);
        show_size(d, ID_WIDTH, att_w, TRUE);
        show_size(d, ID_HEIGHT, att_h, FALSE);
        return TRUE;
    case WM_COMMAND:
        switch (w) {
        case ID_IN:
        case ID_CM:
        case ID_PELS:
            att_w = read_size(d, ID_WIDTH, TRUE);
            att_h = read_size(d, ID_HEIGHT, FALSE);
            unit = w - ID_IN;
            CheckRadioButton(d, ID_IN, ID_PELS, w);
            show_size(d, ID_WIDTH, att_w, TRUE);
            show_size(d, ID_HEIGHT, att_h, FALSE);
            return TRUE;
        case ID_BW:
        case ID_COLOR:
            att_mono = w == ID_BW;
            CheckRadioButton(d, ID_BW, ID_COLOR, w);
            return TRUE;
        case ID_DEFAULT:
            pb_default_size(&att_w, &att_h);
            show_size(d, ID_WIDTH, att_w, TRUE);
            show_size(d, ID_HEIGHT, att_h, FALSE);
            return TRUE;
        case IDOK:
            att_w = read_size(d, ID_WIDTH, TRUE);
            att_h = read_size(d, ID_HEIGHT, FALSE);
            if (att_w < 1 || att_h < 1) {
                MessageBox(d, "Please enter a size between 1 and 4000 pixels.", "Paintbrush",
                           MB_OK | MB_ICONEXCLAMATION);
                return TRUE;
            }
            EndDialog(d, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(d, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/**
 * @brief Options > Image Attributes.
 * @param ask_save asks to save the picture first; FALSE: cancelled
 */
static void attribs(BOOL (*ask_save)(void))
{
    FARPROC p = MakeProcInstance((FARPROC)attribs_proc, g_inst);
    int r = DialogBox(g_inst, "ATTRIBS", g_frame, (DLGPROC)p);
    FreeProcInstance(p);
    if (r != IDOK)
        return;
    {
        /* OK writes [Paintbrush] width, height (pixels) and clear, even
           for a size it cannot make, which then gives "Not enough memory
           to edit image." (observed on Windows 3.1, tests/scripts/pbrush/
           pbini.txt; it is read at the next start, main.c) */
        char b[8];
        wsprintf(b, "%d", att_w);
        WriteProfileString("Paintbrush", "width", b);
        wsprintf(b, "%d", att_h);
        WriteProfileString("Paintbrush", "height", b);
        WriteProfileString("Paintbrush", "clear", att_mono ? "B/W" : "COLOR");
    }
    if (att_w > PB_MAXSIZE || att_h > PB_MAXSIZE) {
        MessageBox(g_frame, "Not enough memory to edit image.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    if (att_w == g_imgw && att_h == g_imgh && att_mono == g_mono)
        return;
    if (!ask_save())
        return;
    g_mono = att_mono;
    g_path[0] = 0;
    pb_new_image(att_w, att_h);
    pb_title();
}

/* ---- Brush Shapes ---- */

static int shape;

BOOL CALLBACK _export brushes_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_INITDIALOG:
        centre(d);
        shape = g_brush_shape;
        return TRUE;
    case WM_DRAWITEM: {
        LPDRAWITEMSTRUCT di = (LPDRAWITEMSTRUCT)l;
        RECT r = di->rcItem;
        int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, k = di->CtlID - ID_SHAPE0;
        HBRUSH b = GetStockObject(BLACK_BRUSH), ob;
        FillRect(di->hDC, &r, GetStockObject(WHITE_BRUSH));
        ob = SelectObject(di->hDC, b);
        switch (k) {
        case 0: Rectangle(di->hDC, cx - 6, cy - 6, cx + 7, cy + 7); break;
        case 1: Ellipse(di->hDC, cx - 6, cy - 6, cx + 7, cy + 7); break;
        case 2: Rectangle(di->hDC, cx - 7, cy, cx + 8, cy + 1); break;
        case 3: Rectangle(di->hDC, cx, cy - 7, cx + 1, cy + 8); break;
        case 4: MoveTo(di->hDC, cx - 6, cy + 6); LineTo(di->hDC, cx + 7, cy - 7); break;
        case 5: MoveTo(di->hDC, cx - 6, cy - 6); LineTo(di->hDC, cx + 7, cy + 7); break;
        }
        SelectObject(di->hDC, ob);
        if (k == shape)
            FrameRect(di->hDC, &r, GetStockObject(BLACK_BRUSH));
        if (di->itemState & ODS_FOCUS) {
            InflateRect(&r, -3, -3);
            DrawFocusRect(di->hDC, &r);
        }
        return TRUE;
    }
    case WM_COMMAND:
        if (w >= ID_SHAPE0 && w < ID_SHAPE0 + 6) {
            int i;
            shape = w - ID_SHAPE0;
            for (i = 0; i < 6; i++)
                InvalidateRect(GetDlgItem(d, ID_SHAPE0 + i), NULL, FALSE);
            if (HIWORD(l) == BN_DOUBLECLICKED) {
                g_brush_shape = shape;
                EndDialog(d, IDOK);
            }
            return TRUE;
        }
        if (w == IDOK) {
            g_brush_shape = shape;
            EndDialog(d, IDOK);
            return TRUE;
        }
        if (w == IDCANCEL) {
            EndDialog(d, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* ---- Edit Colors ---- */

static BYTE rgb[3], rgb0[3];
static BOOL setting;

/**
 * @brief The scroll bars, the numbers and the sample from rgb.
 */
static void colors_show(HWND d)
{
    int i;
    setting = TRUE;
    for (i = 0; i < 3; i++) {
        SetScrollPos(GetDlgItem(d, ID_RBAR + i), SB_CTL, rgb[i], TRUE);
        SetDlgItemInt(d, ID_REDIT + i, rgb[i], FALSE);
    }
    setting = FALSE;
    InvalidateRect(GetDlgItem(d, ID_SAMPLE), NULL, FALSE);
}

BOOL CALLBACK _export colors_proc(HWND d, UINT m, WPARAM w, LPARAM l)
{
    int i;
    switch (m) {
    case WM_INITDIALOG:
        centre(d);
        rgb[0] = rgb0[0] = GetRValue(pb_fg());
        rgb[1] = rgb0[1] = GetGValue(pb_fg());
        rgb[2] = rgb0[2] = GetBValue(pb_fg());
        for (i = 0; i < 3; i++)
            SetScrollRange(GetDlgItem(d, ID_RBAR + i), SB_CTL, 0, 255, FALSE);
        colors_show(d);
        return TRUE;
    case WM_HSCROLL: {
        int k = GetDlgCtrlID((HWND)HIWORD(l)) - ID_RBAR, v;
        if (k < 0 || k > 2)
            break;
        v = rgb[k];
        switch (w) {
        case SB_LINEUP: v--; break;
        case SB_LINEDOWN: v++; break;
        case SB_PAGEUP: v -= 16; break;
        case SB_PAGEDOWN: v += 16; break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: v = LOWORD(l); break;
        case SB_TOP: v = 0; break;
        case SB_BOTTOM: v = 255; break;
        }
        rgb[k] = (BYTE)(v < 0 ? 0 : v > 255 ? 255 : v);
        colors_show(d);
        return TRUE;
    }
    case WM_DRAWITEM: {
        LPDRAWITEMSTRUCT di = (LPDRAWITEMSTRUCT)l;
        HBRUSH b = CreateSolidBrush(RGB(rgb[0], rgb[1], rgb[2]));
        FillRect(di->hDC, &di->rcItem, b);
        DeleteObject(b);
        FrameRect(di->hDC, &di->rcItem, GetStockObject(BLACK_BRUSH));
        return TRUE;
    }
    case WM_COMMAND:
        if (w >= ID_REDIT && w <= ID_BEDIT && HIWORD(l) == EN_CHANGE && !setting) {
            BOOL ok;
            UINT v = GetDlgItemInt(d, w, &ok, FALSE);
            if (ok && v <= 255) {
                rgb[w - ID_REDIT] = (BYTE)v;
                SetScrollPos(GetDlgItem(d, ID_RBAR + (w - ID_REDIT)), SB_CTL, v, TRUE);
                InvalidateRect(GetDlgItem(d, ID_SAMPLE), NULL, FALSE);
            }
            return TRUE;
        }
        if (w == ID_DEFAULT) {
            rgb[0] = rgb0[0];
            rgb[1] = rgb0[1];
            rgb[2] = rgb0[2];
            colors_show(d);
            return TRUE;
        }
        if (w == IDOK) {
            g_colors[g_fg] = RGB(rgb[0], rgb[1], rgb[2]);
            InvalidateRect(g_color, NULL, FALSE);
            EndDialog(d, IDOK);
            return TRUE;
        }
        if (w == IDCANCEL) {
            EndDialog(d, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* ---- Get and Save Colors ---- */

/** A .PAL file's beginning: "RIFF", the size, "PAL ", "data", its size, then
 *  LOGPALETTE's version and count. */
#pragma pack(1)
typedef struct {
    char riff[4];
    DWORD size;
    char pal[4];
    char data[4];
    DWORD dsize;
    WORD version, count;
} PALHDR;
#pragma pack()

/**
 * @brief Asks for a .PAL file's name.
 */
static BOOL pal_dialog(BOOL save, char *f)
{
    OPENFILENAME of;
    f[0] = 0;
    pb_zero(&of, sizeof of);
    of.lStructSize = sizeof of;
    of.hwndOwner = g_frame;
    of.lpstrFilter = "Palette Files (*.PAL)\0*.pal\0";
    of.lpstrFile = f;
    of.nMaxFile = 144;
    of.lpstrDefExt = "pal";
    of.lpstrTitle = save ? "Save Colors" : "Get Colors";
    of.Flags = OFN_HIDEREADONLY | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return save ? GetSaveFileName(&of) : GetOpenFileName(&of);
}

/**
 * @brief Options > Get Colors, Save Colors.
 */
static void palette_file(BOOL save)
{
    char f[144];
    OFSTRUCT of;
    PALHDR h;
    PALETTEENTRY e[NCOLORS];
    HFILE fh;
    int i;
    if (!pal_dialog(save, f))
        return;
    if (save) {
        lstrcpy(h.riff, "RIF");
        h.riff[3] = 'F';
        h.pal[0] = 'P'; h.pal[1] = 'A'; h.pal[2] = 'L'; h.pal[3] = ' ';
        h.data[0] = 'd'; h.data[1] = 'a'; h.data[2] = 't'; h.data[3] = 'a';
        h.dsize = 4 + sizeof e;
        h.size = 4 + 8 + h.dsize;
        h.version = 0x300;
        h.count = NCOLORS;
        for (i = 0; i < NCOLORS; i++) {
            e[i].peRed = GetRValue(g_colors[i]);
            e[i].peGreen = GetGValue(g_colors[i]);
            e[i].peBlue = GetBValue(g_colors[i]);
            e[i].peFlags = 0;
        }
        fh = OpenFile(f, &of, OF_CREATE | OF_WRITE);
        if (fh == HFILE_ERROR || _lwrite(fh, (LPCSTR)&h, sizeof h) != sizeof h ||
            _lwrite(fh, (LPCSTR)e, sizeof e) != sizeof e)
            MessageBox(g_frame, "Cannot save the colors.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
        if (fh != HFILE_ERROR)
            _lclose(fh);
        return;
    }
    fh = OpenFile(f, &of, OF_READ);
    if (fh == HFILE_ERROR || _lread(fh, &h, sizeof h) != sizeof h || h.riff[0] != 'R' || h.pal[0] != 'P' ||
        h.count < 1 || _lread(fh, e, sizeof e) < h.count * sizeof(PALETTEENTRY)) {
        if (fh != HFILE_ERROR)
            _lclose(fh);
        MessageBox(g_frame, "This is not a palette file.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    _lclose(fh);
    for (i = 0; i < NCOLORS && i < (int)h.count; i++)
        g_colors[i] = RGB(e[i].peRed, e[i].peGreen, e[i].peBlue);
    InvalidateRect(g_color, NULL, FALSE);
}

/**
 * @brief The Options menu's commands.
 * @param id       the command
 * @param ask_save asks to save the picture first (FALSE: the user cancelled)
 */
void options_command(UINT id, BOOL (*ask_save)(void))
{
    FARPROC p;
    switch (id) {
    case CMD_ATTRIBS:
        attribs(ask_save);
        break;
    case CMD_BRUSHES:
        p = MakeProcInstance((FARPROC)brushes_proc, g_inst);
        DialogBox(g_inst, "BRUSHES", g_frame, (DLGPROC)p);
        FreeProcInstance(p);
        break;
    case CMD_EDITCOLORS:
        p = MakeProcInstance((FARPROC)colors_proc, g_inst);
        DialogBox(g_inst, "EDITCOLORS", g_frame, (DLGPROC)p);
        FreeProcInstance(p);
        break;
    case CMD_GETCOLORS:
        palette_file(FALSE);
        break;
    case CMD_SAVECOLORS:
        palette_file(TRUE);
        break;
    case CMD_OMITPIC: {
        BOOL on = !GetProfileInt("Paintbrush", "OmitPictureFormat", 0);
        WriteProfileString("Paintbrush", "OmitPictureFormat", on ? "1" : "0");
        CheckMenuItem(GetMenu(g_frame), CMD_OMITPIC, MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
        break;
    }
    }
}
