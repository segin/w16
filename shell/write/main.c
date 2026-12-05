/*
 * main.c - w16 Write: the frame window, files, menus.
 *
 * Observed on Windows 3.1 (WR1 window dump): the frame is class
 * "MSWRITE_MENU", WS_OVERLAPPEDWINDOW | WS_CLIPSIBLINGS, extended style
 * WS_EX_ACCEPTFILES, title "Write - (Untitled)"; its children are two
 * scroll bars, "MSWRITE_PAGEINFO" (the black "Page n" box at the bottom
 * left, 120 pixels wide) and "MSWRITE_DOC" (the text, ex-style accept
 * files), all WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS. The scroll bars
 * overlap the frame's border by one pixel; the horizontal one starts
 * right of the page box. Save As writes [MSWrite] Backup=0|1 to WIN.INI.
 */
#include "write.h"
#include <commdlg.h>
#include <shellapi.h>
/* SHELL.22; not in OpenWatcom's shellapi.h */
int FAR PASCAL ShellAbout(HWND, LPCSTR, LPCSTR, HICON);

HINSTANCE g_hinst;
HWND g_frame, g_pageinfo, g_hscroll, g_vscroll;
char g_path[PATH_MAX_DOS];
BOOL g_backup;
static HACCEL accel;
static int saveFormat = FMT_WRI;
static const char s_frame[] = "MSWRITE_MENU";
static const char s_ini[] = "MSWrite";

/* ---- title ---- */

void set_title(void)
{
    char t[PATH_MAX_DOS + 16], name[PATH_MAX_DOS];
    const char *p, *base;
    load_str(IDS_WRITE, t, sizeof t);
    s_cat(t, " - ", sizeof t);
    if (g_path[0]) {
        for (p = base = g_path; *p; p++)
            if (*p == '\\' || *p == ':')
                base = p + 1;
        s_cpy(name, base, sizeof name);
    } else {
        load_str(IDS_UNTITLED, name, sizeof name);
    }
    s_cat(t, name, sizeof t);
    SetWindowText(g_frame, t);
}

/* ---- layout of the children ---- */

void frame_layout(int cx, int cy)
{
    int sb = GetSystemMetrics(SM_CXVSCROLL), sh = GetSystemMetrics(SM_CYHSCROLL);
    int rh = ruler_height();
    /* observed at 624 x 362: doc 0,0 608x346; page box 0,346 120x17;
       horizontal bar 120,346 489x17; vertical bar 608,-1 17x348; with
       the ruler (WR24): ruler 0,0 608x39, doc 0,36 608x310 */
    if (g_ruler)
        MoveWindow(g_ruler, 0, 0, cx - sb + 1, rh + 3, TRUE);
    MoveWindow(g_docwnd, 0, rh, cx - sb + 1, cy - sh + 1 - rh, TRUE);
    MoveWindow(g_pageinfo, 0, cy - sh + 1, 120, sh, TRUE);
    MoveWindow(g_hscroll, 120, cy - sh + 1, cx - 120 - sb + 2, sh, TRUE);
    MoveWindow(g_vscroll, cx - sb + 1, -1, sb, cy - sh + 3, TRUE);
}

/* ---- files ---- */

static BOOL ask_save(void)
{
    char name[PATH_MAX_DOS];
    int r;
    if (!g_doc.dirty)
        return TRUE;
    if (g_path[0])
        s_cpy(name, g_path, sizeof name);
    else
        load_str(IDS_UNTITLED, name, sizeof name);
    r = msgbox(g_frame, IDS_SAVECHANGES, name, MB_YESNOCANCEL | MB_ICONEXCLAMATION);
    if (r == IDCANCEL)
        return FALSE;
    if (r == IDYES)
        return SendMessage(g_frame, WM_COMMAND, IDM_SAVE, 0) != 0;
    return TRUE;
}

/* g_doc is another document now: the objects, Undo and the view start
   again. While the old objects are let go (their servers may keep OLECLI
   waiting, ole_done) nothing is drawn from the view laid out for the
   old text; the view's reset repaints. */
static void doc_switched(void)
{
    BOOL hold = g_holdPaint;
    g_holdPaint = TRUE;
    ole_init();
    g_holdPaint = hold;
    undo_clear();
    view_reset();
}

static void new_doc(void)
{
    doc_new(&g_doc);
    saveFormat = FMT_WRI;
    g_path[0] = 0;
    set_title();
    doc_switched();
}

/* the convert prompt for files that are not Write's: Convert (IDOK),
   No Conversion (7), Cancel */
BOOL CALLBACK __export ConvertDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_INITDIALOG) {
        char fmt[160], name[160];
        load_str(IDS_CONVERTQ, fmt, sizeof fmt);
        /* "%s\nDo you want to convert..." with the file kind first */
        load_str((WORD)lp, name, sizeof name);
        {
            char out[320], *s, *o = out;
            for (s = fmt; *s && o < out + sizeof out - 1; s++) {
                if (s[0] == '%' && s[1] == 's') {
                    const char *a = name;
                    while (*a && o < out + sizeof out - 1)
                        *o++ = *a++;
                    s++;
                } else {
                    *o++ = *s;
                }
            }
            *o = 0;
            SetDlgItemText(d, 99, out);
        }
        return TRUE;
    }
    if (msg == WM_COMMAND && (wp == IDOK || wp == IDCANCEL || wp == 7)) {
        EndDialog(d, wp);
        return TRUE;
    }
    return FALSE;
}

/* a document being read: the one shown stays whole until it is in (a
   message box or the convert prompt meanwhile repaints the window) */
static DOC loaded;

static BOOL open_path(LPCSTR path)
{
    BOOL isText;
    int r;
    m_set(&loaded, 0, sizeof loaded);
    r = doc_load(&loaded, path, &isText);
    saveFormat = FMT_WRI;
    if (r == LOAD_NOTWRI) {
        FARPROC fp = MakeProcInstance((FARPROC)ConvertDlgProc, g_hinst);
        /* the prompt comes before Write's window is shown, owned by no
           window: placed from the screen's corner (WR8: at 32,12) */
        int a = DialogBoxParam(g_hinst, MAKEINTRESOURCE(IDD_CONVERT),
                               IsWindowVisible(g_frame) ? g_frame : NULL, (DLGPROC)fp,
                               IDS_TEXTDOC);
        FreeProcInstance(fp);
        if (a == IDCANCEL)
            return FALSE;
        r = doc_load_text(&loaded, path);
        saveFormat = FMT_TEXT;
        /* UNVERIFIED: Convert treats the text as OEM (ANSI after) */
    }
    if (r != LOAD_OK) {
        /* the callers make a new document afterwards */
        doc_free(&loaded);
        msgbox(g_frame, r == LOAD_NOFILE ? IDS_NOTFOUNDFILE : r == LOAD_CORRUPT ? IDS_CORRUPT : IDS_NOMEMORY,
               path, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    doc_free(&g_doc);
    g_doc = loaded;
    m_set(&loaded, 0, sizeof loaded);
    {
        OFSTRUCT of;
        if (OpenFile(path, &of, OF_EXIST | OF_READ) != HFILE_ERROR)
            AnsiLower(of.szPathName), s_cpy(g_path, of.szPathName, sizeof g_path);
        else
            s_cpy(g_path, path, sizeof g_path);
        AnsiUpper(g_path);
    }
    set_title();
    doc_switched();
    return TRUE;
}

static char filter[256];

static void make_filter(BOOL save)
{
    static const WORD open_ids[] = { IDS_FLTWRI, IDS_EXTWRI, IDS_FLTDOC, IDS_EXTDOC,
                                     IDS_FLTTXT, IDS_EXTTXT, IDS_FLTALL, 0, 0 };
    static const WORD save_ids[] = { IDS_FLTWRI, IDS_EXTWRI, IDS_FLTDOC, IDS_EXTDOC,
                                     IDS_FLTDOCTXT, IDS_EXTDOC, IDS_FLTTXT, IDS_EXTTXT,
                                     IDS_FLTALL, 0, 0 };
    /* with objects "3.0 Write (*.WRI)" comes second (WR35; WR23 without) */
    static const WORD save30_ids[] = { IDS_FLTWRI, IDS_EXTWRI, IDS_FLTWRI30, IDS_EXTWRI,
                                       IDS_FLTDOC, IDS_EXTDOC, IDS_FLTDOCTXT, IDS_EXTDOC,
                                       IDS_FLTTXT, IDS_EXTTXT, IDS_FLTALL, 0, 0 };
    const WORD *ids = save ? (g_doc.ident == 0xBE32 ? save30_ids : save_ids) : open_ids;
    char *p = filter, s[64];
    int i;
    for (i = 0; ids[i] || ids[i + 1] || i % 2; i++) {
        if (i % 2 == 0) {
            load_str(ids[i], s, sizeof s);
        } else if (ids[i]) {
            s_cpy(s, "*.", sizeof s);
            load_str(ids[i], s + 2, sizeof s - 2);
        } else {
            s_cpy(s, "*.*", sizeof s);
        }
        s_cpy(p, s, (int)(filter + sizeof filter - 1 - p));
        p += s_len(p) + 1;
        if (i % 2 == 1 && !ids[i + 1])
            break;
    }
    *p = 0;
}

/* the Save As hook: the Read Only box becomes "Backup" (observed: control
   410h, "&Backup", an auto check box) */
BOOL CALLBACK __export SaveHook(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{

    if (msg == WM_INITDIALOG) {
        char s[32];
        load_str(IDS_BACKUP, s, sizeof s);
        SetDlgItemText(d, 0x410, s);
        CheckDlgButton(d, 0x410, g_backup);
        /* an untitled document: the name field stays empty (observed,
           WR1; COMMDLG itself would show the filter, "*.wri") */
        if (!((OPENFILENAME FAR *)lp)->lpstrFile[0])
            SetDlgItemText(d, 0x480, "");
        return TRUE;
    }
    if (msg == WM_COMMAND && wp == IDOK)
        g_backup = IsDlgButtonChecked(d, 0x410);
    return FALSE;
}

static int *typeMap;                    /* the type list's formats */

static BOOL file_dialog(BOOL save, char *path)
{
    OPENFILENAME ofn;
    char title[32], ext[4];
    FARPROC hook = NULL;
    BOOL ok;
    make_filter(save);
    load_str(save ? IDS_SAVEASTITLE : IDS_OPENTITLE, title, sizeof title);
    load_str(IDS_EXTWRI, ext, sizeof ext);
    m_set(&ofn, 0, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = g_frame;
    ofn.hInstance = g_hinst;
    ofn.lpstrFilter = filter;
    /* the format the document came in: a converted text file is saved
       as text unless another type is chosen (WR8) */
    {
        static const int fmts[2][5] = { { FMT_WRI, FMT_WORD, FMT_WORDTXT, FMT_TEXT, -1 },
                                         { FMT_WRI, FMT_WRI30, FMT_WORD, FMT_WORDTXT, FMT_TEXT } };
        int k, *f = (int *)fmts[save && g_doc.ident == 0xBE32];
        ofn.nFilterIndex = 1;
        for (k = 0; k < 5; k++)
            if (f[k] == saveFormat)
                ofn.nFilterIndex = k + 1;
        typeMap = f;
    }
    ofn.lpstrFile = path;
    ofn.nMaxFile = PATH_MAX_DOS;
    ofn.lpstrTitle = title;
    ofn.lpstrDefExt = ext;
    if (save) {
        hook = MakeProcInstance((FARPROC)SaveHook, g_hinst);
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_ENABLEHOOK | OFN_PATHMUSTEXIST;
        ofn.lpfnHook = (UINT (CALLBACK *)(HWND, UINT, WPARAM, LPARAM))hook;
        ok = GetSaveFileName(&ofn);
        FreeProcInstance(hook);
        if (ok) {
            saveFormat = ofn.nFilterIndex >= 1 && ofn.nFilterIndex <= 5 &&
                         typeMap[ofn.nFilterIndex - 1] >= 0 ? typeMap[ofn.nFilterIndex - 1] : FMT_WRI;
            WriteProfileString(s_ini, "Backup", g_backup ? "1" : "0");
        }
    } else {
        ofn.Flags = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST;
        ok = GetOpenFileName(&ofn);
    }
    return ok;
}

/* the old file becomes name.BKP (UNVERIFIED: the original's backup
   naming for .WRI); not when the document is saved as that .BKP itself */
static void make_backup(LPCSTR path)
{
    char bkp[PATH_MAX_DOS], from[PATH_MAX_DOS];
    int i, dot = -1;
    OFSTRUCT of;
    s_cpy(bkp, path, sizeof bkp);
    for (i = 0; bkp[i]; i++)
        if (bkp[i] == '.')
            dot = i;
        else if (bkp[i] == '\\')
            dot = -1;
    if (dot >= 0)
        bkp[dot] = 0;
    s_cat(bkp, ".BKP", sizeof bkp);
    OpenFile(path, &of, OF_PARSE);
    s_cpy(from, of.szPathName, sizeof from);
    OpenFile(bkp, &of, OF_PARSE);
    if (!s_icmp(from, of.szPathName))
        return;
    s_cpy(bkp, of.szPathName, sizeof bkp);
    OpenFile(bkp, &of, OF_DELETE);
    /* DOS rename (AH=56h) through the file system: KERNEL has no rename
       call; DOS3Call is the documented way */
    if (OpenFile(from, &of, OF_EXIST) != HFILE_ERROR)
        dos_rename(of.szPathName, bkp);
}

static BOOL save_to(LPCSTR path)
{
    int fmt = saveFormat;
    if (fmt == FMT_WORDTXT)
        fmt = FMT_TEXT;                 /* the text alone (WR23) */
    /* pictures and objects: 3.0 Write leaves out objects, the other
       formats pictures, each after asking (strings 8233, 8234; WR35);
       the old file is kept as the backup only once the save goes ahead */
    if (fmt != FMT_WRI && doc_has_pictures(&g_doc)) {
        DOC c;
        BOOL ok;
        if (msgbox(g_frame, fmt == FMT_WRI30 ? IDS_SAVE30 : IDS_NOPICTURES, NULL,
                   MB_YESNO | MB_ICONEXCLAMATION) != IDYES)
            return FALSE;
        if (!doc_copy(&c, &g_doc)) {
            msgbox(g_frame, IDS_NOMEMORY, NULL, MB_OK | MB_ICONEXCLAMATION);
            return FALSE;
        }
        if (g_backup)
            make_backup(path);
        doc_strip_pictures(&c);
        ok = doc_save(&c, path, fmt == FMT_WRI30 ? FMT_WRI : fmt);
        doc_free(&c);
        if (!ok)
            msgbox(g_frame, IDS_CANTSAVE, path, MB_OK | MB_ICONEXCLAMATION);
        return ok;
    }
    if (fmt == FMT_WRI30)
        fmt = FMT_WRI;
    if (g_backup)
        make_backup(path);
    if (!doc_save(&g_doc, path, fmt)) {
        msgbox(g_frame, IDS_CANTSAVE, path, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    return TRUE;
}

/* ---- commands ---- */

static void about(void)
{
    char t[32];
    load_str(IDS_WRITE, t, sizeof t);
    ShellAbout(g_frame, t, "", LoadIcon(g_hinst, MAKEINTRESOURCE(IDI_WRITE)));
}

static void help(UINT cmd, DWORD data)
{
    char f[16];
    load_str(IDS_HELPFILE, f, sizeof f);
    WinHelp(g_frame, f, cmd, data);
}

static LRESULT command(HWND w, WORD id)
{
    char path[PATH_MAX_DOS];
    /* nothing while OLECLI is waiting for a server (ole.c): the command
       could free what the wait is about */
    if (ole_waiting())
        return 0;
    if (ole_verb(id))                   /* the Edit menu's object verbs */
        return 0;
    /* files are handled with the document, not a running head being
       edited: back to the document first (UNVERIFIED: the original's
       way) */
    if (hf_mode() && (id == IDM_SAVE || id == IDM_SAVEAS || id == IDM_NEW || id == IDM_OPEN ||
                      id == IDM_PRINT || id == IDM_REPAGINATE || id == IDM_EXIT))
        SendMessage(hf_dialog(), WM_COMMAND, IDOK, 0);
    switch (id) {
    case IDM_NEW:
        if (ask_save())
            new_doc();
        break;
    case IDM_OPEN:
        if (!ask_save())
            break;
        path[0] = 0;
        if (file_dialog(FALSE, path)) {
            if (!open_path(path))
                new_doc();
            else
                ole_opened(SW_SHOWNORMAL);
        }
        break;
    case IDM_SAVE:
        if (!g_path[0])
            return command(w, IDM_SAVEAS);
        if (!save_to(g_path))
            return FALSE;
        ole_saved();
        return TRUE;
    case IDM_SAVEAS:
        s_cpy(path, g_path, sizeof path);
        if (!file_dialog(TRUE, path))
            return FALSE;
        if (!save_to(path))
            return FALSE;
        s_cpy(g_path, path, sizeof g_path);
        AnsiUpper(g_path);
        set_title();
        ole_saved();
        return TRUE;
    case IDM_EXIT:
        PostMessage(w, WM_CLOSE, 0, 0);
        break;
    case IDM_REGULAR: case IDM_BOLD: case IDM_ITALIC: case IDM_UNDERLINE:
    case IDM_SUPER: case IDM_SUB: case IDM_REDUCE: case IDM_ENLARGE:
        cmd_char(id);
        break;
    case IDM_FONTS:
        cmd_fonts();
        break;
    case IDM_NORMAL: case IDM_LEFT: case IDM_CENTER: case IDM_RIGHT: case IDM_JUSTIFY:
    case IDM_SINGLE: case IDM_ONEHALF: case IDM_DOUBLE:
        cmd_para(id);
        break;
    case IDM_INDENTS:
        cmd_indents();
        break;
    case IDM_TABS:
        cmd_tabs();
        break;
    case IDM_PAGELAYOUT:
        cmd_pagelayout();
        break;
    case IDM_RULER:
        ruler_toggle();
        break;
    case IDM_HEADER:
    case IDM_FOOTER:
        cmd_header(id == IDM_FOOTER);
        break;
    case IDM_GOTO:
        cmd_goto();
        break;
    case IDM_FIND:
    case IDM_REPLACE:
        cmd_find(id == IDM_REPLACE);
        break;
    case IDM_FINDAGAIN:
        cmd_findagain();
        break;
    case IDM_CUT:
    case IDM_COPY:
        cmd_cut_copy(id == IDM_CUT);
        break;
    case IDM_PASTE:
        cmd_paste();
        break;
    case IDM_HELPF1:                    /* F1 (the original's 62192) */
    case IDM_HELPCONTENTS:
        help(HELP_INDEX, 0);
        break;
    case IDM_HELPSEARCH:
        help(HELP_PARTIALKEY, (DWORD)(LPSTR)"");
        break;
    case IDM_HELPHELP:
        help(HELP_HELPONHELP, 0);
        break;
    case IDM_UNDO:
        cmd_undo();
        break;
    case IDM_PRINT:
        cmd_print();
        break;
    case IDM_PRINTSETUP:
        cmd_printsetup();
        break;
    case IDM_REPAGINATE:
        cmd_repaginate();
        break;
    case IDM_PASTELINK:
        ole_pastelink();
        break;
    case IDM_PASTESPECIAL:
        cmd_pastespecial();
        break;
    case IDM_LINKS:
        cmd_links();
        break;
    case IDM_MOVEPICT:
    case IDM_SIZEPICT:
        view_pict_start(id);
        break;
    case IDM_INSERTOBJ:
        undo_save(IDS_EDITING);
        cmd_insertobj();
        break;
    case IDM_ABOUT:
        about();
        break;
    }
    return 0;
}

LRESULT FAR PASCAL __export FrameWndProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        g_frame = w;
        /* created in this order: the window dump lists the children
           horizontal bar, vertical bar, page box, text (WR1) */
        g_hscroll = CreateWindow("ScrollBar", NULL, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | SBS_HORZ,
                                 0, 0, 0, 0, w, NULL, g_hinst, NULL);
        g_vscroll = CreateWindow("ScrollBar", NULL, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | SBS_VERT,
                                 0, 0, 0, 0, w, NULL, g_hinst, NULL);
        g_pageinfo = CreateWindow("MSWRITE_PAGEINFO", NULL, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                                  0, 0, 0, 0, w, NULL, g_hinst, NULL);
        CreateWindow("MSWRITE_DOC", NULL, WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                     0, 0, 0, 0, w, NULL, g_hinst, NULL);
        SetScrollRange(g_vscroll, SB_CTL, 0, 255, FALSE);  /* WR20 */
        SetScrollRange(g_hscroll, SB_CTL, 0, 100, FALSE);
        DragAcceptFiles(w, TRUE);       /* both have WS_EX_ACCEPTFILES (WR1) */
        DragAcceptFiles(g_docwnd, TRUE);
        return 0;
    case WM_SIZE:
        frame_layout(LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_ERASEBKGND: {
        /* the corner between the scroll bars shows the scroll bar colour
           (WR6, with other colour schemes) */
        RECT r;
        HBRUSH b = CreateSolidBrush(GetSysColor(COLOR_SCROLLBAR));
        GetClientRect(w, &r);
        FillRect((HDC)wp, &r, b);
        DeleteObject(b);
        return 1;
    }
    case WM_SETFOCUS:
        SetFocus(g_docwnd);
        return 0;
    case WM_VSCROLL:
        SendMessage(g_docwnd, WM_VSCROLL, wp, lp);
        return 0;
    case WM_HSCROLL:
        SendMessage(g_docwnd, WM_HSCROLL, wp, lp);
        return 0;
    case WM_INITMENU:
        /* the caret shows when a menu is entered (WR3, w16write: the
           caret that typing left off is there with the menu open) */
        view_caret_menu();
        return 0;
    case WM_INITMENUPOPUP:
        if (!HIWORD(lp))
            menu_update((HMENU)wp);
        return 0;
    case WM_COMMAND:
        return command(w, wp);
    case WM_DROPFILES: {
        char path[PATH_MAX_DOS];
        DragQueryFile((HDROP)wp, 0, path, sizeof path);
        DragFinish((HDROP)wp);
        if (ole_waiting())
            return 0;
        /* as Open: a running head being edited goes back first */
        if (hf_mode())
            SendMessage(hf_dialog(), WM_COMMAND, IDOK, 0);
        if (ask_save() && !open_path(path))
            new_doc();
        return 0;
    }
    case WM_CLOSE:
        if (ole_waiting())
            return 0;
        if (hf_mode())
            SendMessage(hf_dialog(), WM_COMMAND, IDOK, 0);
        if (ask_save())
            DestroyWindow(w);
        return 0;
    case WM_QUERYENDSESSION:
        if (ole_waiting())
            return FALSE;
        /* the document with its running heads is what is asked about */
        if (hf_mode())
            SendMessage(hf_dialog(), WM_COMMAND, IDOK, 0);
        return ask_save();
    case WM_DEVMODECHANGE:              /* a printer's settings (Control Panel) */
        view_fonts_changed();
        return 0;
    case WM_USER + 1:                   /* ole.c: an object changed */
        ole_notify(wp, lp);
        return 0;
    case WM_DESTROY:
        ole_done();
        ruler_done();
        help(HELP_QUIT, 0);             /* with WRITE.HLP named (WR11) */
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

int PASCAL WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show)
{
    MSG m;
    char path[PATH_MAX_DOS];
    int i;
    g_hinst = hi;
    if (!prev) {
        WNDCLASS wc;
        m_set(&wc, 0, sizeof wc);
        /* CS_BYTEALIGNCLIENT, as 3.1's own frames (Program Manager's:
           GCW_STYLE 1000h): the client area and the menu bar on 8-pixel
           boundaries; observed here as the first window at (4, 0) */
        wc.style = CS_BYTEALIGNCLIENT | CS_OWNDC | CS_HREDRAW | CS_VREDRAW;   /* 1023h (WR14) */
        wc.lpfnWndProc = FrameWndProc;
        wc.hInstance = hi;
        wc.hIcon = LoadIcon(hi, MAKEINTRESOURCE(IDI_WRITE));
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);      /* the class's (WR14: 6) */
        wc.lpszMenuName = "MW_MENU";
        wc.lpszClassName = s_frame;
        if (!RegisterClass(&wc) || !view_register(hi) || !ruler_register(hi))
            return 0;
    }
    g_backup = GetProfileInt(s_ini, "Backup", 0) != 0;
    accel = LoadAccelerators(hi, "MW_ACCTB");
    doc_new(&g_doc);
    CreateWindow(s_frame, "", WS_OVERLAPPEDWINDOW | WS_CLIPSIBLINGS,
                 CW_USEDEFAULT, 0, CW_USEDEFAULT, 0, NULL, NULL, hi, NULL);
    if (!g_frame)
        return 0;
    for (i = 0; cmd[i] == ' '; i++)
        ;
    s_cpy(path, cmd + i, sizeof path);
    for (i = s_len(path); i > 0 && path[i - 1] == ' '; i--)
        path[i - 1] = 0;
    if (path[0]) {
        if (!open_path(path))
            new_doc();
    } else {
        new_doc();
    }
    /* a document's links are asked about before the window shows (WR33) */
    if (path[0])
        ole_opened(show);
    ShowWindow(g_frame, show);
    UpdateWindow(g_frame);
    view_caret_now();
    while (GetMessage(&m, NULL, 0, 0)) {
        /* Ctrl+B, I, U, Z, X, C, V are character accelerators, but a
           character without Ctrl down is typed: Tab is 09h like Ctrl+I
           (observed: a Tab posted as WM_CHAR is a tab, WR4). The
           accelerators come before the Find dialog's keys: F1 there asks
           for Help (WR11; UNVERIFIED for the other keys) */
        if (!(m.message == WM_CHAR && m.wParam < ' ' && GetKeyState(VK_CONTROL) >= 0) &&
            TranslateAccelerator(g_frame, accel, &m))
            continue;
        if (find_dialog() && IsDialogMessage(find_dialog(), &m))
            continue;
        if (hf_dialog() && IsDialogMessage(hf_dialog(), &m))
            continue;
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    doc_free(&g_doc);
    return m.wParam;
}
