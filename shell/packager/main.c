/**
 * @file main.c
 * @brief w16 Object Packager: the start, the window with its two halves,
 *        the menu.
 *
 * The window, its sizes and its texts are as 3.1's (seen on its screens
 * and measured there). Started by OLE with -Embedding it stays hidden
 * until it is asked to show itself.
 */
#include "packager.h"

HINSTANCE inst;
HWND frame;
PANE panes[2];
HFONT labelfont, boldfont;
int dpix, dpiy;
BOOL dirty, embedded, aspicture;
UINT cfNative, cfOwnerLink, cfObjectLink, cfFileName;

static HACCEL accel;
static HWND inserticon, viewlabel, asdesc, aspict;
static int showcmd, split, leftmin, rightmin, headh;
static char docname[80];

/* ---- small things ---- */

/** @brief A string of ours; four can be in use at once. */
LPSTR str(UINT id)
{
    static char b[4][256];
    static int n;
    n = (n + 1) & 3;
    if (!LoadString(inst, id, b[n], sizeof b[n]))
        b[n][0] = 0;
    return b[n];
}

int say(UINT id, LPCSTR arg, UINT flags)
{
    static char text[500];
    char title[40];
    HWND w = IsWindowVisible(frame) ? GetLastActivePopup(frame) : 0;
    lstrcpy(title, str(IDS_APP));
    wsprintf(text, str(id), arg ? arg : (LPCSTR)"");
    return MessageBox(w, text, title, w ? flags : flags | MB_TASKMODAL);
}

static BOOL ended;

/** @brief One message handled. @return FALSE after WM_QUIT (put back; once
 *  the program is ending it is passed over, OLE still has messages for us) */
BOOL pump(void)
{
    MSG m;
    if (!GetMessage(&m, NULL, 0, 0)) {
        if (ended)
            return TRUE;
        PostQuitMessage(m.wParam);
        return FALSE;
    }
    if (!frame || !TranslateAccelerator(frame, accel, &m)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    return TRUE;
}

/** @brief The pane in use: the one on top of the other. */
int active(void)
{
    HWND w;
    for (w = GetTopWindow(frame); w; w = GetWindow(w, GW_HWNDNEXT)) {
        if (w == panes[APPEAR].wnd)
            return APPEAR;
        if (w == panes[CONTENT].wnd)
            return CONTENT;
    }
    return CONTENT;
}

void activate(int which)
{
    int i;
    if (active() == which)
        return;
    BringWindowToTop(panes[which].wnd);
    for (i = 0; i < 2; i++) {
        InvalidateRect(panes[i].wnd, NULL, TRUE);
        InvalidateRect(panes[i].head, NULL, TRUE);
    }
}

/** @brief Everything as the package is now. */
void update_all(void)
{
    BOOL object = panes[CONTENT].now.kind == OLEOBJ;
    int i;
    if (!object)
        aspicture = FALSE;
    EnableWindow(aspict, object);
    CheckRadioButton(panes[CONTENT].head, IDM_PICTURE, IDM_DESCRIPTION,
                     aspicture ? IDM_PICTURE : IDM_DESCRIPTION);
    for (i = 0; i < 2; i++) {
        pane_bars(i);
        InvalidateRect(panes[i].wnd, NULL, TRUE);
    }
}

/** @brief The title. @param doc the document the package is in, or NULL */
void set_title(LPCSTR doc)
{
    char t[160];
    lstrcpyn(docname, doc ? basename(doc) : "", sizeof docname);
    wsprintf(t, str(doc ? IDS_IN : IDS_PACKAGE), (LPSTR)docname);
    SetWindowText(frame, t);
}

void show_frame(BOOL focus)
{
    if (!IsWindowVisible(frame))
        ShowWindow(frame, showcmd == SW_HIDE ? SW_SHOWNORMAL : showcmd);
    if (IsIconic(frame))
        ShowWindow(frame, SW_RESTORE);
    BringWindowToTop(frame);
    if (focus)
        SetFocus(frame);
}

static BOOL is_empty(void)
{
    return !panes[APPEAR].now.kind && !panes[CONTENT].now.kind;
}

/** @brief Embedded and about to go: the document gets the package when it
 *  was changed and the user wants it. */
BOOL ask_update(void)
{
    if (!embedded || !dirty || is_empty())
        return FALSE;
    return !IsWindowVisible(frame) || say(IDS_UPDATEQ, docname, MB_YESNO | MB_ICONQUESTION) == IDYES;
}

/* ---- File ---- */

static BOOL file_box(LPSTR path, int size, UINT title, DWORD flags, BOOL save)
{
    static char filter[64], t[40];
    OPENFILENAME o;
    int n = lstrlen(lstrcpy(filter, str(IDS_ALLFILES)));
    lstrcpy(filter + n + 1, "*.*");
    filter[n + 5] = 0;
    lstrcpy(t, str(title));
    _fmemset(&o, 0, sizeof o);
    o.lStructSize = sizeof o;
    o.hwndOwner = frame;
    o.lpstrFilter = filter;
    o.nFilterIndex = 1;
    o.lpstrFile = path;
    o.nMaxFile = size;
    o.lpstrTitle = t;
    o.Flags = flags | OFN_HIDEREADONLY;
    return save ? GetSaveFileName(&o) : GetOpenFileName(&o);
}

static void import(void)
{
    static char path[144];
    path[0] = 0;
    if (!file_box(path, sizeof path, IDS_IMPORT, OFN_FILEMUSTEXIST, FALSE))
        return;
    OemToAnsi(path, path);
    if (!take_file(path, FALSE))
        say(IDS_READFILE, NULL, MB_OK | MB_ICONEXCLAMATION);
}

static void save_contents(void)
{
    static char path[144];
    THING *t = &panes[CONTENT].now;
    OFSTRUCT of;
    HCURSOR was;
    BOOL ok;
    lstrcpyn(path, basename(t->text), sizeof path);
    if (!file_box(path, sizeof path, IDS_SAVECONT, OFN_PATHMUSTEXIST, TRUE))
        return;
    OemToAnsi(path, path);
    if (OpenFile(path, &of, OF_EXIST) != HFILE_ERROR &&
        say(IDS_EXISTS, path, MB_YESNO | MB_ICONEXCLAMATION) != IDYES)
        return;
    was = SetCursor(LoadCursor(NULL, IDC_WAIT));
    ok = write_file(path, t->data, t->size, TRUE);
    SetCursor(was);
    if (!ok)
        say(IDS_BADNAME, path, MB_OK | MB_ICONEXCLAMATION);
}

static void file_new(void)
{
    if (ask_update())
        server_closed();
    server_newdoc();
    set_title(NULL);
    new_package();
}

static void file_update(void)
{
    OLESTATUS st = server_update();
    if (st == OLE_OK)
        dirty = FALSE;
    else if (st == OLE_ERROR_CANT_UPDATE_CLIENT) {
        if (dlg_cantupdate()) {
            server_closed();
            dirty = FALSE;
            PostMessage(frame, WM_CLOSE, 1, 0);
        }
    } else
        say(IDS_OLEBAD, NULL, MB_OK | MB_ICONEXCLAMATION);
}

/* ---- Edit ---- */

/** @brief Edit, Copy: the object, or the appearance's picture. */
static BOOL copy(int which)
{
    THING *t = &panes[which].now;
    HGLOBAL h = 0;
    BOOL ok;
    if (t->kind != OLEOBJ) {
        if (which != APPEAR || (h = package_picture()) == 0)
            return FALSE;
    }
    if (!OpenClipboard(frame))
        return FALSE;
    EmptyClipboard();
    ok = h ? SetClipboardData(CF_METAFILEPICT, h) != 0 : OleCopyToClipboard(t->ole) == OLE_OK;
    CloseClipboard();
    return ok;
}

/** @brief A file name on the clipboard (File Manager's Copy). */
static BOOL clip_file(BOOL link)
{
    static char path[144];
    HGLOBAL h;
    LPCSTR p;
    path[0] = 0;
    if (!IsClipboardFormatAvailable(cfFileName) || !OpenClipboard(frame))
        return FALSE;
    h = GetClipboardData(cfFileName);
    if (h && (p = GlobalLock(h)) != NULL) {
        lstrcpyn(path, p, sizeof path);
        GlobalUnlock(h);
    }
    CloseClipboard();
    return path[0] && take_file(path, link);
}

static void paste(int which, BOOL link)
{
    HCURSOR was = SetCursor(LoadCursor(NULL, IDC_WAIT));
    BOOL ok = (!link && paste_package()) || (which == CONTENT && clip_file(link)) || ole_paste(which, link);
    SetCursor(was);
    if (!ok)
        say(IDS_PASTEBAD, NULL, MB_OK | MB_ICONEXCLAMATION);
}

static void enable(HMENU m, UINT id, BOOL on)
{
    EnableMenuItem(m, id, MF_BYCOMMAND | (on ? MF_ENABLED : MF_GRAYED));
}

/** @brief The menu as the panes are. */
static void init_menu(HMENU m)
{
    int a = active();
    THING *t = &panes[a].now, *pic = &panes[APPEAR].now, *con = &panes[CONTENT].now;
    BOOL copyable = t->kind == OLEOBJ || (a == APPEAR && t->kind);
    enable(m, IDM_UPDATE, embedded);
    enable(m, IDM_SAVECONT, con->kind == EMBFILE);
    enable(m, IDM_UNDO, panes[a].undo.kind != NOTHING);
    enable(m, IDM_CUT, copyable);
    enable(m, IDM_COPY, copyable);
    enable(m, IDM_DELETE, t->kind != NOTHING);
    enable(m, IDM_PASTE, ole_can_paste() || (a == CONTENT && IsClipboardFormatAvailable(cfFileName)));
    enable(m, IDM_PASTELINK, a == CONTENT && (IsClipboardFormatAvailable(cfFileName) || ole_can_link()));
    enable(m, IDM_COPYPACK, pic->kind && con->kind);
    enable(m, IDM_LINKS, t->kind == OLEOBJ && t->oletype == OT_LINK);
    enable(m, IDM_LABEL, t->kind != OLEOBJ && pic->kind == ICONPIC);
    object_menu(GetSubMenu(m, IsZoomed(frame) && GetMenuItemCount(m) > 3 ? 2 : 1), t);
}

static void edit_command(UINT id)
{
    int a = active();
    THING *t = &panes[a].now;
    BOOL copyable = t->kind == OLEOBJ || (a == APPEAR && t->kind);
    switch (id) {
    case IDM_UNDO:
        if (panes[a].undo.kind)
            undo_thing(a);
        break;
    case IDM_CUT:
    case IDM_COPY:
        if (!copyable)
            break;
        if (!copy(a))
            say(IDS_MEMORY, NULL, MB_OK | MB_ICONEXCLAMATION);
        else if (id == IDM_CUT)
            drop_thing(a);
        break;
    case IDM_DELETE:
        if (t->kind)
            drop_thing(a);
        break;
    case IDM_PASTE:
        paste(a, FALSE);
        break;
    case IDM_PASTELINK:
        if (a == CONTENT)
            paste(a, TRUE);
        break;
    case IDM_COPYPACK:
        if (panes[APPEAR].now.kind && panes[CONTENT].now.kind && !copy_package())
            say(IDS_MEMORY, NULL, MB_OK | MB_ICONEXCLAMATION);
        break;
    case IDM_LINKS:
        if (t->kind == OLEOBJ && t->oletype == OT_LINK)
            dlg_links(a);
        break;
    case IDM_LABEL:
        if (panes[APPEAR].now.kind == ICONPIC) {
            activate(APPEAR);
            dlg_label();
        }
        break;
    case IDM_COMMAND:
        activate(CONTENT);
        dlg_command();
        break;
    case IDM_INSERTICON:
        activate(APPEAR);
        dlg_icon();
        break;
    }
}

static void command(UINT id)
{
    int a = active();
    if (id >= IDM_VERB && id < IDM_VERB + VERBS) {
        if (panes[a].now.kind == OLEOBJ)
            ole_act(&panes[a].now, id - IDM_VERB, a);
        return;
    }
    switch (id) {
    case IDM_NEW:
        file_new();
        break;
    case IDM_UPDATE:
        if (embedded)
            file_update();
        break;
    case IDM_IMPORT:
        import();
        break;
    case IDM_SAVECONT:
        if (panes[CONTENT].now.kind == EMBFILE)
            save_contents();
        break;
    case IDM_EXIT:
        PostMessage(frame, WM_SYSCOMMAND, SC_CLOSE, 0);
        break;
    case IDM_OTHERPANE:
        activate(a == APPEAR ? CONTENT : APPEAR);
        break;
    case IDM_PICTURE:
    case IDM_DESCRIPTION:
        aspicture = id == IDM_PICTURE && panes[CONTENT].now.kind == OLEOBJ;
        update_all();
        break;
    case IDM_HELPCONT:
        WinHelp(frame, "PACKAGER.HLP", HELP_INDEX, 0);
        break;
    case IDM_HELPSEARCH:
        WinHelp(frame, "PACKAGER.HLP", HELP_PARTIALKEY, (DWORD)(LPSTR)"");
        break;
    case IDM_HELPHELP:
        WinHelp(frame, "PACKAGER.HLP", HELP_HELPONHELP, 0);
        break;
    case IDM_ABOUT: {
        char app[40];
        lstrcpy(app, str(IDS_APP));
        ShellAbout(frame, app, "", LoadIcon(inst, MAKEINTRESOURCE(1)));
        break;
    }
    default:
        edit_command(id);
    }
}

/* ---- the window ---- */

/** @brief The halves placed: the strips, the panes, the bar between them. */
static void place(void)
{
    RECT r;
    int w, h;
    if (IsIconic(frame) || !panes[CONTENT].wnd)
        return;
    GetClientRect(frame, &r);
    w = r.right;
    h = r.bottom;
    if (split > w - 6 - rightmin)
        split = w - 6 - rightmin;
    if (split < leftmin)
        split = leftmin;
    MoveWindow(panes[APPEAR].head, 0, 0, split, headh, TRUE);
    MoveWindow(panes[APPEAR].wnd, -1, headh, split + 2, h - headh + 1, TRUE);
    MoveWindow(panes[CONTENT].head, split + 6, 0, w - split - 5, headh, TRUE);
    MoveWindow(panes[CONTENT].wnd, split + 5, headh, w - split - 3, h - headh + 1, TRUE);
    InvalidateRect(frame, NULL, TRUE);
}

static void paint_bar(HWND w)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(w, &ps);
    RECT r, b;
    GetClientRect(w, &r);
    SetRect(&b, split, 0, split + 6, headh + 1);
    FillRect(dc, &b, GetStockObject(BLACK_BRUSH));
    SetRect(&b, split, r.bottom - GetSystemMetrics(SM_CYHSCROLL) + 1, split + 6, r.bottom);
    FillRect(dc, &b, GetStockObject(BLACK_BRUSH));
    EndPaint(w, &ps);
}

static void invert(HDC dc, int x, int h)
{
    HBRUSH was = SelectObject(dc, GetStockObject(GRAY_BRUSH));
    PatBlt(dc, x, 0, 4, h, PATINVERT);
    SelectObject(dc, was);
}

/** @brief The bar dragged: a shadow of it goes with the mouse; Esc leaves
 *  it where it was. */
static void drag_bar(HWND w, int x)
{
    HDC dc = GetDCEx(w, NULL, DCX_CACHE);
    MSG m;
    RECT r;
    int at = split + 1, off = x - split;
    BOOL moved = FALSE, done = FALSE;
    GetClientRect(w, &r);
    SetCapture(w);
    SetCursor(LoadCursor(inst, MAKEINTRESOURCE(2)));
    invert(dc, at, r.bottom);
    while (!done && GetCapture() == w) {
        if (!GetMessage(&m, NULL, 0, 0)) {
            PostQuitMessage(m.wParam);
            break;
        }
        switch (m.message) {
        case WM_MOUSEMOVE: {
            POINT p;
            int n;
            p = m.pt;
            ScreenToClient(w, &p);
            n = max(leftmin, min(r.right - 6 - rightmin, p.x - off)) + 1;
            if (n != at) {
                invert(dc, at, r.bottom);
                invert(dc, at = n, r.bottom);
            }
            break;
        }
        case WM_LBUTTONUP:
            moved = done = TRUE;
            break;
        case WM_KEYDOWN:
            if (m.wParam == VK_ESCAPE)
                done = TRUE;
            break;
        default:
            TranslateMessage(&m);
            DispatchMessage(&m);
        }
    }
    invert(dc, at, r.bottom);
    ReleaseDC(w, dc);
    ReleaseCapture();
    if (moved && at - 1 != split) {
        split = at - 1;
        place();
    }
}

static HWND button(HWND parent, UINT text, UINT id, DWORD style, int x, int y, int w, int h)
{
    HWND b = CreateWindow("BUTTON", str(text), WS_CHILD | WS_VISIBLE | style, x, y, w, h, parent,
                          (HMENU)id, inst, NULL);
    SendMessage(b, WM_SETFONT, (WPARAM)boldfont, 0);
    return b;
}

static int width(HDC dc, LPCSTR s)
{
    return LOWORD(GetTextExtent(dc, s, lstrlen(s)));
}

static void create_children(HWND w)
{
    HDC dc = GetDC(w);
    HFONT was = SelectObject(dc, boldfont);
    int i, x, d, bh = headh - 4;
    for (i = 0; i < 2; i++)
        panes[i].head = CreateWindow("SubTitleClass", "", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, w, 0, inst, NULL);
    for (i = 0; i < 2; i++)
        panes[i].wnd = CreateWindow("PaneClass", "", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | WS_HSCROLL |
                                    WS_CLIPSIBLINGS, 0, 0, 0, 0, w, 0, inst, (LPVOID)(DWORD)i);
    x = width(dc, str(IDS_APPEARANCE)) + 14;
    d = width(dc, "Insert Icon...") + 25;
    inserticon = button(panes[APPEAR].head, IDS_BINSERT, IDM_INSERTICON, BS_PUSHBUTTON, x, 2, d, bh);
    leftmin = x + d + 2;
    /* View: and its two choices */
    x = 110;
    d = width(dc, str(IDS_VIEW)) + 7;
    viewlabel = CreateWindow("STATIC", str(IDS_VIEW), WS_CHILD | WS_VISIBLE | SS_LEFT, x, 4, d, bh + 2,
                             panes[CONTENT].head, 0, inst, NULL);
    SendMessage(viewlabel, WM_SETFONT, (WPARAM)boldfont, 0);
    x += d;
    d = width(dc, "Description") + 24;
    asdesc = button(panes[CONTENT].head, IDS_BDESC, IDM_DESCRIPTION, BS_RADIOBUTTON | WS_GROUP, x, 2, d, bh);
    x += d;
    d = width(dc, "Picture") + 24;
    aspict = button(panes[CONTENT].head, IDS_BPICT, IDM_PICTURE, BS_RADIOBUTTON, x, 2, d, bh);
    rightmin = 256;
    SelectObject(dc, was);
    ReleaseDC(w, dc);
    BringWindowToTop(panes[CONTENT].wnd);
}

LRESULT CALLBACK _export FrameWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        frame = w;
        create_children(w);
        split = leftmin;
        return 0;
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED)
            place();
        return 0;
    case WM_GETMINMAXINFO:
        if (leftmin) {
            POINT FAR *p = (POINT FAR *)lp;
            p[3].x = 2 * GetSystemMetrics(SM_CXFRAME) + leftmin + rightmin + 6;
            p[3].y = 6 * headh;
        }
        return 0;
    case WM_PAINT:
        paint_bar(w);
        return 0;
    case WM_LBUTTONDOWN:
        if (!IsIconic(w))
            drag_bar(w, (int)LOWORD(lp));
        return 0;
    case WM_INITMENU:
        if ((HMENU)wp == GetMenu(w))
            init_menu((HMENU)wp);
        return 0;
    case WM_COMMAND:
        command(wp);
        return 0;
    case WM_RUNCONTENT:
        run_content(wp);
        return 0;
    case WM_TIMER:
        if (!poll_running())
            KillTimer(w, TIMER_RUN);
        return 0;
    case WM_CLOSE:
        /* (wParam 1: nobody is left to have the package) */
        if (!wp && ask_update())
            server_closed();
        dirty = FALSE;
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        KillTimer(w, TIMER_RUN);
        WinHelp(w, "PACKAGER.HLP", HELP_QUIT, 0);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/* ---- the start ---- */

static BOOL classes(void)
{
    WNDCLASS c;
    _fmemset(&c, 0, sizeof c);
    c.hInstance = inst;
    c.lpfnWndProc = FrameWndProc;
    c.hIcon = LoadIcon(inst, MAKEINTRESOURCE(1));
    c.hCursor = LoadCursor(inst, MAKEINTRESOURCE(2));
    c.hbrBackground = COLOR_APPWORKSPACE + 1;
    c.lpszMenuName = MAKEINTRESOURCE(1);
    c.lpszClassName = "AppClass";
    if (!RegisterClass(&c))
        return FALSE;
    c.lpszMenuName = NULL;
    c.hIcon = 0;
    c.hCursor = LoadCursor(NULL, IDC_ARROW);
    c.hbrBackground = COLOR_WINDOW + 1;
    c.lpfnWndProc = SubtitleWndProc;
    c.lpszClassName = "SubTitleClass";
    if (!RegisterClass(&c))
        return FALSE;
    c.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    c.cbWndExtra = 4;
    c.lpfnWndProc = PaneWndProc;
    c.lpszClassName = "PaneClass";
    return RegisterClass(&c);
}

/** @brief The labels' font: icon titles' size in Arial; and it in bold. */
static void fonts(void)
{
    LOGFONT f;
    HDC dc = GetDC(NULL);
    dpix = GetDeviceCaps(dc, LOGPIXELSX);
    dpiy = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);
    _fmemset(&f, 0, sizeof f);
    SystemParametersInfo(SPI_GETICONTITLELOGFONT, sizeof f, &f, 0);
    f.lfOutPrecision = OUT_TT_PRECIS;
    f.lfPitchAndFamily = VARIABLE_PITCH | FF_SWISS;
    lstrcpy(f.lfFaceName, "Arial");
    labelfont = CreateFontIndirect(&f);
    f.lfWeight = FW_BOLD;
    boldfont = CreateFontIndirect(&f);
}

/** @brief "-Embedding" or "/Embedding" in the command line, and what
 *  follows it. @return NULL without */
static LPSTR embedding(LPSTR cmd)
{
    LPSTR p;
    char w[11];
    for (p = cmd; *p; p++) {
        if (*p != '-' && *p != '/')
            continue;
        lstrcpyn(w, p + 1, 10);
        if (!lstrcmpi(w, "Embedding")) {
            for (p += 10; *p == ' '; p++)
                ;
            return p;
        }
    }
    return NULL;
}

/** @brief The file named after -Embedding: the content; with /Link before
 *  or after it a link to it. */
static BOOL open_named(LPSTR p)
{
    static char path[144];
    LPSTR q;
    BOOL link = FALSE;
    lstrcpyn(path, p, sizeof path);
    for (q = path; *q; q++) {
        char w[6];
        lstrcpyn(w, q, 6);
        if (!lstrcmpi(w, "/Link")) {
            lstrcpy(q, q + 5);
            link = TRUE;
            break;
        }
    }
    for (p = path; *p == ' '; p++)
        ;
    for (q = p; *q && *q != ' '; q++)
        ;
    *q = 0;
    return take_file(p, link) && server_open_file(p);
}

static BOOL start(LPSTR cmd)
{
    LPSTR file = embedding(cmd);
    HWND w;
    int minw;
    headh = GetSystemMetrics(SM_CYMENU) + 4 * GetSystemMetrics(SM_CYBORDER);
    w = CreateWindow("AppClass", "", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, 0, CW_USEDEFAULT, 0,
                     0, 0, inst, NULL);
    if (!w)
        return FALSE;
    minw = 2 * GetSystemMetrics(SM_CXFRAME) + leftmin + rightmin + 6;
    SetWindowPos(w, 0, 0, 0, minw + 40, (int)((long)minw * 7 / 18), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    set_title(NULL);
    ole_start();
    if (!server_start() && file) {
        DestroyWindow(w);
        return FALSE;
    }
    new_package();
    if (!file) {
        ShowWindow(w, showcmd);
        UpdateWindow(w);
    } else if (*file && !open_named(file)) {
        server_stop();
        DestroyWindow(w);
        return FALSE;
    }
    return TRUE;
}

int PASCAL WinMain(HINSTANCE h, HINSTANCE prev, LPSTR cmd, int show)
{
    BOOL ok;
    inst = h;
    showcmd = show;
    SetMessageQueue(64);
    cfNative = RegisterClipboardFormat("Native");
    cfOwnerLink = RegisterClipboardFormat("OwnerLink");
    cfObjectLink = RegisterClipboardFormat("ObjectLink");
    cfFileName = RegisterClipboardFormat("FileName");
    fonts();
    accel = LoadAccelerators(inst, MAKEINTRESOURCE(1));
    if (!prev && !classes())
        return 1;
    ok = start(cmd);
    if (ok)
        while (pump())
            ;
    ended = TRUE;
    frame = 0;
    thing_free(&panes[APPEAR].now);
    thing_free(&panes[APPEAR].undo);
    thing_free(&panes[CONTENT].now);
    thing_free(&panes[CONTENT].undo);
    server_stop();
    ole_stop();
    DeleteObject(labelfont);
    DeleteObject(boldfont);
    return !ok;
}
