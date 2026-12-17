/**
 * @file main.c
 * @brief w16 Clipboard Viewer: its window, the clipboard viewer chain, the
 *        Display menu and the commands.
 *
 * Observed on Windows 3.1 (Microsoft's CLIPBRD.EXE run with Notepad,
 * tests/scripts/input/clipbrd.txt): the window "Clipboard Viewer",
 * 320 x 240 at the first default place, both scroll bars always there;
 * the Display menu Auto (checked), a separator and one item a format on
 * the clipboard, the whole menu grayed while the clipboard is empty;
 * Edit's Delete asks "Clear contents of the Clipboard?" (Yes, No; the
 * exclamation icon) under "Clear Clipboard"; About is ShellAbout's.
 */
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include "clipbrd.h"

/* SHELL.22 (SDK: ShellAbout); not declared in OpenWatcom's shellapi.h */
int FAR PASCAL ShellAbout(HWND, LPCSTR, LPCSTR, HICON);

HINSTANCE hInst;
HWND hwndMain;
UINT display_fmt;
BOOL auto_fmt = TRUE;
static HWND hwndNext;           /* the next viewer in the chain */
static char file_name[128];

/**
 * @brief A message box of two strings.
 * @param h the owner @param text its string's id @param title its caption's
 * @param flags MessageBox's
 * @return MessageBox's answer
 */
int msg_box(HWND h, UINT text, UINT title, UINT flags)
{
    char t[128], c[64];
    LoadString(hInst, text, t, sizeof t);
    LoadString(hInst, title, c, sizeof c);
    return MessageBox(h, t, c, flags);
}

/**
 * @brief The scroll bars set from the view's size and offset: 0 to 100
 *        each, the thumb where the offset is (both bars always shown).
 * @param h the window
 */
static void set_scroll(HWND h)
{
    RECT rc;
    HDC dc;
    int cx, cy, lcy, ccx, mx, my;
    if (display_fmt == CF_OWNERDISPLAY)
        return;                         /* (the owner sets them) */
    GetClientRect(h, &rc);
    dc = GetDC(h);
    render_extent(h, dc, &cx, &cy, &lcy, &ccx);
    ReleaseDC(h, dc);
    mx = cx > rc.right ? cx - rc.right : 0;
    my = cy > rc.bottom ? cy - rc.bottom : 0;
    if (scroll_x > mx)
        scroll_x = mx;
    if (scroll_y > my)
        scroll_y = my;
    SetScrollRange(h, SB_HORZ, 0, 100, FALSE);
    SetScrollRange(h, SB_VERT, 0, 100, FALSE);
    SetScrollPos(h, SB_HORZ, mx ? MulDiv(scroll_x, 100, mx) : 0, TRUE);
    SetScrollPos(h, SB_VERT, my ? MulDiv(scroll_y, 100, my) : 0, TRUE);
}

/**
 * @brief The view scrolled for a scroll bar's code.
 * @param h the window @param bar SB_HORZ or SB_VERT @param code its code
 * @param pos SB_THUMBPOSITION's position
 */
static void do_scroll(HWND h, int bar, UINT code, int pos)
{
    RECT rc;
    HDC dc;
    int cx, cy, lcy, ccx, max, line, page, *off, old;
    GetClientRect(h, &rc);
    dc = GetDC(h);
    render_extent(h, dc, &cx, &cy, &lcy, &ccx);
    ReleaseDC(h, dc);
    if (bar == SB_HORZ) {
        max = cx > rc.right ? cx - rc.right : 0;
        line = ccx;
        page = rc.right;
        off = &scroll_x;
    } else {
        max = cy > rc.bottom ? cy - rc.bottom : 0;
        line = lcy;
        page = rc.bottom;
        off = &scroll_y;
    }
    old = *off;
    switch (code) {
    case SB_LINEUP:        *off -= line; break;
    case SB_LINEDOWN:      *off += line; break;
    case SB_PAGEUP:        *off -= page; break;
    case SB_PAGEDOWN:      *off += page; break;
    case SB_TOP:           *off = 0; break;
    case SB_BOTTOM:        *off = max; break;
    case SB_THUMBPOSITION: *off = MulDiv(pos, max, 100); break;
    default:               return;
    }
    if (*off > max)
        *off = max;
    if (*off < 0)
        *off = 0;
    if (*off != old) {
        if (bar == SB_HORZ)
            ScrollWindow(h, old - *off, 0, NULL, NULL);
        else
            ScrollWindow(h, 0, old - *off, NULL, NULL);
        UpdateWindow(h);
    }
    SetScrollPos(h, bar, max ? MulDiv(*off, 100, max) : 0, TRUE);
}

/**
 * @brief The Display menu made again from the clipboard's formats: Auto,
 *        a separator, one item a format (grayed where it cannot be shown),
 *        the checked one the format shown; the whole menu grayed while the
 *        clipboard is empty.
 * @param h the window
 */
static void build_display_menu(HWND h)
{
    HMENU bar = GetMenu(h), m = GetSubMenu(bar, DISPLAY_POS);
    UINT f, n = 0;
    char name[80];
    while (GetMenuItemCount(m) > 1)
        DeleteMenu(m, 1, MF_BYPOSITION);
    if (OpenClipboard(h)) {
        for (f = EnumClipboardFormats(0); f; f = EnumClipboardFormats(f)) {
            if (!n++)
                AppendMenu(m, MF_SEPARATOR, 0, NULL);
            fmt_name(h, f, name, sizeof name);
            AppendMenu(m, MF_STRING | (fmt_can_show(f) ? 0 : MF_GRAYED), f, name);
        }
        CloseClipboard();
    }
    CheckMenuItem(m, IDM_AUTO, MF_BYCOMMAND | (auto_fmt ? MF_CHECKED : MF_UNCHECKED));
    if (!auto_fmt && display_fmt)
        CheckMenuItem(m, display_fmt, MF_BYCOMMAND | MF_CHECKED);
    EnableMenuItem(bar, DISPLAY_POS, MF_BYPOSITION | (n ? MF_ENABLED : MF_GRAYED));
    DrawMenuBar(h);
}

/**
 * @brief The view made again for the clipboard as it is now: the format
 *        to show chosen (Auto's, or the one chosen while it is there), the
 *        menu, the scroll bars, the client area repainted.
 * @param h the window
 */
void refresh(HWND h)
{
    if (auto_fmt || !IsClipboardFormatAvailable(display_fmt)) {
        auto_fmt = TRUE;
        display_fmt = fmt_auto();
    }
    scroll_x = scroll_y = 0;
    build_display_menu(h);
    set_scroll(h);
    if (display_fmt == CF_OWNERDISPLAY)
        render_owner_size(h);
    InvalidateRect(h, NULL, TRUE);
}

/**
 * @brief A .CLP file's name asked for with COMMDLG's box.
 * @param h the owner @param save Save As (else Open)
 * @return TRUE with file_name set
 */
static BOOL ask_file(HWND h, BOOL save)
{
    OPENFILENAME of;
    char filter[96], ext[8];
    int i, n;
    n = LoadString(hInst, IDS_FILTER, filter, sizeof filter);
    for (i = 0; i < n; i++)
        if (filter[i] == '|')
            filter[i] = 0;
    LoadString(hInst, IDS_DEFEXT, ext, sizeof ext);
    if (save)
        LoadString(hInst, IDS_DEFFILE, file_name, sizeof file_name);
    else
        file_name[0] = 0;
    {
        BYTE *z = (BYTE *)&of;
        for (i = 0; i < (int)sizeof of; i++)
            z[i] = 0;
    }
    of.lStructSize = sizeof of;
    of.hwndOwner = h;
    of.lpstrFilter = filter;
    of.nFilterIndex = 1;
    of.lpstrFile = file_name;
    of.nMaxFile = sizeof file_name;
    of.lpstrDefExt = ext;
    /* (3.1's Open shows the Read Only box, its Save As not) */
    of.Flags = save ? OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST
                    : OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    return save ? GetSaveFileName(&of) : GetOpenFileName(&of);
}

/**
 * @brief A .CLP file opened onto the clipboard, asking first whether the
 *        clipboard's contents may go.
 * @param h the window @param path the file
 */
static void open_file(HWND h, LPCSTR path)
{
    if (CountClipboardFormats() &&
        msg_box(h, IDS_CLEARASK, IDS_CLEARTITLE, MB_YESNO | MB_ICONEXCLAMATION) != IDYES)
        return;
    clp_open(h, path);
}

/**
 * @brief A menu command.
 * @param h the window @param id the command
 */
static void command(HWND h, UINT id)
{
    switch (id) {
    case IDM_OPEN:
        if (ask_file(h, FALSE))
            open_file(h, file_name);
        return;
    case IDM_SAVEAS:
        if (ask_file(h, TRUE))
            clp_save(h, file_name);
        return;
    case IDM_EXIT:
        DestroyWindow(h);
        return;
    case IDM_DELETE:
        if (msg_box(h, IDS_CLEARASK, IDS_CLEARTITLE, MB_YESNO | MB_ICONEXCLAMATION) == IDYES &&
            OpenClipboard(h)) {
            EmptyClipboard();
            CloseClipboard();
        }
        return;
    case IDM_AUTO:
        auto_fmt = TRUE;
        refresh(h);
        return;
    case IDM_HELPINDEX:
        WinHelp(h, "CLIPBRD.HLP", HELP_INDEX, 0);
        return;
    case IDM_HELPSEARCH:
        WinHelp(h, "CLIPBRD.HLP", HELP_PARTIALKEY, (DWORD)(LPSTR)"");
        return;
    case IDM_HELPHELP:
        WinHelp(h, NULL, HELP_HELPONHELP, 0);
        return;
    case IDM_ABOUT: {
        char t[64];
        LoadString(hInst, IDS_TITLE, t, sizeof t);
        ShellAbout(h, t, "", LoadIcon(hInst, MAKEINTRESOURCE(IDI_CLIPBRD)));
        return;
    }
    }
    /* a format on the Display menu */
    if (IsClipboardFormatAvailable(id) && fmt_can_show(id)) {
        auto_fmt = FALSE;
        display_fmt = id;
        refresh(h);
    }
}

/**
 * @brief The window's procedure.
 * @param h the window @param m the message @param wp @param lp its parameters
 * @return the message's answer
 */
LRESULT FAR PASCAL __export ClipbrdWndProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_CREATE:
        hwndMain = h;
        hwndNext = SetClipboardViewer(h);
        DragAcceptFiles(h, TRUE);
        refresh(h);
        return 0;
    case WM_DESTROY:
        ChangeClipboardChain(h, hwndNext);
        DragAcceptFiles(h, FALSE);
        WinHelp(h, "CLIPBRD.HLP", HELP_QUIT, 0);
        PostQuitMessage(0);
        return 0;
    case WM_CHANGECBCHAIN:
        if ((HWND)wp == hwndNext)
            hwndNext = (HWND)LOWORD(lp);
        else if (hwndNext)
            SendMessage(hwndNext, m, wp, lp);
        return 0;
    case WM_DRAWCLIPBOARD:
        refresh(h);
        if (hwndNext)
            SendMessage(hwndNext, m, wp, lp);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        render_paint(h, dc, &ps.rcPaint);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        if (display_fmt == CF_OWNERDISPLAY)
            render_owner_size(h);
        else
            set_scroll(h);
        return 0;
    case WM_HSCROLL:
    case WM_VSCROLL:
        if (display_fmt == CF_OWNERDISPLAY)
            render_owner_scroll(h, m == WM_HSCROLL ? WM_HSCROLLCLIPBOARD : WM_VSCROLLCLIPBOARD, wp, lp);
        else
            do_scroll(h, m == WM_HSCROLL ? SB_HORZ : SB_VERT, wp, LOWORD(lp));
        return 0;
    case WM_COMMAND:
        command(h, wp);
        return 0;
    case WM_DROPFILES: {
        char path[128];
        DragQueryFile((HDROP)wp, 0, path, sizeof path);
        DragFinish((HDROP)wp);
        open_file(h, path);
        return 0;
    }
    }
    return DefWindowProc(h, m, wp, lp);
}

/**
 * @brief The program: one window an instance.
 * @param inst this instance @param prev the previous one
 * @param cmd the command line (a .CLP file to open) @param show how to show
 * @return the exit code
 */
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    MSG msg;
    HACCEL acc;
    char title[64];
    hInst = inst;
    if (!prev) {
        /* CS_BYTEALIGNCLIENT: the client area on a byte boundary (3.1's
           window at x 4 where CW_USEDEFAULT gives 0: its client at 8) */
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_BYTEALIGNCLIENT;
        wc.lpfnWndProc = ClipbrdWndProc;
        wc.cbClsExtra = wc.cbWndExtra = 0;
        wc.hInstance = inst;
        wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(IDI_CLIPBRD));
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszMenuName = MAKEINTRESOURCE(IDM_MENU);
        wc.lpszClassName = "Clipboard";
        if (!RegisterClass(&wc))
            return 0;
    }
    LoadString(inst, IDS_TITLE, title, sizeof title);
    if (!CreateWindow("Clipboard", title, WS_OVERLAPPEDWINDOW | WS_HSCROLL | WS_VSCROLL,
                      CW_USEDEFAULT, 0, 320, 240, NULL, NULL, inst, NULL))
        return 0;
    ShowWindow(hwndMain, show);
    UpdateWindow(hwndMain);
    while (*cmd == ' ')
        cmd++;
    if (*cmd)
        open_file(hwndMain, cmd);
    acc = LoadAccelerators(inst, "CLIPBOARD");
    while (GetMessage(&msg, NULL, 0, 0))
        if (!TranslateAccelerator(hwndMain, acc, &msg)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    return msg.wParam;
}
