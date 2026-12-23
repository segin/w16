/**
 * @file clipsrv.c
 * @brief CLIPSRV.EXE, the ClipBook Server of Windows for Workgroups: keeps
 *        clipboard contents as named pages and gives them to DDE clients,
 *        the ClipBook Viewer among them (ARCHITECTURE.md 15.19).
 *
 * A page is a file CBKnnnn.CLP in the Windows directory and a line of
 * SYSTEM.INI [ClipShares], FILE=NAME; the name's first letter says whether
 * it is shared: '$' it is, '*' not. Clients talk to the service ClipSrv,
 * topic System: item Topics is the pages' names, commands are
 *     [paste]NAME          the clipboard becomes a page
 *     [delete]NAME         a page goes
 *     [markshared]NAME, [markunshared]NAME
 *     [saveas]FILE         the clipboard to a .CLP file
 *     [open]FILE           a .CLP file to the clipboard
 *     [exit]
 * and to a topic of a page's name: item FormatList is its formats' names,
 * and each of those names an item with its data as the file has it.
 *
 * Plain DDE messages, a window for each conversation. What the reference
 * answers was seen with tests/apps/csp.c (tests/clipsrv.sh).
 */
#include <windows.h>
#include <string.h>
#include "clpdata.h"

#define WM_DDE_INITIATE  0x03E0
#define WM_DDE_TERMINATE 0x03E1
#define WM_DDE_ADVISE    0x03E2
#define WM_DDE_UNADVISE  0x03E3
#define WM_DDE_ACK       0x03E4
#define WM_DDE_DATA      0x03E5
#define WM_DDE_REQUEST   0x03E6
#define WM_DDE_POKE      0x03E7
#define WM_DDE_EXECUTE   0x03E8

#define ACK_YES         0x8000
#define DATA_ACKREQ     0x8000
#define DATA_RELEASE    0x2000
#define DATA_RESPONSE   0x1000
#define ADVISE_DEFER    0x4000

#define MAXFMT  32
#define NAMELEN 80

/** a page */
typedef struct PAGE {
    struct PAGE *next;
    char name[NAMELEN];         /* with its '$' or '*' */
    char file[NAMELEN];
} PAGE;

/** a conversation: its window's words are its address */
typedef struct {
    HWND partner;
    char topic[NAMELEN];        /* a page's name, "" for the topic System */
    UINT advise;                /* the format Topics are sent in, 0 none */
    BOOL defer;                 /* ... only told of */
} CONV;

#pragma pack(1)
/** a .CLP file of the ClipBook's: a header and these, then the data */
typedef struct {
    WORD  format;
    DWORD len, off;
    char  name[79];
} ENTRY;
typedef struct {
    WORD  id, count;
} HEAD;
#pragma pack()

extern WORD WINAPI WNetGetCaps(WORD);

static HINSTANCE inst;
static HWND hwndMain;
static PAGE *pages;             /* the newest first */
static HWND convs[32];
static BOOL closing;            /* we have ended the conversations */
static UINT f_link, f_objlink, f_lnkcpy, f_objlnkcpy, f_preview;
static ENTRY entries[MAXFMT];
static HGLOBAL packed[MAXFMT];
static char opened[NAMELEN];    /* the file [open] put on the clipboard */
static FARPROC exit_confirm;    /* the network driver's WNetExitConfirm */
static const char s_ini[] = "SYSTEM.INI", s_shares[] = "ClipShares", s_app[] = "ClipSrv", s_topics[] = "Topics";

/** @brief A format's name as the viewer's menu has it. @param f it @param b room for it */
static void format_name(UINT f, char *b)
{
    static const char *nm[] = { "&Text", "&Bitmap", "&Picture", "&Sylk", "&DIF", "T&IFF", "&OEM Text", "&DIB Bitmap",
                                "P&alette", "Pe&n Data", "&RIFF", "&Wave Audio" };
    if (f >= 1 && f <= sizeof nm / sizeof nm[0]) lstrcpy(b, nm[f - 1]);
    else if (f < 0xC000u || !GetClipboardFormatName(f, b, sizeof entries[0].name)) wsprintf(b, "&%u", f);
}

/* ---- files ---- */

/**
 * @brief Read a .CLP file's table.
 * @param path the file @param fd it, open, when there is one
 * @return how many formats, -1 for no such file
 */
static int read_table(LPCSTR path, HFILE *fd)
{
    HEAD h;
    OFSTRUCT of;
    *fd = OpenFile(path, &of, OF_READ);
    if (*fd == HFILE_ERROR) return -1;
    if (_lread(*fd, (LPSTR)&h, sizeof h) == sizeof h && h.id == CLP_ID && h.count <= MAXFMT &&
        _lread(*fd, (LPSTR)entries, h.count * sizeof(ENTRY)) == h.count * sizeof(ENTRY))
        return h.count;
    _lclose(*fd);
    return -1;
}

/**
 * @brief One format's data of an open file.
 * @param fd the file @param e its entry @param before bytes left free before it
 * @return a block for DDE or the clipboard, 0
 */
static HGLOBAL read_data(HFILE fd, const ENTRY *e, UINT before)
{
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, e->len + before + 1);
    LPSTR p;
    if (!g) return 0;
    p = (LPSTR)GlobalLock(g);
    _llseek(fd, e->off, 0);
    if (_hread(fd, p + before, e->len) != (long)e->len) { GlobalUnlock(g); GlobalFree(g); return 0; }
    GlobalUnlock(g);
    return g;
}

/** @brief One more format for the file being made. @param f it @param g its bytes @param len how many */
static int add(int n, UINT f, HGLOBAL g, DWORD len)
{
    if (!g || n == MAXFMT) { if (g) GlobalFree(g); return n; }
    memset(&entries[n], 0, sizeof(ENTRY));
    entries[n].format = f;
    entries[n].len = len;
    format_name(f, entries[n].name);
    packed[n] = g;
    return n + 1;
}

/**
 * @brief A link as another computer can follow it: its application
 *        becomes this computer's NetDDE, its topic the page.
 * @param g the link: application, topic, item @param page the page's name
 * @param ext ".dde" or ".ole" @param len the new block's bytes
 * @return the block
 */
static HGLOBAL net_link(HGLOBAL g, const char *page, const char *ext, DWORD *len)
{
    char comp[20], t[NAMELEN + 40];
    LPSTR p = (LPSTR)GlobalLock(g), e = p + (UINT)GlobalSize(g), q;
    HGLOBAL r;
    int n, k;
    for (k = 0; k < 2; k++) {           /* past the first two strings */
        while (p < e && *p) p++;
        if (p < e) p++;
    }
    for (q = p; q < e && *q; q++) ;
    GetPrivateProfileString("network", "ComputerName", "unknown", comp, sizeof comp, s_ini);
    if (*page == '*' || *page == '$') page++;
    n = wsprintf(t, "\\\\%s\\NDDE$", (LPSTR)comp) + 1;
    n += wsprintf(t + n, "$%s%s", (LPSTR)page, (LPSTR)ext) + 1;
    r = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, n + (UINT)(q - p) + 2);
    if (r) {
        LPSTR o = (LPSTR)GlobalLock(r);
        _fmemcpy(o, t, n);
        _fmemcpy(o + n, p, (UINT)(q - p));
        GlobalUnlock(r);
        *len = n + (UINT)(q - p) + 2;
    }
    GlobalUnlock(g);
    return r;
}

/** @brief A bitmap as a DIB of the display's depth. @param bm it @param len the bytes @return the block */
static HGLOBAL make_dib(HBITMAP bm, DWORD *len)
{
    BITMAP b;
    BITMAPINFOHEADER bi, FAR *p;
    HGLOBAL g;
    HDC dc;
    int bits;
    if (!GetObject(bm, sizeof b, &b)) return 0;
    bits = b.bmPlanes * b.bmBitsPixel;
    memset(&bi, 0, sizeof bi);
    bi.biSize = sizeof bi;
    bi.biWidth = b.bmWidth; bi.biHeight = b.bmHeight; bi.biPlanes = 1;
    bi.biBitCount = bits <= 1 ? 1 : bits <= 4 ? 4 : bits <= 8 ? 8 : 24;
    bi.biSizeImage = ((DWORD)b.bmWidth * bi.biBitCount + 31) / 32 * 4 * b.bmHeight;
    *len = sizeof bi + (bi.biBitCount == 24 ? 0 : 4 << bi.biBitCount) + bi.biSizeImage;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, *len);
    if (!g) return 0;
    p = (BITMAPINFOHEADER FAR *)GlobalLock(g);
    *p = bi;
    dc = GetDC(0);
    GetDIBits(dc, bm, 0, b.bmHeight, (LPSTR)p + (UINT)(*len - bi.biSizeImage), (BITMAPINFO FAR *)p, DIB_RGB_COLORS);
    ReleaseDC(0, dc);
    GlobalUnlock(g);
    return g;
}

/** @brief The small picture of the clipboard (open) the viewer's
 *         Thumbnails show: 64 by 64, black and white. @param len its bytes @return its bits */
static HGLOBAL make_preview(DWORD *len)
{
    HDC dc = CreateCompatibleDC(0);
    HBITMAP bm = CreateBitmap(64, 64, 1, 1, NULL), old;
    HGLOBAL g, r = GlobalAlloc(GMEM_MOVEABLE, 512);
    RECT rc;
    if (!dc || !bm || !r) { if (dc) DeleteDC(dc); if (bm) DeleteObject(bm); if (r) GlobalFree(r); return 0; }
    old = SelectObject(dc, bm);
    SetRect(&rc, 0, 0, 64, 64);
    FillRect(dc, &rc, GetStockObject(WHITE_BRUSH));
    if ((g = GetClipboardData(CF_BITMAP)) != 0) {
        BITMAP b;
        HDC src = CreateCompatibleDC(0);
        HBITMAP o = SelectObject(src, (HBITMAP)g);
        int cx, cy;
        GetObject((HBITMAP)g, sizeof b, &b);
        cx = cy = 62;
        if (b.bmWidth > b.bmHeight) cy = MulDiv(62, b.bmHeight, b.bmWidth);
        else cx = MulDiv(62, b.bmWidth, b.bmHeight);
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchBlt(dc, 1, 1, cx, cy, src, 0, 0, b.bmWidth, b.bmHeight, SRCCOPY);
        SelectObject(src, o);
        DeleteDC(src);
    } else if ((g = GetClipboardData(CF_METAFILEPICT)) != 0) {
        METAFILEPICT FAR *mp = (METAFILEPICT FAR *)GlobalLock(g);
        SaveDC(dc);
        SetMapMode(dc, MM_ANISOTROPIC);
        SetViewportOrg(dc, 1, 1);
        SetViewportExt(dc, 62, 62);
        if (mp->mm != MM_ANISOTROPIC && mp->mm != MM_ISOTROPIC && mp->xExt > 0) SetWindowExt(dc, mp->xExt, -mp->yExt);
        PlayMetaFile(dc, mp->hMF);
        RestoreDC(dc, -1);
        GlobalUnlock(g);
    } else {
        HFONT f = CreateFont(-6, 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             DEFAULT_QUALITY, VARIABLE_PITCH | FF_SWISS, "Small Fonts"), of = SelectObject(dc, f);
        SetRect(&rc, 3, 2, 62, 62);
        if ((g = GetClipboardData(CF_TEXT)) != 0) {
            DrawText(dc, (LPSTR)GlobalLock(g), -1, &rc, DT_LEFT | DT_NOPREFIX | DT_EXPANDTABS);
            GlobalUnlock(g);
        } else {
            char t[80];
            format_name(EnumClipboardFormats(0), t);
            DrawText(dc, t, -1, &rc, DT_LEFT | DT_WORDBREAK);
        }
        SelectObject(dc, of);
        DeleteObject(f);
    }
    /* (the line at the top and left the viewer's picture has) */
    PatBlt(dc, 0, 0, 64, 1, BLACKNESS);
    PatBlt(dc, 0, 0, 1, 64, BLACKNESS);
    SelectObject(dc, old);
    *len = GetBitmapBits(bm, 512, (LPSTR)GlobalLock(r));
    GlobalUnlock(r);
    DeleteObject(bm);
    DeleteDC(dc);
    return r;
}

/**
 * @brief The clipboard to a .CLP file.
 * @param path the file
 * @param page the page's name: the server's own formats too (0: not)
 * @return TRUE when written
 */
static BOOL save(LPCSTR path, const char *page)
{
    HEAD h;
    UINT f;
    int n = 0, i;
    DWORD len, off;
    HFILE fd;
    HGLOBAL g;
    BOOL ok;
    if (!OpenClipboard(hwndMain)) return FALSE;
    for (f = EnumClipboardFormats(0); f && n < MAXFMT; f = EnumClipboardFormats(f)) {
        if (!clp_savable(f)) continue;
        g = clp_pack(f, GetClipboardData(f), &len);
        n = add(n, f, g, len);
    }
    if (page && n) {
        if ((g = GetClipboardData(f_link)) != 0) { g = net_link(g, page, ".dde", &len); n = add(n, f_lnkcpy, g, len); }
        if ((g = GetClipboardData(f_objlink)) != 0) { g = net_link(g, page, ".ole", &len); n = add(n, f_objlnkcpy, g, len); }
        g = make_preview(&len);
        n = add(n, f_preview, g, len);
        if (IsClipboardFormatAvailable(CF_BITMAP)) {
            for (i = 0; i < n && entries[i].format != CF_DIB; i++) ;
            if (i == n) { g = make_dib((HBITMAP)GetClipboardData(CF_BITMAP), &len); n = add(n, CF_DIB, g, len); }
        }
    }
    CloseClipboard();
    h.id = CLP_ID; h.count = n;
    off = sizeof h + n * sizeof(ENTRY);
    for (i = 0; i < n; i++) { entries[i].off = off; off += entries[i].len; }
    fd = _lcreat(path, 0);
    ok = fd != HFILE_ERROR;
    if (ok) {
        ok = _lwrite(fd, (LPSTR)&h, sizeof h) == sizeof h && _lwrite(fd, (LPSTR)entries, n * sizeof(ENTRY)) == n * sizeof(ENTRY);
        for (i = 0; i < n && ok; i++) {
            ok = _hwrite(fd, GlobalLock(packed[i]), entries[i].len) == (long)entries[i].len;
            GlobalUnlock(packed[i]);
        }
        if (_lclose(fd)) ok = FALSE;
        if (!ok) { OFSTRUCT of; OpenFile(path, &of, OF_DELETE); }
    }
    for (i = 0; i < n; i++) GlobalFree(packed[i]);
    return ok;
}

/* ---- the clipboard from a file, a format when it is asked for ---- */

/** @brief Give the clipboard (open) a format of the opened file. @param f it, 0 every one */
static void render(UINT f)
{
    HFILE fd;
    int i, n = read_table(opened, &fd);
    if (n < 0) return;
    for (i = 0; i < n; i++) {
        UINT k = entries[i].format;
        HGLOBAL g;
        HANDLE h;
        if (k >= 0xC000u) k = RegisterClipboardFormat(entries[i].name);
        if (f && k != f) continue;
        if ((g = read_data(fd, &entries[i], 0)) == 0) continue;
        if ((h = clp_unpack(k, g, entries[i].len)) != 0) SetClipboardData(k, h);
    }
    _lclose(fd);
}

/** @brief [open]: a file's formats promised to the clipboard. @param path it @return FALSE: no such file */
static BOOL open_file(LPCSTR path)
{
    HFILE fd;
    int i, n = read_table(path, &fd);
    if (n < 0) return FALSE;
    _lclose(fd);
    if (!OpenClipboard(hwndMain)) return FALSE;
    EmptyClipboard();                   /* (WM_DESTROYCLIPBOARD: opened is "") */
    lstrcpyn(opened, path, sizeof opened);
    for (i = 0; i < n; i++) {
        UINT k = entries[i].format;
        if (k >= 0xC000u) k = RegisterClipboardFormat(entries[i].name);
        if (k == f_lnkcpy || k == f_objlnkcpy || k == f_preview) continue;
        SetClipboardData(k, 0);
    }
    CloseClipboard();
    return TRUE;
}

/* ---- pages ---- */

/** @brief A page by its name, its mark included. @param name it
 *  @param exact capitals count (a command's name; not a topic's) @return the page, 0 */
static PAGE *find_page(LPCSTR name, BOOL exact)
{
    PAGE *p;
    for (p = pages; p && (exact ? lstrcmp(p->name, name) : lstrcmpi(p->name, name)); p = p->next) ;
    return p;
}

/** @brief One more page, before the others. @return it, 0 */
static PAGE *new_page(LPCSTR file, LPCSTR name)
{
    PAGE *p = (PAGE NEAR *)LocalAlloc(LPTR, sizeof(PAGE));
    if (!p) return 0;
    lstrcpyn(p->file, file, NAMELEN);
    lstrcpyn(p->name, name, NAMELEN);
    p->next = pages;
    return pages = p;
}

/** @brief The pages SYSTEM.INI names. */
static void load_pages(void)
{
    HLOCAL h = LocalAlloc(LPTR, 4096);
    char *b = (char *)h, *k, t[NAMELEN];
    if (!b) return;
    GetPrivateProfileString(s_shares, NULL, "", b, 4096, s_ini);
    for (k = b; *k; k += lstrlen(k) + 1) {
        GetPrivateProfileString(s_shares, k, "", t, sizeof t, s_ini);
        if (t[0]) new_page(k, t);
    }
    LocalFree(h);
}

/** @brief The list of pages for item Topics: names with tabs between. @param before bytes left free @return a block */
static HGLOBAL topics(UINT before)
{
    PAGE *p;
    UINT n = 1;
    HGLOBAL g;
    LPSTR o;
    for (p = pages; p; p = p->next) n += lstrlen(p->name) + 1;
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, before + n);
    if (!g) return 0;
    o = (LPSTR)GlobalLock(g) + before;
    for (p = pages; p; p = p->next) {
        lstrcpy(o, p->name);
        o += lstrlen(o);
        if (p->next) *o++ = '\t';
    }
    GlobalUnlock(g);
    return g;
}

/** @brief [paste]: a new page with the clipboard in it. @param name its name @return TRUE when made */
static BOOL paste(const char *name)
{
    static UINT turn;
    char dir[NAMELEN], file[NAMELEN + 14];
    OFSTRUCT of;
    UINT i;
    GetWindowsDirectory(dir, sizeof dir - 14);
    if (dir[lstrlen(dir) - 1] == '\\') dir[lstrlen(dir) - 1] = 0;
    for (i = 0; i < 10000; i++) {
        wsprintf(file, "%s\\CBK%04u.CLP", (LPSTR)dir, (UINT)((GetTickCount() + turn++) % 10000));
        if (OpenFile(file, &of, OF_EXIST) == HFILE_ERROR) break;
    }
    if (i == 10000 || !save(file, name)) return FALSE;
    WritePrivateProfileString(s_shares, file, name, s_ini);
    return new_page(file, name) != 0;
}

/* ---- DDE ---- */

/** @brief A conversation. @param h its window @return it */
static CONV *conv(HWND h) { return (CONV *)GetWindowWord(h, 0); }

/** @brief Is the client another computer's: a window of NetDDE's? @param partner its window */
static BOOL is_remote(HWND partner)
{
    HINSTANCE m = GetModuleHandle("NDDEAPI");
    HWND (FAR PASCAL *get)(void);
    HWND h;
    if (!m || (get = (HWND (FAR PASCAL *)(void))GetProcAddress(m, MAKEINTRESOURCE(114))) == 0) return FALSE;    /* NDdeGetWindow */
    if ((h = get()) == 0) return FALSE;
    for (h = GetWindow(h, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) if (h == partner) return TRUE;
    return FALSE;
}

/** @brief Send data. @param c the conversation @param h its window @param g the block,
 *         its first four bytes free @param f the format @param flags of the data @param item the atom */
static void send_data(CONV *c, HWND h, HGLOBAL g, UINT f, UINT flags, ATOM item)
{
    WORD FAR *w = (WORD FAR *)GlobalLock(g);
    w[0] = flags; w[1] = f;
    GlobalUnlock(g);
    if (!PostMessage(c->partner, WM_DDE_DATA, (WPARAM)h, MAKELPARAM(g, item))) { GlobalFree(g); GlobalDeleteAtom(item); }
}

/** @brief The pages changed: to those who asked to be told. */
static void changed(void)
{
    int i;
    for (i = 0; i < 32; i++) {
        CONV *c = convs[i] ? conv(convs[i]) : 0;
        HGLOBAL g;
        if (!c || !c->advise) continue;
        if (c->defer) PostMessage(c->partner, WM_DDE_DATA, (WPARAM)convs[i], MAKELPARAM(0, GlobalAddAtom(s_topics)));
        else if ((g = topics(4)) != 0) send_data(c, convs[i], g, c->advise, DATA_RELEASE, GlobalAddAtom(s_topics));
    }
}

/** @brief Carry out a command. @param s it: "[command]argument" @return TRUE when done */
static BOOL execute(LPCSTR s)
{
    char c[20], a[NAMELEN + 40];
    int n = 0;
    PAGE *p, **q;
    if (*s++ != '[') return FALSE;
    while (*s && *s != ']' && n < sizeof c - 1) c[n++] = *s++;
    c[n] = 0;
    if (*s++ != ']') return FALSE;
    lstrcpyn(a, s, sizeof a);
    if (!strcmp(c, "paste")) {
        if (!paste(a)) return FALSE;
        changed();
    } else if (!strcmp(c, "markshared") || !strcmp(c, "markunshared")) {
        if ((p = find_page(a, TRUE)) == 0) return FALSE;
        n = lstrlen(c) == 10 ? '$' : '*';
        p->name[0] = (char)n;           /* (the first letter, whatever it was) */
        WritePrivateProfileString(s_shares, p->file, p->name, s_ini);
        changed();
    } else if (!strcmp(c, "delete")) {
        for (q = &pages; *q && lstrcmp((*q)->name, a); q = &(*q)->next) ;
        if ((p = *q) != 0) {
            OFSTRUCT of;
            *q = p->next;
            WritePrivateProfileString(s_shares, p->file, NULL, s_ini);
            OpenFile(p->file, &of, OF_DELETE);
            LocalFree((HLOCAL)p);
            changed();
        }
    } else if (!strcmp(c, "saveas")) return save(a, 0);
    else if (!strcmp(c, "open")) return open_file(a);
    else if (!strcmp(c, "exit")) PostMessage(hwndMain, WM_CLOSE, 0, 0);
    else return FALSE;
    return TRUE;
}

/**
 * @brief The data of an item of a page.
 * @param c the conversation @param item its name @param f the format asked for
 * @return a block with four bytes free before it, 0: no such item
 */
static HGLOBAL page_item(CONV *c, const char *item, UINT f)
{
    HFILE fd;
    HGLOBAL g = 0;
    BOOL remote = is_remote(c->partner);
    char want[80];
    PAGE *p = find_page(c->topic, FALSE);
    int i, n = p ? read_table(p->file, &fd) : -1;
    f = f;
    if (n < 0) return 0;
    if (!lstrcmpi(item, "FormatList")) {
        UINT len = 1;
        LPSTR o;
        for (i = 0; i < n; i++) len += lstrlen(entries[i].name) + 1;
        if ((g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, 4 + len)) != 0) {
            o = (LPSTR)GlobalLock(g) + 4;
            for (i = 0; i < n; i++) {
                lstrcpy(o, entries[i].name);
                o += lstrlen(o);
                if (i < n - 1) *o++ = '\t';
            }
            GlobalUnlock(g);
        }
    } else {
        /* another computer gets the links it can follow, this one the
           links as they were, by either name */
        lstrcpy(want, item);
        if (!lstrcmpi(item, "Link") || !lstrcmpi(item, "LnkCpy")) lstrcpy(want, remote ? "LnkCpy" : "Link");
        else if (!lstrcmpi(item, "ObjectLink") || !lstrcmpi(item, "ObjLnkCpy")) lstrcpy(want, remote ? "ObjLnkCpy" : "ObjectLink");
        for (i = 0; i < n && lstrcmpi(entries[i].name, want); i++) ;
        if (i < n) g = read_data(fd, &entries[i], 4);
    }
    _lclose(fd);
    return g;
}

/** @brief A conversation's window. */
LRESULT CALLBACK _export ConvWndProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    CONV *c = conv(h);
    char item[80];
    int i;
    HGLOBAL g;
    BOOL ok;
    switch (m) {
    case WM_DDE_REQUEST:
        if (!c || GlobalGetAtomName((ATOM)HIWORD(lp), item, sizeof item) == 0) item[0] = 0;
        g = !c ? 0 : c->topic[0] ? page_item(c, item, LOWORD(lp)) : lstrcmpi(item, s_topics) ? 0 : topics(4);
        if (g) send_data(c, h, g, LOWORD(lp), DATA_RELEASE | DATA_RESPONSE, (ATOM)HIWORD(lp));
        else PostMessage((HWND)wp, WM_DDE_ACK, (WPARAM)h, MAKELPARAM(0, HIWORD(lp)));
        return 0;
    case WM_DDE_ADVISE: {
        WORD FAR *o = (WORD FAR *)GlobalLock((HGLOBAL)LOWORD(lp));
        GlobalGetAtomName((ATOM)HIWORD(lp), item, sizeof item);
        ok = c && !c->topic[0] && o && !lstrcmpi(item, s_topics);
        if (ok) { c->advise = o[1]; c->defer = (o[0] & ADVISE_DEFER) != 0; }
        if (o) GlobalUnlock((HGLOBAL)LOWORD(lp));
        if (ok) GlobalFree((HGLOBAL)LOWORD(lp));
        PostMessage((HWND)wp, WM_DDE_ACK, (WPARAM)h, MAKELPARAM(ok ? ACK_YES : 0, HIWORD(lp)));
        return 0; }
    case WM_DDE_UNADVISE:
        ok = c && c->advise;
        if (ok) c->advise = 0;
        PostMessage((HWND)wp, WM_DDE_ACK, (WPARAM)h, MAKELPARAM(ok ? ACK_YES : 0, HIWORD(lp)));
        return 0;
    case WM_DDE_EXECUTE: {
        LPSTR s = (LPSTR)GlobalLock((HGLOBAL)HIWORD(lp));
        ok = c && !c->topic[0] && s && !is_remote(c->partner) && execute(s);
        if (s) GlobalUnlock((HGLOBAL)HIWORD(lp));
        PostMessage((HWND)wp, WM_DDE_ACK, (WPARAM)h, MAKELPARAM(ok ? ACK_YES : 0, HIWORD(lp)));
        return 0; }
    case WM_DDE_POKE:
        PostMessage((HWND)wp, WM_DDE_ACK, (WPARAM)h, MAKELPARAM(0, HIWORD(lp)));
        return 0;
    case WM_DDE_ACK:                    /* of data: the item's atom is ours */
        if (HIWORD(lp)) GlobalDeleteAtom((ATOM)HIWORD(lp));
        return 0;
    case WM_DDE_TERMINATE:
        if (!closing) PostMessage((HWND)wp, WM_DDE_TERMINATE, (WPARAM)h, 0);
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        for (i = 0; i < 32; i++) if (convs[i] == h) convs[i] = 0;
        if (c) LocalFree((HLOCAL)c);
        SetWindowWord(h, 0, 0);
        return 0;
    }
    return DefWindowProc(h, m, wp, lp);
}

/** @brief Somebody looks for a server. @param from its window @param lp its atoms */
static void initiate(HWND from, LPARAM lp)
{
    char t[NAMELEN];
    PAGE *p = 0;
    CONV *c;
    int i;
    if (!LOWORD(lp) || !HIWORD(lp)) return;
    GlobalGetAtomName((ATOM)LOWORD(lp), t, sizeof t);
    if (lstrcmpi(t, s_app)) return;
    GlobalGetAtomName((ATOM)HIWORD(lp), t, sizeof t);
    if (lstrcmpi(t, "System")) {
        if ((p = find_page(t, FALSE)) == 0) return;
        if (p->name[0] != '$' && is_remote(from)) return;
    }
    for (i = 0; i < 32 && convs[i]; i++) ;
    if (i == 32 || (c = (CONV NEAR *)LocalAlloc(LPTR, sizeof(CONV))) == 0) return;
    c->partner = from;
    if (p) lstrcpy(c->topic, t);
    convs[i] = CreateWindow("ClipSrvConv", "", WS_CHILD, 0, 0, 0, 0, hwndMain, 0, inst, NULL);
    if (!convs[i]) { LocalFree((HLOCAL)c); return; }
    SetWindowWord(convs[i], 0, (WORD)c);
    SendMessage(from, WM_DDE_ACK, (WPARAM)convs[i], MAKELPARAM(GlobalAddAtom(s_app), GlobalAddAtom(t)));
}

/** @brief The server's window: the clipboard's owner, hidden. */
LRESULT CALLBACK _export MainWndProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    typedef WORD (FAR PASCAL *CONFIRM)(HWND, WORD);
    switch (m) {
    case WM_DDE_INITIATE:
        if (!closing) initiate((HWND)wp, lp);
        return 0;
    case WM_RENDERFORMAT:
        if (opened[0]) render(wp);
        return 0;
    case WM_RENDERALLFORMATS:
        if (opened[0]) {
            BOOL mine = OpenClipboard(h);
            render(0);
            if (mine) CloseClipboard();
        }
        return 0;
    case WM_DESTROYCLIPBOARD:
        opened[0] = 0;
        return 0;
    case WM_QUERYENDSESSION:            /* the network's say: 0Ch is no */
        return !exit_confirm || ((CONFIRM)exit_confirm)(0, 0) != 0x0C;
    case WM_ENDSESSION:
        if (exit_confirm) ((CONFIRM)exit_confirm)(0, (wp & 1) + 1);
        return 0;
    case WM_CLOSE: {                    /* the conversations end first */
        int i, left = 1;
        DWORD t = GetTickCount();
        MSG msg;
        if (closing) return 0;
        closing = TRUE;
        for (i = 0; i < 32; i++)
            if (convs[i]) PostMessage(conv(convs[i])->partner, WM_DDE_TERMINATE, (WPARAM)convs[i], 0);
        while (left && GetTickCount() - t < 2000) {
            while (PeekMessage(&msg, 0, 0, 0, PM_REMOVE)) DispatchMessage(&msg);
            for (i = left = 0; i < 32; i++) if (convs[i] && IsWindow(conv(convs[i])->partner)) left++;
        }
        break; }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(h, m, wp, lp);
}

/** @brief The program. */
int PASCAL WinMain(HINSTANCE hi, HINSTANCE prev, LPSTR cmd, int show)
{
    WNDCLASS wc;
    MSG msg;
    HINSTANCE net;
    cmd = cmd; show = show;
    if (prev) return 0;                 /* one is enough */
    inst = hi;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hi;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = COLOR_WINDOW + 1;
    wc.lpszClassName = "ClipSrvWClass";
    if (!RegisterClass(&wc)) return 0;
    wc.lpfnWndProc = ConvWndProc;
    wc.cbWndExtra = 2;
    wc.lpszClassName = "ClipSrvConv";
    if (!RegisterClass(&wc)) return 0;
    hwndMain = CreateWindow("ClipSrvWClass", s_app, WS_OVERLAPPED, 0, 0, 400, 200, 0, 0, hi, NULL);
    if (!hwndMain) return 0;
    net = (HINSTANCE)WNetGetCaps(0xFFFF);
    if ((UINT)net >= 0x20) exit_confirm = GetProcAddress(net, MAKEINTRESOURCE(149));    /* WNetExitConfirm */
    f_preview = RegisterClipboardFormat("Clipbook Preview");
    f_link = RegisterClipboardFormat("Link");
    f_objlink = RegisterClipboardFormat("ObjectLink");
    f_lnkcpy = RegisterClipboardFormat("LnkCpy");
    f_objlnkcpy = RegisterClipboardFormat("ObjLnkCpy");
    load_pages();
    while (GetMessage(&msg, 0, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return msg.wParam;
}
