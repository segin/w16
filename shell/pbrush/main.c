/**
 * @file main.c
 * @brief w16 Paintbrush: WinMain, the frame window (pbParent), the
 *        picture and its undo copy, the menu commands.
 *
 * The frame lays its children out as 3.1's does at 636 by 408 (PB1; at
 * other sizes the tool column stays and the canvas and the palette take
 * the rest: UNVERIFIED how 3.1 resizes them). The picture is a bitmap
 * compatible with the screen in a memory DC; an operation first copies it
 * to the undo bitmap (Edit > Undo swaps them back).
 */
#include "pbrush.h"

/** @name PBRUSH.DLL (the virtual bitmap manager): the copies go through it */
/** @{ */
/** @} */

HINSTANCE g_inst;
HWND g_frame, g_paint, g_tool, g_size, g_color;
HDC g_imgdc, g_undodc;
HBITMAP g_img, g_undo;
static HBITMAP old_img, old_undo;
int g_imgw, g_imgh;
BOOL g_canundo, g_dirty;
int g_tool_cur = T_BRUSH;
int g_size_cur;
int g_fg = 1, g_bg = 0;                 /* black on white */
int g_brush_shape;
BOOL g_mono;
char g_path[144];
static BOOL show_tools = TRUE, show_palette = TRUE;
static HACCEL accel;

/** The 28 colours, column by column, the top row's first (index = column
 *  * 2 + row): as 3.1's palette shows them at its first start (PB1); the
 *  blended ones' exact values UNVERIFIED (on VGA they are dithered). */
COLORREF g_colors[NCOLORS] = {
    RGB(255, 255, 255), RGB(0, 0, 0),
    RGB(192, 192, 192), RGB(128, 128, 128),
    RGB(255, 0, 0), RGB(128, 0, 0),
    RGB(255, 255, 0), RGB(128, 128, 0),
    RGB(0, 255, 0), RGB(0, 128, 0),
    RGB(0, 255, 255), RGB(0, 128, 128),
    RGB(0, 0, 255), RGB(0, 0, 128),
    RGB(255, 0, 255), RGB(128, 0, 128),
    RGB(255, 255, 128), RGB(128, 128, 64),
    RGB(0, 255, 128), RGB(0, 64, 64),
    RGB(128, 255, 255), RGB(0, 128, 255),
    RGB(128, 128, 255), RGB(0, 64, 128),
    RGB(255, 0, 128), RGB(64, 0, 255),
    RGB(255, 128, 64), RGB(128, 64, 0),
};

static char cls_frame[] = "pbParent";

/**
 * @brief Zeroes memory (no C library here).
 * @param p where
 * @param n how many bytes
 */
void pb_zero(void FAR *p, UINT n)
{
    BYTE FAR *b = (BYTE FAR *)p;
    while (n--)
        *b++ = 0;
}

/**
 * @brief The foreground colour.
 */
COLORREF pb_fg(void)
{
    return g_colors[g_fg];
}

/**
 * @brief The background colour.
 */
COLORREF pb_bg(void)
{
    return g_colors[g_bg];
}

/**
 * @brief The line width in pixels (the size box's choice: 1, 2, 3, 5, 7,
 *        9, 11, 13; UNVERIFIED 3.1's own widths).
 */
int pb_width(void)
{
    static const int w[NSIZES] = { 1, 2, 3, 5, 7, 9, 11, 13 };
    return w[g_size_cur];
}

/**
 * @brief "Paintbrush - <name>" in the frame's caption.
 */
void pb_title(void)
{
    char t[180];
    LPCSTR n = g_path;
    int i;
    for (i = 0; g_path[i]; i++)
        if (g_path[i] == '\\' || g_path[i] == ':')
            n = g_path + i + 1;
    wsprintf(t, "Paintbrush - %s", g_path[0] ? n : (LPCSTR)"(Untitled)");
    SetWindowText(g_frame, t);
}

/**
 * @brief The children where 3.1 puts them (PB1), the canvas and palette
 *        taking what the frame's client has left.
 */
void pb_layout(void)
{
    RECT r;
    int left = show_tools ? 62 : 2, bottom;
    GetClientRect(g_frame, &r);
    /* (3.1 at 628 by 362 of client, PB1: the canvas 551 by 318, the
       palette 550 by 34 at 4 below it) */
    bottom = show_palette ? r.bottom - 40 : r.bottom - 4;
    ShowWindow(g_tool, show_tools ? SW_SHOWNA : SW_HIDE);
    ShowWindow(g_size, show_tools ? SW_SHOWNA : SW_HIDE);
    ShowWindow(g_color, show_palette ? SW_SHOWNA : SW_HIDE);
    MoveWindow(g_tool, 2, 2, 57, 278, TRUE);
    MoveWindow(g_size, 2, 283, 57, 76, TRUE);
    MoveWindow(g_paint, left, 2, r.right - left - 15, bottom - 4, TRUE);
    MoveWindow(g_color, left, r.bottom - 40, r.right - left - 16, 34, TRUE);
    canvas_scrollbars();
}

/**
 * @brief A new blank picture (the background colour) of a size.
 * @param w its width
 * @param h its height
 * @return FALSE when the memory is not there
 */
BOOL pb_new_image(int w, int h)
{
    HDC screen = GetDC(0);
    HBITMAP img, undo;
    HBRUSH b;
    RECT r;
    img = g_mono ? CreateBitmap(w, h, 1, 1, 0) : CreateCompatibleBitmap(screen, w, h);
    undo = g_mono ? CreateBitmap(w, h, 1, 1, 0) : CreateCompatibleBitmap(screen, w, h);
    if (!g_imgdc) {
        g_imgdc = CreateCompatibleDC(screen);
        g_undodc = CreateCompatibleDC(screen);
    }
    ReleaseDC(0, screen);
    if (!img || !undo) {
        if (img) DeleteObject(img);
        if (undo) DeleteObject(undo);
        return FALSE;
    }
    if (g_img) {
        SelectObject(g_imgdc, old_img);
        SelectObject(g_undodc, old_undo);
        DeleteObject(g_img);
        DeleteObject(g_undo);
    }
    g_img = img;
    g_undo = undo;
    old_img = SelectObject(g_imgdc, g_img);
    old_undo = SelectObject(g_undodc, g_undo);
    g_imgw = w;
    g_imgh = h;
    SetRect(&r, 0, 0, w, h);
    b = CreateSolidBrush(pb_bg());
    FillRect(g_imgdc, &r, b);
    DeleteObject(b);
    g_canundo = FALSE;
    g_dirty = FALSE;
    if (g_paint) {
        canvas_cancel();
        canvas_scrollbars();
        InvalidateRect(g_paint, NULL, TRUE);
    }
    return TRUE;
}

/**
 * @brief The picture copied to the undo bitmap (before an operation).
 */
void pb_undo_save(void)
{
    VBitBlt(g_undodc, 0, 0, g_imgw, g_imgh, g_imgdc, 0, 0, SRCCOPY);
    g_canundo = TRUE;
    g_dirty = TRUE;
}

/**
 * @brief Edit > Undo: the picture and the undo copy swapped.
 */
static void undo(void)
{
    HBITMAP t;
    if (!g_canundo)
        return;
    SelectObject(g_imgdc, old_img);
    SelectObject(g_undodc, old_undo);
    t = g_img;
    g_img = g_undo;
    g_undo = t;
    SelectObject(g_imgdc, g_img);
    SelectObject(g_undodc, g_undo);
    InvalidateRect(g_paint, NULL, FALSE);
}

/**
 * @brief Asks to save a changed picture first.
 * @return FALSE when the user cancelled
 */
static BOOL save_changes(void);

/**
 * @brief File > Open, Save As: the common dialog.
 * @param save TRUE for Save As
 * @param out  receives the path
 * @return TRUE when one was chosen
 */
static BOOL file_dialog(BOOL save, char *out)
{
    OPENFILENAME of;
    char f[144];
    lstrcpy(f, g_path[0] ? g_path : "");
    pb_zero(&of, sizeof of);
    of.lStructSize = sizeof of;
    of.hwndOwner = g_frame;
    if (save) {
        /* the type as the picture's (an MSP picture: as a 16-colour bitmap) */
        int t = g_ftype == FT_MSP ? (g_mono ? FT_BMP1 : FT_BMP4) : g_ftype;
        of.lpstrFilter = FT_FILTER;
        of.nFilterIndex = t + 1;
        of.lpstrDefExt = t == FT_PCX ? "pcx" : "bmp";
        if (g_ftype == FT_MSP) {
            /* (not over the MSP: its name with .BMP) */
            int i = lstrlen(f);
            while (i > 0 && f[i - 1] != '.' && f[i - 1] != '\\')
                i--;
            if (i > 0 && f[i - 1] == '.')
                lstrcpy(f + i, "BMP");
        }
    } else {
        of.lpstrFilter = "Bitmap files (*.BMP)\0*.bmp\0PCX files (*.PCX)\0*.pcx\0"
                         "MSP files (*.MSP)\0*.msp\0All files (*.*)\0*.*\0";
        of.nFilterIndex = 1;
        of.lpstrDefExt = "bmp";
    }
    of.lpstrFile = f;
    of.nMaxFile = sizeof f;
    of.Flags = save ? OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST
                    : OFN_HIDEREADONLY | OFN_FILEMUSTEXIST;
    if (!(save ? GetSaveFileName(&of) : GetOpenFileName(&of)))
        return FALSE;
    if (save && of.nFilterIndex >= 1 && of.nFilterIndex <= 5)
        g_ftype = (int)of.nFilterIndex - 1;
    if (save) {
        /* the extension typed wins: .PCX a PCX file, .BMP a bitmap */
        int n = lstrlen(f);
        if (n > 4 && f[n - 4] == '.') {
            if (!lstrcmpi(f + n - 3, "pcx"))
                g_ftype = FT_PCX;
            else if (!lstrcmpi(f + n - 3, "bmp") && g_ftype == FT_PCX)
                g_ftype = g_mono ? FT_BMP1 : FT_BMP4;
        }
    }
    lstrcpy(out, f);
    return TRUE;
}

/**
 * @brief Saves the picture under its name, or asks for one.
 * @param ask TRUE for Save As
 * @return TRUE when it was saved
 */
static BOOL save(BOOL ask)
{
    char p[144];
    if (!ask && g_path[0] && g_ftype == FT_MSP) {
        /* MSP is read only: Save asks for a bitmap's name instead */
        if (MessageBox(g_frame, "Paintbrush cannot save files in MSP format. Do you want to save it as a bitmap?",
                       "Paintbrush", MB_OKCANCEL | MB_ICONEXCLAMATION) != IDOK)
            return FALSE;
        ask = TRUE;
    }
    if (!ask && g_path[0] && (g_ftype == FT_BMP24 || g_ftype == FT_BMP8)) {
        /* a picture opened at more colours than the display has, saved
           over its file: asked first, as Windows 3.1's Paintbrush does
           (tests/scripts/pbrush/pbdepth.txt: a 24-bit BMP on 16 colours,
           this text with the Stop icon, OK and Cancel; Cancel saves
           nothing). UNVERIFIED: the same for a PCX file */
        HDC dc = GetDC(0);
        int disp = GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES);
        int fb = g_ftype == FT_BMP24 ? 24 : 8;
        ReleaseDC(0, dc);
        if (fb > disp) {
            static char m[640];
            wsprintf(m, "The picture you want to save was previously saved as a %d-bit bitmap.  "
                        "Your monitor does not support this format.  If you save the picture using "
                        "the current file name, the colors in the original picture will be reduced "
                        "to the number allowed by your monitor.  To preserve the original colors, "
                        "you can save this picture using a different file name.\n\n"
                        "To give the picture a different file name, choose Cancel. Then use the "
                        "Save As command from the File menu.\n\n"
                        "To save the picture without preserving its original colors, choose OK.", fb);
            if (MessageBox(g_frame, m, "Paintbrush", MB_OKCANCEL | MB_ICONSTOP) != IDOK)
                return FALSE;
        }
    }
    if (ask || !g_path[0]) {
        if (!file_dialog(TRUE, p))
            return FALSE;
    } else
        lstrcpy(p, g_path);
    if (!file_save(p)) {
        MessageBox(g_frame, "Cannot save the file.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    lstrcpy(g_path, p);
    g_dirty = FALSE;
    pb_title();
    return TRUE;
}

static BOOL save_changes(void)
{
    char m[200];
    int r;
    if (!g_dirty)
        return TRUE;
    wsprintf(m, "Do you want to save current changes?");
    r = MessageBox(g_frame, m, "Paintbrush", MB_YESNOCANCEL | MB_ICONEXCLAMATION);
    if (r == IDCANCEL)
        return FALSE;
    return r == IDNO || save(FALSE);
}

/**
 * @brief Checks a menu item on or off.
 */
static void check(UINT id, BOOL on)
{
    CheckMenuItem(GetMenu(g_frame), id, MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
}

/**
 * @brief The menu commands.
 * @param id the command
 */
static void command(UINT id)
{
    char p[144];
    switch (id) {
    case CMD_NEW:
        if (g_embedded) {
            if (!ole_close_query())
                break;
            ole_disconnect();
            g_dirty = FALSE;
        }
        if (save_changes()) {
            g_path[0] = 0;
            g_ftype = g_mono ? FT_BMP1 : FT_BMP4;
            pb_new_image(g_imgw, g_imgh);
            pb_title();
        }
        break;
    case CMD_OPEN:
        if (g_embedded) {
            /* (as File > New: UNVERIFIED on Windows 3.1) */
            if (!ole_close_query())
                break;
            ole_disconnect();
            g_dirty = FALSE;
        }
        if (save_changes() && file_dialog(FALSE, p)) {
            if (file_load(p)) {
                lstrcpy(g_path, p);
                pb_title();
            } else
                MessageBox(g_frame, "Cannot read this file.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
        }
        break;
    case CMD_SAVE:
        if (g_embedded)
            ole_update();               /* (File > Update) */
        else
            save(FALSE);
        break;
    case CMD_SAVEAS:
        save(TRUE);
        break;
    case CMD_EXIT:
        PostMessage(g_frame, WM_CLOSE, 0, 0);
        break;
    case CMD_UNDO:
        undo();
        break;
    case CMD_TOOLS:
        show_tools = !show_tools;
        check(CMD_TOOLS, show_tools);
        pb_layout();
        break;
    case CMD_PALETTE:
        show_palette = !show_palette;
        check(CMD_PALETTE, show_palette);
        pb_layout();
        break;
    case CMD_ABOUT:
        ShellAbout(g_frame, "Paintbrush", "", LoadIcon(g_inst, "PBRUSH"));
        break;
    case CMD_HELPINDEX:
        WinHelp(g_frame, "PBRUSH.HLP", HELP_INDEX, 0);
        break;
    case CMD_HELPHELP:
        WinHelp(g_frame, NULL, HELP_HELPONHELP, 0);
        break;
    case CMD_HELPSEARCH:
        WinHelp(g_frame, "PBRUSH.HLP", HELP_PARTIALKEY, (DWORD)(LPSTR)"");
        break;
    case CMD_CUT: case CMD_COPY: case CMD_PASTE: case CMD_COPYTO: case CMD_PASTEFROM:
    case CMD_FLIPH: case CMD_FLIPV: case CMD_INVERSE: case CMD_SHRINKGROW: case CMD_TILT:
    case CMD_CLEAR:
        cut_command(id);
        break;
    case CMD_REGULAR: case CMD_BOLD: case CMD_ITALIC: case CMD_UNDERLINE:
    case CMD_OUTLINE: case CMD_SHADOW: case CMD_FONTS:
        text_command(id);
        break;
    case CMD_ZOOMIN:
        canvas_zoom_in();
        break;
    case CMD_ZOOMOUT:
        canvas_zoom_out();
        break;
    case CMD_VIEWPIC:
        view_picture();
        break;
    case CMD_CURSORPOS:
        view_cursorpos_toggle();
        break;
    case CMD_ATTRIBS: case CMD_BRUSHES: case CMD_EDITCOLORS: case CMD_GETCOLORS:
    case CMD_SAVECOLORS: case CMD_OMITPIC:
        options_command(id, save_changes);
        break;
    case CMD_PRINT: case CMD_PAGESETUP:
    case CMD_PRINTSETUP:
        print_command(id);
        break;
    }
}

/**
 * @brief The frame's procedure (pbParent).
 */
LRESULT CALLBACK _export frame_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_CREATE:
        g_frame = h;
        g_tool = CreateWindow("pbTool", "", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, h, (HMENU)2, g_inst, 0);
        g_size = CreateWindow("pbSize", "", WS_CHILD | WS_VISIBLE | WS_BORDER, 0, 0, 0, 0, h, (HMENU)3, g_inst, 0);
        g_paint = CreateWindow("pbPaint", "", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_HSCROLL | WS_VSCROLL,
                               0, 0, 0, 0, h, (HMENU)1, g_inst, 0);
        g_color = CreateWindow("pbColor", "", WS_CHILD | WS_VISIBLE | WS_BORDER, 0, 0, 0, 0, h, (HMENU)4, g_inst, 0);
        check(CMD_TOOLS, TRUE);
        check(CMD_PALETTE, TRUE);
        check(CMD_REGULAR, TRUE);
        check(CMD_OMITPIC, GetProfileInt("Paintbrush", "OmitPictureFormat", 0) != 0);
        return 0;
    case WM_SIZE:
        if (g_paint)
            pb_layout();
        return 0;
    case WM_INITMENUPOPUP:
        EnableMenuItem((HMENU)w, CMD_UNDO, MF_BYCOMMAND | (g_canundo ? MF_ENABLED : MF_GRAYED));
        {
            UINT on = cut_active() ? MF_ENABLED : MF_GRAYED;
            EnableMenuItem((HMENU)w, CMD_CUT, MF_BYCOMMAND | on);
            EnableMenuItem((HMENU)w, CMD_COPY, MF_BYCOMMAND | on);
            EnableMenuItem((HMENU)w, CMD_COPYTO, MF_BYCOMMAND | on);
            EnableMenuItem((HMENU)w, CMD_PASTE, MF_BYCOMMAND |
                           (IsClipboardFormatAvailable(CF_BITMAP) ? MF_ENABLED : MF_GRAYED));
        }
        return 0;
    case WM_COMMAND:
        command(w);
        return 0;
    case WM_CLOSE:
        if (g_embedded) {
            if (ole_close_query())
                ole_end();
        } else if (save_changes())
            DestroyWindow(h);
        return 0;
    case WM_USER + 2:
        /* a link's source let go while hidden (ole.c, obj_release) */
        if (!IsWindowVisible(h))
            ole_end();
        return 0;
    case WM_USER + 1:
        /* OLESVR released the server: Paintbrush ends */
        if (g_embedded || !IsWindowVisible(h))
            DestroyWindow(h);
        return 0;
    case WM_DROPFILES: {
        char p[144];
        DragQueryFile((HDROP)w, 0, p, sizeof p);
        DragFinish((HDROP)w);
        if (!g_embedded && save_changes()) {
            if (file_load(p)) {
                lstrcpy(g_path, p);
                pb_title();
            } else
                MessageBox(h, "Cannot read this file.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
        }
        return 0;
    }
    case WM_DESTROY:
        WinHelp(h, "PBRUSH.HLP", HELP_QUIT, 0);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

/**
 * @brief The program: classes, the frame (636 by 408 at 0,0 as 3.1's
 *        first start, PB1), a picture of [Paintbrush] width= by height=
 *        (default the screen's size), the file named on the command line.
 */
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    MSG msg;
    int w, h;
    g_inst = inst;
    if (!prev) {
        pb_zero(&wc, sizeof wc);
        wc.lpfnWndProc = frame_proc;
        wc.hInstance = inst;
        wc.hIcon = LoadIcon(inst, "PBRUSH");
        wc.hCursor = LoadCursor(0, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_APPWORKSPACE + 1);
        wc.lpszMenuName = "PBRUSH2";
        wc.lpszClassName = cls_frame;
        if (!RegisterClass(&wc) || !tools_register(inst) || !canvas_register(inst) || !view_register(inst))
            return 0;
    }
    {
        int dw, dh;
        char c[8];
        pb_default_size(&dw, &dh);
        /* [Paintbrush] width, height (pixels) and clear (COLOR or B/W),
           as Image Attributes' OK writes them (observed on Windows 3.1,
           tests/scripts/pbrush/pbini.txt: read again at the next start;
           a size it cannot make, 19200 by 14400 there, gave "Not enough
           memory to edit image." then too) */
        w = GetProfileInt("Paintbrush", "width", dw);
        h = GetProfileInt("Paintbrush", "height", dh);
        GetProfileString("Paintbrush", "clear", "COLOR", c, sizeof c);
        g_mono = !lstrcmpi(c, "B/W");
        if (w > PB_MAXSIZE || h > PB_MAXSIZE)
            MessageBox(0, "Not enough memory to edit image.", "Paintbrush", MB_OK | MB_ICONEXCLAMATION);
        if (w < 1 || w > PB_MAXSIZE)
            w = dw;
        if (h < 1 || h > PB_MAXSIZE)
            h = dh;
    }
    if (!pb_new_image(w, h))
        return 0;
    accel = LoadAccelerators(inst, "PBRUSH");
    /* the default place USER gives, the bottom right corner at 636,408
       (Windows 3.1: 0,0 to 636,408 started alone; 22,22 to 636,408
       started by OLE over Cardfile, tests/scripts/pbrush/pbembed.txt) */
    CreateWindowEx(WS_EX_ACCEPTFILES, cls_frame, "Paintbrush - (Untitled)", WS_OVERLAPPEDWINDOW,
                   CW_USEDEFAULT, 0, 636, 408, 0, 0, inst, 0);
    if (!g_frame)
        return 0;
    {
        RECT r;
        GetWindowRect(g_frame, &r);
        /* (x as far in as y: 0,0 and 22,22 there; UNVERIFIED further down
           the cascade) */
        if (r.top < 408)
            SetWindowPos(g_frame, 0, r.top, r.top, 636 - r.top, 408 - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    pb_layout();
    if (cmd && ole_start(cmd)) {
        /* started by OLE: hidden until the client shows the object */
        pb_title();
        goto loop;
    }
    if (cmd && *cmd) {
        lstrcpy(g_path, cmd);
        if (!file_load(g_path))
            g_path[0] = 0;
    }
    pb_title();
    ShowWindow(g_frame, show);
    UpdateWindow(g_frame);
loop:
    while (GetMessage(&msg, 0, 0, 0)) {
        if (!accel || !TranslateAccelerator(g_frame, accel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }
    return msg.wParam;
}
