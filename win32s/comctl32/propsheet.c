/*
 * propsheet.c - w16's COMCTL32: property sheets (PropertySheetA,
 * CreatePropertySheetPageA, DestroyPropertySheetPage). As 3.1's Win32s
 * makes one (W32PS): a dialog at 0,0 of the caption the header gives,
 * popup (16 pixels in from its owner's top left, if it has one), caption,
 * system menu, modal frame, MS Sans Serif 8 (DS_SETFONT,
 * DS_3DLOOK, DS_CONTEXTHELP); in its client, in dialog units of that font
 * (MapDialogRect), a tab control (ID 3020h) 4 in, a tab a page, each
 * page's title its template's caption (or PSP_USETITLE's); the page area
 * the largest page and at least 212 by 114, 2 pixels inside the tab
 * control's display area at the sides and bottom, at its top; below, 4 from the client's right and bottom
 * edges and 4 apart, the buttons, 50 by 14: OK (default), Cancel, Apply
 * (3021h, disabled until PSM_CHANGED; none with PSH_NOAPPLYNOW) and a Help
 * (9) hidden unless PSH_HASHELP. Pages are created when first shown, as
 * children (their caption and disabled state dropped), WM_INITDIALOG's
 * lParam the sheet's copy of their PROPSHEETPAGE; they get PSN_SETACTIVE
 * and PSN_KILLACTIVE as they come and go, PSN_APPLY on OK and Apply,
 * PSN_RESET on Cancel. Win32s's structures are the first versions: a
 * header and a page are 40 bytes, and an array of pages steps by each
 * one's dwSize.
 */
#include "cci.h"

#define MINCX 212
#define MINCY 114
#define IDAPPLY 0x3021
#define IDTAB 0x3020
#define IDHELP_ 9
#define PSP_SIZE 40                     /* (the first version's PROPSHEETPAGE) */

typedef struct PSP {
    BYTE data[PSP_SIZE];                /* the PROPSHEETPAGEA as given (first version) */
    BYTE *extra;                        /* (and any bytes past them) */
    DWORD size;
} PSP;

#define PG(p) ((PROPSHEETPAGEA *)(p)->data)

typedef struct {
    PSP *page;
    HWND h;
    int own;                            /* (made by the sheet from a PROPSHEETPAGE array) */
} PAGE;

typedef struct {
    PAGE pages[64];
    int n, cur;
    DWORD flags;
    HWND tab;
    RECT area;                          /* the pages' place, in the sheet's client */
    int changed, result, done;
    HINSTANCE inst;
    PFNPROPSHEETCALLBACK cb;
    HFONT font;                         /* the dialog font at normal weight */
} SHEET;

/* The pages' dialog procedures, wrapped: what the application's leaves,
   the colours the sheet's are (the face colour behind the page and its
   static texts and buttons: 3.1's Win32s, W32PS, where a plain 32-bit
   dialog of the same template is white). */
#define MAXPG 128
static struct {
    HWND h;
    DLGPROC proc;
} pgs[MAXPG];
static DLGPROC pg_pending;              /* (the procedure until WM_INITDIALOG names its window) */

static DLGPROC pg_proc_of(HWND h)
{
    int i;
    for (i = 0; i < MAXPG; i++)
        if (pgs[i].h == h)
            return pgs[i].proc;
    return 0;
}

static BOOL face_colour(UINT m, WPARAM w, BOOL *r)
{
    if (m != WM_CTLCOLORDLG && m != WM_CTLCOLORSTATIC && m != WM_CTLCOLORBTN && m != WM_CTLCOLORMSGBOX)
        return FALSE;
    SetBkColor((HDC)w, GetSysColor(COLOR_BTNFACE));
    SetTextColor((HDC)w, GetSysColor(COLOR_BTNTEXT));
    *r = (BOOL)GetSysColorBrush(COLOR_BTNFACE);
    return TRUE;
}

static BOOL CALLBACK page_wrap(HWND h, UINT m, WPARAM w, LPARAM l)
{
    DLGPROC p = pg_proc_of(h);
    BOOL r;
    int i;
    if (!p && pg_pending) {
        for (i = 0; i < MAXPG && pgs[i].h; i++)
            ;
        if (i < MAXPG) {
            pgs[i].h = h;
            pgs[i].proc = pg_pending;
        }
        p = pg_pending;
        pg_pending = 0;
    }
    r = p ? p(h, m, w, l) : FALSE;
    if (m == WM_NCDESTROY)
        for (i = 0; i < MAXPG; i++)
            if (pgs[i].h == h)
                pgs[i].h = 0;
    if (!r)
        face_colour(m, w, &r);
    return r;
}

static BOOL CALLBACK set_font(HWND c, LPARAM f)
{
    SendMessageA(c, WM_SETFONT, (WPARAM)f, 0);
    return TRUE;
}

/* (the sheet's state in its DWL_USER: the dialog is COMCTL32's own, and
   3.1's window properties hold only 16 bits) */

/* ---- pages ---- */

HPROPSHEETPAGE WINAPI CreatePropertySheetPageA(LPCPROPSHEETPAGEA in)
{
    PSP *p;
    DWORD n;
    if (!in)
        return 0;                       /* (3.1's Win32s: 0, no error, W32ALL) */
    n = in->dwSize < PSP_SIZE ? PSP_SIZE : in->dwSize;
    p = (PSP *)cc_alloc(sizeof *p);
    if (!p)
        return 0;
    CopyMemory(p->data, in, in->dwSize < PSP_SIZE ? in->dwSize : PSP_SIZE);
    p->size = n;
    if (n > PSP_SIZE) {
        p->extra = (BYTE *)cc_alloc(n);     /* (the whole, so lParam users see all) */
        if (p->extra)
            CopyMemory(p->extra, in, n);
    }
    if ((PG(p)->dwFlags & PSP_USECALLBACK) && PG(p)->pfnCallback)
        PG(p)->pfnCallback(0, PSPCB_CREATE, (LPPROPSHEETPAGEA)(p->extra ? p->extra : p->data));
    return (HPROPSHEETPAGE)p;
}

BOOL WINAPI DestroyPropertySheetPage(HPROPSHEETPAGE h)
{
    PSP *p = (PSP *)h;
    if (!p)
        return FALSE;
    if ((PG(p)->dwFlags & PSP_USECALLBACK) && PG(p)->pfnCallback)
        PG(p)->pfnCallback(0, PSPCB_RELEASE, (LPPROPSHEETPAGEA)(p->extra ? p->extra : p->data));
    cc_free(p->extra);
    cc_free(p);
    return TRUE;
}

static LPPROPSHEETPAGEA page_struct(PSP *p)
{
    return (LPPROPSHEETPAGEA)(p->extra ? p->extra : p->data);
}

static const DLGTEMPLATE *page_template(PSP *p)
{
    PROPSHEETPAGEA *g = PG(p);
    HRSRC r;
    HGLOBAL m;
    if (g->dwFlags & PSP_DLGINDIRECT)
        return (const DLGTEMPLATE *)g->pResource;
    r = FindResourceA(g->hInstance, g->pszTemplate, (LPCSTR)RT_DIALOG);
    m = r ? LoadResource(g->hInstance, r) : 0;
    return m ? (const DLGTEMPLATE *)LockResource(m) : 0;
}

/* a template's caption: after the menu and class (each 0, FFFF+ordinal
   or a string) */
static const WORD *skip_sz(const WORD *p)
{
    if (*p == 0xFFFF)
        return p + 2;
    while (*p++)
        ;
    return p;
}

static void page_title(PSP *p, char *out, int n)
{
    PROPSHEETPAGEA *g = PG(p);
    const DLGTEMPLATE *t;
    const WORD *w;
    int k = 0;
    out[0] = 0;
    if (g->dwFlags & PSP_USETITLE) {
        if (HIWORD((DWORD)g->pszTitle))
            lstrcpynA(out, g->pszTitle, n);
        else
            LoadStringA(g->hInstance, LOWORD((DWORD)g->pszTitle), out, n);
        return;
    }
    t = page_template(p);
    if (!t)
        return;
    w = skip_sz(skip_sz((const WORD *)(t + 1)));
    while (*w && k < n - 1)
        out[k++] = (char)*w++;
    out[k] = 0;
}

/* ---- the sheet ---- */

static LRESULT notify(SHEET *s, HWND sheet, int i, UINT code)
{
    PSHNOTIFY nm;
    if (i < 0 || i >= s->n || !s->pages[i].h)
        return 0;
    nm.hdr.hwndFrom = sheet;
    nm.hdr.idFrom = 0;
    nm.hdr.code = code;
    nm.lParam = 0;
    SetWindowLongA(s->pages[i].h, DWL_MSGRESULT, 0);
    SendMessageA(s->pages[i].h, WM_NOTIFY, 0, (LPARAM)&nm);
    return GetWindowLongA(s->pages[i].h, DWL_MSGRESULT);
}

static HWND make_page(SHEET *s, HWND sheet, int i)
{
    PSP *p = s->pages[i].page;
    const DLGTEMPLATE *t = page_template(p);
    HWND h;
    LONG st;
    if (!t)
        return 0;
    pg_pending = PG(p)->pfnDlgProc;
    h = CreateDialogIndirectParamA(PG(p)->hInstance, t, sheet, page_wrap, (LPARAM)page_struct(p));
    pg_pending = 0;
    if (!h)
        return 0;
    /* its controls in the sheet's normal-weight font (3.1's Win32s) */
    if (s->font)
        EnumChildWindows(h, set_font, (LPARAM)s->font);
    st = GetWindowLongA(h, GWL_STYLE);
    st = (st & ~(WS_POPUP | WS_CAPTION | WS_DISABLED | WS_THICKFRAME | DS_MODALFRAME)) | WS_CHILD;
    SetWindowLongA(h, GWL_STYLE, st);
    SetWindowLongA(h, GWL_EXSTYLE, GetWindowLongA(h, GWL_EXSTYLE) | WS_EX_CONTROLPARENT);
    if (GetParent(h) != sheet)
        SetParent(h, sheet);
    SetWindowPos(h, HWND_TOP, s->area.left, s->area.top, s->area.right - s->area.left,
                 s->area.bottom - s->area.top, SWP_NOACTIVATE | SWP_FRAMECHANGED);
    s->pages[i].h = h;
    return h;
}

static BOOL set_page(SHEET *s, HWND sheet, int i)
{
    HWND h;
    if (i < 0 || i >= s->n)
        return FALSE;
    if (i == s->cur)
        return TRUE;
    if (s->cur >= 0 && notify(s, sheet, s->cur, PSN_KILLACTIVE))
        return FALSE;                   /* (the page keeps the focus) */
    h = s->pages[i].h ? s->pages[i].h : make_page(s, sheet, i);
    if (!h)
        return FALSE;
    if (s->cur >= 0 && s->pages[s->cur].h)
        ShowWindow(s->pages[s->cur].h, SW_HIDE);
    s->cur = i;
    SendMessageA(s->tab, TCM_SETCURSEL, i, 0);
    notify(s, sheet, i, PSN_SETACTIVE);
    ShowWindow(h, SW_SHOW);
    {
        HWND help = GetDlgItem(sheet, IDHELP_);
        if (help && (s->flags & PSH_HASHELP))
            EnableWindow(help, (PG(s->pages[i].page)->dwFlags & PSP_HASHELP) != 0);
    }
    return TRUE;
}

static BOOL apply(SHEET *s, HWND sheet)
{
    int i;
    if (s->cur >= 0 && notify(s, sheet, s->cur, PSN_KILLACTIVE))
        return FALSE;
    for (i = 0; i < s->n; i++)
        if (s->pages[i].h && notify(s, sheet, i, PSN_APPLY) == PSNRET_INVALID_NOCHANGEPAGE) {
            set_page(s, sheet, i);
            return FALSE;
        }
    s->changed = 0;
    s->result = 1;
    EnableWindow(GetDlgItem(sheet, IDAPPLY), FALSE);
    return TRUE;
}

static void finish(SHEET *s, HWND sheet)
{
    int i;
    s->done = 1;
    for (i = 0; i < s->n; i++)
        if (s->pages[i].h)
            ShowWindow(s->pages[i].h, SW_HIDE);
    s->cur = -1;
    if (!(s->flags & PSH_MODELESS))
        ShowWindow(sheet, SW_HIDE);
}

static void layout(SHEET *s, HWND sheet)
{
    RECT u, t, c, w;
    int i, cx = MINCX, cy = MINCY, bw, bh, gx, gy, x;
    HFONT f = (HFONT)SendMessageA(sheet, WM_GETFONT, 0, 0);
    LOGFONTA lf;
    static const int ids[3] = { IDOK, IDCANCEL, IDAPPLY };
    static const char *const names[3] = { "OK", "Cancel", "&Apply" };
    if (f && GetObjectA(f, sizeof lf, &lf)) {
        lf.lfWeight = FW_NORMAL;
        s->font = CreateFontIndirectA(&lf);
    }
    if (s->font)
        f = s->font;
    for (i = 0; i < s->n; i++) {
        const DLGTEMPLATE *tp = page_template(s->pages[i].page);
        if (tp && tp->cx > cx)
            cx = tp->cx;
        if (tp && tp->cy > cy)
            cy = tp->cy;
    }
    /* the page area and the margins, in pixels of the sheet's font */
    SetRect(&u, 0, 0, cx, cy);
    MapDialogRect(sheet, &u);
    SetRect(&t, 4, 4, 50, 14);
    MapDialogRect(sheet, &t);
    gx = t.left;
    gy = t.top;
    bw = t.right;
    bh = t.bottom;
    s->tab = CreateWindowExA(0, WC_TABCONTROLA, NULL,
                             WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_GROUP | WS_TABSTOP | TCS_MULTILINE,
                             0, 0, 0, 0, sheet, (HMENU)IDTAB, cc_inst, NULL);
    SendMessageA(s->tab, WM_SETFONT, (WPARAM)f, 0);
    for (i = 0; i < s->n; i++) {
        TCITEMA ti;
        char title[128];
        page_title(s->pages[i].page, title, sizeof title);
        ti.mask = TCIF_TEXT;
        ti.pszText = title;
        SendMessageA(s->tab, TCM_INSERTITEMA, i, (LPARAM)&ti);
    }
    /* the tab control round the page area: 2 pixels about its display
       area left, right and below, none above (3.1's Win32s, W32PS) */
    t = u;
    t.left -= 2;
    t.right += 2;
    t.bottom += 2;
    SendMessageA(s->tab, TCM_ADJUSTRECT, TRUE, (LPARAM)&t);
    OffsetRect(&u, gx - t.left, gy - t.top);
    OffsetRect(&t, gx - t.left, gy - t.top);
    s->area = u;
    MoveWindow(s->tab, t.left, t.top, t.right - t.left, t.bottom - t.top, FALSE);
    /* the client: the tab control, a margin, and a row of buttons with
       margins above and below (14 + 2 x 4 units) */
    SetRect(&c, 0, 0, 4 + 14 + 4, 4 + 14 + 4);
    MapDialogRect(sheet, &c);
    c.right = t.right + gx;
    c.bottom = t.bottom + c.bottom;
    w = c;
    AdjustWindowRectEx(&w, GetWindowLongA(sheet, GWL_STYLE), FALSE, GetWindowLongA(sheet, GWL_EXSTYLE));
    SetWindowPos(sheet, 0, 0, 0, w.right - w.left, w.bottom - w.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    /* the buttons, placed in dialog units from the client's right and
       bottom (3.1's Win32s: its pixels rounded to units first) */
    {
        RECT unit;
        int ux, uy, k = 0;
        SetRect(&unit, 0, 0, 4, 8);
        MapDialogRect(sheet, &unit);    /* (pixels for 4 units across, 8 down: the base units) */
        ux = MulDiv(c.right, 4, unit.right);
        uy = MulDiv(c.bottom, 8, unit.bottom);
        x = ux - 4 - 50;
        /* OK, Cancel and Apply created in that order, from the right
           edge back (3.1's Win32s: its children OK, Cancel, Apply, Help,
           then the tab control; OK and Help start groups) */
        {
            int m = (s->flags & PSH_NOAPPLYNOW) ? 2 : 3;
            k = m - 1;
        }
        for (i = 0; i < 3; i++) {
            RECT b;
            HWND bt;
            if (ids[i] == IDAPPLY && (s->flags & PSH_NOAPPLYNOW))
                continue;
            SetRect(&b, x - k * 54, uy - 4 - 14, 50, 14);
            MapDialogRect(sheet, &b);
            bt = CreateWindowExA(0, "BUTTON", names[i],
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | (ids[i] == IDOK ? WS_GROUP : 0) |
                                 (ids[i] == IDOK ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
                                 b.left, b.top, b.right, b.bottom, sheet, (HMENU)ids[i], cc_inst, NULL);
            SendMessageA(bt, WM_SETFONT, (WPARAM)f, 0);
            if (ids[i] == IDAPPLY)
                EnableWindow(bt, FALSE);
            k--;
        }
        {
            RECT b;
            HWND bt;
            /* Help: hidden unless PSH_HASHELP, at 166,122 units whatever
               the sheet's size (3.1's Win32s, W32OD: 291,198 pixels; UNVERIFIED
               for other sizes), "Help" without a mnemonic */
            SetRect(&b, 166, 122, 50, 14);
            MapDialogRect(sheet, &b);
            bt = CreateWindowExA(0, "BUTTON", "Help", WS_CHILD | WS_GROUP | WS_TABSTOP | BS_PUSHBUTTON |
                                 ((s->flags & PSH_HASHELP) ? WS_VISIBLE : 0),
                                 b.left, b.top, b.right, b.bottom, sheet, (HMENU)IDHELP_, cc_inst, NULL);
            SendMessageA(bt, WM_SETFONT, (WPARAM)f, 0);
        }
        /* the tab control after the buttons */
        SetWindowPos(s->tab, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        (void)gy;
        (void)bw;
        (void)bh;
    }
}

static void close_sheet(SHEET *s, HWND sheet, int ok)
{
    int i;
    if (ok) {
        if (!apply(s, sheet))
            return;
    } else {
        for (i = 0; i < s->n; i++)
            if (s->pages[i].h)
                notify(s, sheet, i, PSN_RESET);
    }
    finish(s, sheet);
}

static BOOL CALLBACK sheet_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    SHEET *s = (SHEET *)GetWindowLongA(h, DWL_USER);
    int i;
    switch (m) {
    case WM_INITDIALOG:
        s = (SHEET *)l;
        SetWindowLongA(h, DWL_USER, (LONG)s);
        layout(s, h);
        return FALSE;
    case WM_NCDESTROY:
        if (s) {
            for (i = 0; i < s->n; i++)
                if (s->pages[i].own)
                    DestroyPropertySheetPage((HPROPSHEETPAGE)s->pages[i].page);
            SetWindowLongA(h, DWL_USER, 0);
            if (s->font)
                DeleteObject(s->font);
            cc_free(s);
        }
        return FALSE;
    }
    if (!s)
        return FALSE;
    if (m == WM_CTLCOLORDLG) {          /* (its own background only: its buttons' corners
                                           keep the default white, 3.1's Win32s) */
        BOOL r;
        face_colour(m, w, &r);
        return r;
    }
    switch (m) {
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDOK:
            close_sheet(s, h, 1);
            return TRUE;
        case IDCANCEL:
            close_sheet(s, h, 0);
            return TRUE;
        case IDAPPLY:
            apply(s, h);
            return TRUE;
        case IDHELP_:
            notify(s, h, s->cur, PSN_HELP);
            return TRUE;
        }
        return FALSE;
    case WM_CLOSE:
        close_sheet(s, h, 0);
        return TRUE;
    case WM_NOTIFY: {
        NMHDR *n = (NMHDR *)l;
        if (n->hwndFrom == s->tab) {
            if (n->code == TCN_SELCHANGING) {
                int ok = s->cur < 0 || !notify(s, h, s->cur, PSN_KILLACTIVE);
                SetWindowLongA(h, DWL_MSGRESULT, !ok);
                return TRUE;
            }
            if (n->code == TCN_SELCHANGE) {
                int to = (int)SendMessageA(s->tab, TCM_GETCURSEL, 0, 0), from = s->cur;
                HWND ph;
                if (to == from)
                    return TRUE;
                /* (PSN_KILLACTIVE went at TCN_SELCHANGING) */
                ph = s->pages[to].h ? s->pages[to].h : make_page(s, h, to);
                if (!ph) {
                    SendMessageA(s->tab, TCM_SETCURSEL, from, 0);
                    return TRUE;
                }
                if (from >= 0 && s->pages[from].h)
                    ShowWindow(s->pages[from].h, SW_HIDE);
                s->cur = to;
                notify(s, h, to, PSN_SETACTIVE);
                ShowWindow(ph, SW_SHOW);
                return TRUE;
            }
        }
        return FALSE;
    }
    case PSM_SETCURSEL: {
        int to = (int)w;
        if (l)
            for (to = 0; to < s->n && (LPARAM)s->pages[to].page != l; to++)
                ;
        SetWindowLongA(h, DWL_MSGRESULT, set_page(s, h, to));
        return TRUE;
    }
    case PSM_GETCURRENTPAGEHWND:
        SetWindowLongA(h, DWL_MSGRESULT, s->cur >= 0 && !s->done ? (LONG)s->pages[s->cur].h : 0);
        return TRUE;
    case PSM_GETTABCONTROL:
        SetWindowLongA(h, DWL_MSGRESULT, (LONG)s->tab);
        return TRUE;
    case PSM_CHANGED:
        s->changed = 1;
        EnableWindow(GetDlgItem(h, IDAPPLY), TRUE);
        SetWindowLongA(h, DWL_MSGRESULT, 0);
        return TRUE;
    case PSM_UNCHANGED:
        s->changed = 0;
        EnableWindow(GetDlgItem(h, IDAPPLY), FALSE);
        return TRUE;
    case PSM_APPLY:
        SetWindowLongA(h, DWL_MSGRESULT, apply(s, h));
        return TRUE;
    case PSM_PRESSBUTTON: {
        static const int b[] = { 0, 0, 0, IDOK, IDAPPLY, IDCANCEL, IDHELP_ };  /* PSBTN_* */
        if ((int)w >= PSBTN_OK && (int)w <= PSBTN_HELP)
            PostMessageA(h, WM_COMMAND, MAKEWPARAM(b[w], BN_CLICKED), (LPARAM)GetDlgItem(h, b[w]));
        return TRUE;
    }
    case PSM_CANCELTOCLOSE:
        SetDlgItemTextA(h, IDCANCEL, "Close");
        EnableWindow(GetDlgItem(h, IDOK), FALSE);
        return TRUE;
    case PSM_SETTITLEA: {
        char t[256];
        if (HIWORD(l))
            lstrcpynA(t, (const char *)l, sizeof t - 16);
        else
            LoadStringA(s->inst, LOWORD(l), t, sizeof t - 16);
        SetWindowTextA(h, t);
        return TRUE;
    }
    case PSM_QUERYSIBLINGS: {
        LRESULT r = 0;
        for (i = 0; i < s->n && !r; i++)
            if (s->pages[i].h)
                r = SendMessageA(s->pages[i].h, PSM_QUERYSIBLINGS, w, l);
        SetWindowLongA(h, DWL_MSGRESULT, r);
        return TRUE;
    }
    case PSM_ADDPAGE: {
        TCITEMA ti;
        char title[128];
        if (!l || s->n >= 64) {
            SetWindowLongA(h, DWL_MSGRESULT, FALSE);
            return TRUE;
        }
        s->pages[s->n].page = (PSP *)l;
        s->pages[s->n].h = 0;
        s->pages[s->n].own = 0;
        page_title((PSP *)l, title, sizeof title);
        ti.mask = TCIF_TEXT;
        ti.pszText = title;
        SendMessageA(s->tab, TCM_INSERTITEMA, s->n, (LPARAM)&ti);
        s->n++;
        SetWindowLongA(h, DWL_MSGRESULT, TRUE);
        return TRUE;
    }
    case PSM_REMOVEPAGE: {
        int k = (int)w;
        if (l)
            for (k = 0; k < s->n && (LPARAM)s->pages[k].page != l; k++)
                ;
        if (k < 0 || k >= s->n)
            return TRUE;
        if (k == s->cur)
            set_page(s, h, k ? k - 1 : (s->n > 1 ? 1 : -1));
        if (s->pages[k].h)
            DestroyWindow(s->pages[k].h);
        if (s->pages[k].own)
            DestroyPropertySheetPage((HPROPSHEETPAGE)s->pages[k].page);
        SendMessageA(s->tab, TCM_DELETEITEM, k, 0);
        for (i = k; i < s->n - 1; i++)
            s->pages[i] = s->pages[i + 1];
        s->n--;
        if (s->cur > k)
            s->cur--;
        return TRUE;
    }
    case PSM_RESTARTWINDOWS:
        s->result = ID_PSRESTARTWINDOWS;
        return TRUE;
    case PSM_REBOOTSYSTEM:
        s->result = ID_PSREBOOTSYSTEM;
        return TRUE;
    case PSM_ISDIALOGMESSAGE: {
        MSG *msg = (MSG *)l;
        BOOL r = FALSE;
        if (msg && (msg->hwnd == h || IsChild(h, msg->hwnd))) {
            /* Ctrl+Tab and Ctrl+Shift+Tab step the pages */
            if (msg->message == WM_KEYDOWN && msg->wParam == VK_TAB && GetKeyState(VK_CONTROL) < 0) {
                int to = s->cur + (GetKeyState(VK_SHIFT) < 0 ? -1 : 1);
                set_page(s, h, (to + s->n) % s->n);
                r = TRUE;
            } else
                r = IsDialogMessageA(h, msg);
        }
        SetWindowLongA(h, DWL_MSGRESULT, r);
        return TRUE;
    }
    case PSM_SETWIZBUTTONS:
    case PSM_SETFINISHTEXTA:
        return TRUE;
    }
    return FALSE;
}

/* the sheet's own template: no controls, MS Sans Serif 8 */
static WORD *put_w(WORD *p, const char *s)
{
    do
        *p++ = (WORD)(BYTE)*s;
    while (*s++);
    return p;
}

INT_PTR WINAPI PropertySheetA(LPCPROPSHEETHEADERA hd)
{
    SHEET *s;
    WORD tpl[300], *p;
    DLGTEMPLATE *t;
    HWND h, owner;
    char cap[256];
    int i, start;
    INT_PTR r;
    if (!hd)
        return -1;                      /* (3.1's Win32s: -1, W32ALL) */
    s = (SHEET *)cc_alloc(sizeof *s);
    if (!s)
        return -1;
    s->flags = hd->dwFlags;
    s->inst = hd->hInstance;
    s->cur = -1;
    s->cb = (hd->dwFlags & PSH_USECALLBACK) ? hd->pfnCallback : 0;
    {
        const BYTE *b = (const BYTE *)hd->ppsp;
        for (i = 0; i < (int)hd->nPages && s->n < 64; i++) {
            PSP *pg;
            if (hd->dwFlags & PSH_PROPSHEETPAGE) {
                /* (the array steps by each page's own size) */
                pg = (PSP *)CreatePropertySheetPageA((LPCPROPSHEETPAGEA)b);
                b += ((const PROPSHEETPAGEA *)b)->dwSize;
            } else
                pg = (PSP *)hd->phpage[i];
            if (!pg)
                continue;               /* (a page that failed is left out) */
            s->pages[s->n].page = pg;
            s->pages[s->n].own = (hd->dwFlags & PSH_PROPSHEETPAGE) != 0;
            s->n++;
        }
    }
    cap[0] = 0;
    if (HIWORD((DWORD)hd->pszCaption))
        lstrcpynA(cap, hd->pszCaption, sizeof cap);
    else if (hd->pszCaption)
        LoadStringA(hd->hInstance, LOWORD((DWORD)hd->pszCaption), cap, sizeof cap);
    /* (PSH_PROPTITLE: "Properties for ..." UNVERIFIED on 3.1) */
    if (hd->dwFlags & PSH_PROPTITLE) {
        char t2[256];
        wsprintfA(t2, "Properties for %s", cap);
        lstrcpynA(cap, t2, sizeof cap);
    }
    t = (DLGTEMPLATE *)(((DWORD)tpl + 3) & ~3UL);
    t->style = WS_POPUP | WS_CLIPSIBLINGS | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT | DS_3DLOOK |
               DS_CONTEXTHELP;
    t->dwExtendedStyle = 0;
    t->cdit = 0;
    t->x = t->y = 0;
    t->cx = t->cy = 0;
    p = (WORD *)(t + 1);
    *p++ = 0;
    *p++ = 0;
    *p++ = 0;                           /* (the caption set below: it may be long) */
    *p++ = 8;
    put_w(p, "MS Sans Serif");
    if (s->cb)
        s->cb(0, PSCB_PRECREATE, (LPARAM)t);
    owner = hd->hwndParent;
    h = CreateDialogIndirectParamA(cc_inst, t, owner, sheet_proc, (LPARAM)s);
    if (!h) {
        for (i = 0; i < s->n; i++)
            if (s->pages[i].own)
                DestroyPropertySheetPage((HPROPSHEETPAGE)s->pages[i].page);
        cc_free(s);
        return -1;
    }
    SetWindowTextA(h, cap);
    /* with an owner, 16 pixels in from its top left (3.1's Win32s: W32OD's
       owner at 0,0 gives 16,16; W32PS's sheet without one is at 0,0;
       UNVERIFIED the rule beyond those) */
    if (owner && IsWindow(owner)) {
        RECT orc;
        GetWindowRect(owner, &orc);
        SetWindowPos(h, 0, orc.left + 16, orc.top + 16, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (hd->dwFlags & (PSH_USEHICON | PSH_USEICONID)) {
        HICON ic = (hd->dwFlags & PSH_USEHICON) ? hd->hIcon : LoadIconA(hd->hInstance, hd->pszIcon);
        if (ic)
            SendMessageA(h, WM_SETICON, 0, (LPARAM)ic);
    }
    start = (hd->dwFlags & PSH_USEPSTARTPAGE) ? 0 : (int)hd->nStartPage;
    if (start < 0 || start >= s->n)
        start = 0;
    set_page(s, h, start);
    if (s->cb)
        s->cb(h, PSCB_INITIALIZED, 0);
    ShowWindow(h, SW_SHOW);
    if (s->cur >= 0 && s->pages[s->cur].h) {
        HWND f = GetNextDlgTabItem(s->pages[s->cur].h, NULL, FALSE);
        SetFocus(f ? f : s->tab);
    }
    if (hd->dwFlags & PSH_MODELESS)
        return (INT_PTR)h;
    /* modal: the owner disabled, a loop of our own until OK or Cancel */
    if (owner)
        EnableWindow(owner, FALSE);
    while (!s->done) {
        MSG msg;
        if (!GetMessageA(&msg, NULL, 0, 0)) {
            PostQuitMessage((int)msg.wParam);
            break;
        }
        if (!PropSheet_IsDialogMessage(h, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    r = s->result;
    if (owner) {
        EnableWindow(owner, TRUE);
        SetActiveWindow(owner);
    }
    DestroyWindow(h);
    return r;
}

/* the W forms: Win32s's are stubs (W32ALL on 3.1: 0 and -1, last error 78h) */
HPROPSHEETPAGE WINAPI CreatePropertySheetPageW(LPCPROPSHEETPAGEW in)
{
    (void)in;
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return 0;
}

INT_PTR WINAPI PropertySheetW(LPCPROPSHEETHEADERW hd)
{
    (void)hd;
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
    return -1;
}
