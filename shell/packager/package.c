/**
 * @file package.c
 * @brief w16 Object Packager: a package as the bytes other programs keep
 *        (clipboard format and OLE data "Native"), its picture, and both
 *        on the clipboard.
 *
 * The bytes are Windows 3.1's (documents hold them): a word saying what
 * the appearance is (0 nothing, 2 an icon, 4 an OLE object), its data, a
 * word saying what the content is (0 nothing, 1 a command line or a
 * linked file, 3 a file, 4 an OLE object), its data. An icon: label,
 * file, both ending with a NUL, and its number, a word. A command: a word,
 * 1 for a link, and the text with its NUL. A file: its name's length with
 * the NUL, a double word, the name, the size, a double word, the bytes. An
 * OLE object: what OleSaveToStream writes, and a rectangle in pixels.
 * What is read is checked against the block's end (3.1 copied names of
 * any length over its variables).
 */
#include "packager.h"

/* ---- a block as a stream ---- */

static OLESTREAMVTBL streamtbl;

static void _huge *mem_at(MEM FAR *m, DWORD pos)
{
    return (char _huge *)GlobalLock(m->h) + pos;
}

BOOL mem_put(MEM FAR *m, const void FAR *p, DWORD n)
{
    DWORD need = m->pos + n;
    HGLOBAL h;
    if (!n)
        return TRUE;
    if (!m->h || GlobalSize(m->h) < need) {
        /* (a quarter more, so that many small pieces are not copied each time) */
        DWORD want = need + need / 4 + 64;
        h = m->h ? GlobalReAlloc(m->h, want, GMEM_MOVEABLE | GMEM_ZEROINIT)
                 : GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, want);
        if (!h)
            return FALSE;
        m->h = h;
    }
    hmemcpy(mem_at(m, m->pos), p, n);
    GlobalUnlock(m->h);
    m->pos = need;
    if (m->size < need)
        m->size = need;
    return TRUE;
}

BOOL mem_get(MEM FAR *m, void FAR *p, DWORD n)
{
    if (n > m->size - m->pos)
        return FALSE;
    if (n) {
        hmemcpy(p, mem_at(m, m->pos), n);
        GlobalUnlock(m->h);
    }
    m->pos += n;
    return TRUE;
}

DWORD CALLBACK _export ReadStream(LPOLESTREAM s, void FAR *p, DWORD n)
{
    return mem_get((MEM FAR *)s, p, n) ? n : 0;
}

DWORD CALLBACK _export WriteStream(LPOLESTREAM s, OLE_CONST void FAR *p, DWORD n)
{
    return mem_put((MEM FAR *)s, p, n) ? n : 0;
}

void mem_init(MEM *m)
{
    if (!streamtbl.Get) {
        streamtbl.Get = (DWORD (CALLBACK *)(LPOLESTREAM, void FAR *, DWORD))
            MakeProcInstance((FARPROC)ReadStream, inst);
        streamtbl.Put = (DWORD (CALLBACK *)(LPOLESTREAM, OLE_CONST void FAR *, DWORD))
            MakeProcInstance((FARPROC)WriteStream, inst);
    }
    m->s.lpstbl = &streamtbl;
    m->h = 0;
    m->size = m->pos = 0;
}

/* ---- writing ---- */

static BOOL put_word(MEM *m, WORD w)
{
    return mem_put(m, &w, 2);
}

static BOOL put_long(MEM *m, DWORD d)
{
    return mem_put(m, &d, 4);
}

static BOOL put_string(MEM *m, LPCSTR s)
{
    return mem_put(m, s, lstrlen(s) + 1);
}

static BOOL put_object(MEM *m, THING *t)
{
    RECT r;
    SetRect(&r, 0, 0, t->cx, t->cy);
    return ole_store(m, t->ole) && mem_put(m, &r, sizeof r);
}

static BOOL put_file(MEM *m, THING *t)
{
    BOOL ok = put_long(m, lstrlen(t->text) + 1) && put_string(m, t->text) && put_long(m, t->size);
    if (ok && t->size) {
        ok = mem_put(m, GlobalLock(t->data), t->size);
        GlobalUnlock(t->data);
    }
    return ok;
}

static BOOL put_thing(MEM *m, THING *t)
{
    switch (t->kind) {
    case ICONPIC:
        return put_word(m, 2) && put_string(m, t->label) && put_string(m, t->text) &&
               put_word(m, t->index);
    case CMDLINE:
    case LINKFILE:
        return put_word(m, 1) && put_word(m, t->kind == LINKFILE) && put_string(m, t->text);
    case EMBFILE:
        return put_word(m, 3) && put_file(m, t);
    case OLEOBJ:
        return put_word(m, 4) && put_object(m, t);
    default:
        return put_word(m, 0);
    }
}

/** @brief The package's bytes in a block for others. @return NULL when it
 *  is empty or memory is short */
HGLOBAL package_data(void)
{
    MEM m;
    HGLOBAL h;
    if (!panes[APPEAR].now.kind && !panes[CONTENT].now.kind)
        return 0;
    mem_init(&m);
    if (!put_thing(&m, &panes[APPEAR].now) || !put_thing(&m, &panes[CONTENT].now)) {
        if (m.h)
            GlobalFree(m.h);
        return 0;
    }
    /* (to size: what follows the end would be taken for data by nobody,
       but it is kept in the document) */
    h = GlobalReAlloc(m.h, m.size, GMEM_MOVEABLE | GMEM_ZEROINIT);
    return h ? h : m.h;
}

/* ---- reading ---- */

/** @brief A string of any length: what fits is kept. */
static BOOL get_string(MEM *m, LPSTR out, UINT size)
{
    UINT n = 0;
    char c;
    for (;;) {
        if (!mem_get(m, &c, 1))
            return FALSE;
        if (n + 1 < size)
            out[n++] = c;
        if (!c)
            break;
    }
    out[n < size ? n : size - 1] = 0;
    return TRUE;
}

static BOOL get_icon(MEM *m, THING *t)
{
    static char path[TEXTMAX], label[LABELMAX];
    WORD index;
    return get_string(m, label, sizeof label) && get_string(m, path, sizeof path) &&
           mem_get(m, &index, 2) && icon_of(t, path, index, label);
}

static BOOL get_command(MEM *m, THING *t)
{
    WORD link;
    if (!mem_get(m, &link, 2) || !get_string(m, t->text, sizeof t->text))
        return FALSE;
    t->kind = link ? LINKFILE : CMDLINE;
    return TRUE;
}

static BOOL get_file(MEM *m, THING *t)
{
    DWORD n, at;
    if (!mem_get(m, &n, 4))
        return FALSE;
    at = m->pos;
    if (n > m->size - at || !get_string(m, t->text, sizeof t->text))
        return FALSE;
    m->pos = at + n;
    if (!mem_get(m, &t->size, 4) || t->size > m->size - m->pos)
        return FALSE;
    if (t->size) {
        t->data = GlobalAlloc(GMEM_MOVEABLE, t->size);
        if (!t->data)
            return FALSE;
        mem_get(m, GlobalLock(t->data), t->size);
        GlobalUnlock(t->data);
    }
    t->kind = EMBFILE;
    return TRUE;
}

static BOOL get_object(MEM *m, THING *t)
{
    RECT r;
    if (!ole_load(m, &t->ole))
        return FALSE;
    t->kind = OLEOBJ;
    ole_measure(t);
    if (mem_get(m, &r, sizeof r) && r.right > r.left && r.bottom > r.top) {
        t->cx = r.right - r.left;
        t->cy = r.bottom - r.top;
    }
    return TRUE;
}

static void get_thing(MEM *m, THING *t)
{
    WORD what;
    BOOL ok;
    _fmemset(t, 0, sizeof *t);
    if (!mem_get(m, &what, 2))
        return;
    ok = what == 2 ? get_icon(m, t) : what == 1 ? get_command(m, t) :
         what == 3 ? get_file(m, t) : what == 4 ? get_object(m, t) : FALSE;
    if (!ok)
        thing_free(t);
}

/** @brief Both panes from a package's bytes; a half that cannot be read is
 *  empty. @param h the block (still the caller's) */
BOOL package_read(HGLOBAL h)
{
    static THING a, c;
    MEM m;
    mem_init(&m);
    m.h = h;
    m.size = GlobalSize(h);
    if (!m.size)
        return FALSE;
    get_thing(&m, &a);
    get_thing(&m, &c);
    new_package();
    set_thing(APPEAR, &a);
    set_thing(CONTENT, &c);
    thing_free(&panes[APPEAR].undo);
    thing_free(&panes[CONTENT].undo);
    return TRUE;
}

/* ---- the picture ---- */

/** @brief What an icon with a label takes in pixels (as 3.1: one pixel
 *  more than the text each way, at least the icon's width). */
void label_size(HDC dc, LPCSTR label, int *cx, int *cy)
{
    RECT r;
    SetRect(&r, 0, 0, 75, 75);
    DrawText(dc, label, -1, &r, DT_CALCRECT | DT_NOPREFIX | DT_SINGLELINE);
    if (!*label) {
        TEXTMETRIC tm;
        GetTextMetrics(dc, &tm);
        r.right = 0;
        r.bottom = tm.tmHeight;
    }
    *cx = max(GetSystemMetrics(SM_CXICON), r.right + 1);
    *cy = GetSystemMetrics(SM_CYICON) + r.bottom + 1;
}

static HMETAFILE icon_records(THING *t, int cx, int cy)
{
    HDC dc = CreateMetaFile(NULL);
    HFONT was;
    int ic = GetSystemMetrics(SM_CXICON), iy = GetSystemMetrics(SM_CYICON);
    if (!dc)
        return 0;
    SetWindowOrg(dc, 0, 0);
    SetWindowExt(dc, cx - 1, cy - 1);
    was = SelectObject(dc, labelfont);
    if (t->icon)
        DrawIcon(dc, (cx - ic) / 2, 0, t->icon);
    if (t->label[0]) {
        SetBkMode(dc, TRANSPARENT);
        SetTextAlign(dc, TA_CENTER | TA_TOP);
        TextOut(dc, cx / 2, iy + 1, t->label, lstrlen(t->label));
    }
    /* (a metafile's SelectObject gives no old font back) */
    SelectObject(dc, was && was != labelfont ? was : GetStockObject(SYSTEM_FONT));
    return CloseMetaFile(dc);
}

static HGLOBAL picture_block(int mm, int x, int y, HMETAFILE mf)
{
    HGLOBAL h = mf ? GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, sizeof(METAFILEPICT)) : 0;
    LPMETAFILEPICT p = h ? (LPMETAFILEPICT)GlobalLock(h) : NULL;
    if (!p) {
        if (mf)
            DeleteMetaFile(mf);
        return 0;
    }
    p->mm = mm;
    p->xExt = x;
    p->yExt = y;
    p->hMF = mf;
    GlobalUnlock(h);
    return h;
}

/** @brief An OLE object's own picture, or one drawn of it. */
static HGLOBAL object_picture(THING *t)
{
    HANDLE got = 0;
    HGLOBAL h = 0;
    HMETAFILE mf;
    HDC dc;
    RECT r;
    int cx = t->cx, cy = t->cy;
    if (OleGetData(t->ole, CF_METAFILEPICT, &got) == OLE_OK && got) {
        LPMETAFILEPICT p = (LPMETAFILEPICT)GlobalLock(got);
        if (p)
            h = picture_block(p->mm, p->xExt, p->yExt, CopyMetaFile(p->hMF, NULL));
        GlobalUnlock(got);
        if (h)
            return h;
    }
    dc = CreateMetaFile(NULL);
    if (!dc)
        return 0;
    cx += cx / 4;
    cy += cy / 8;
    SetWindowOrg(dc, 0, 0);
    SetWindowExt(dc, cx, cy);
    SetRect(&r, (cx - t->cx) / 2, 0, (cx + t->cx) / 2, t->cy);
    OleDraw(t->ole, dc, &r, &r, 0);
    mf = CloseMetaFile(dc);
    return picture_block(MM_ANISOTROPIC, MulDiv(cx, 2540, dpix), MulDiv(cy, 2540, dpiy), mf);
}

/** @brief The appearance as a picture, CF_METAFILEPICT. */
HGLOBAL package_picture(void)
{
    THING *t = &panes[APPEAR].now;
    HDC dc;
    HFONT was;
    int cx, cy;
    if (t->kind == OLEOBJ)
        return object_picture(t);
    if (t->kind != ICONPIC)
        return 0;
    dc = GetDC(NULL);
    was = SelectObject(dc, labelfont);
    label_size(dc, t->label, &cx, &cy);
    SelectObject(dc, was);
    ReleaseDC(NULL, dc);
    cx += cx / 4;                       /* (room round it, as 3.1's) */
    cy += cy / 8;
    return picture_block(MM_ANISOTROPIC, MulDiv(cx, 2540, dpix), MulDiv(cy, 2540, dpiy),
                         icon_records(t, cx, cy));
}

/** @brief Whose it is: class, document, item. */
HGLOBAL package_owner(void)
{
    static const char owner[] = "Package\0Generic\0Generic\0";
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, sizeof owner);
    if (h) {
        _fmemcpy(GlobalLock(h), owner, sizeof owner);
        GlobalUnlock(h);
    }
    return h;
}

/* ---- the clipboard ---- */

/** @brief Edit, Copy Package. */
BOOL copy_package(void)
{
    HGLOBAL h = package_data();
    if (!h)
        return FALSE;
    if (!OpenClipboard(frame)) {
        GlobalFree(h);
        return FALSE;
    }
    EmptyClipboard();
    SetClipboardData(cfNative, h);
    if ((h = package_owner()) != 0)
        SetClipboardData(cfOwnerLink, h);
    if ((h = package_picture()) != 0)
        SetClipboardData(CF_METAFILEPICT, h);
    CloseClipboard();
    return TRUE;
}

/** @brief A whole package on the clipboard taken into both panes.
 *  @return FALSE when there is none */
BOOL paste_package(void)
{
    HGLOBAL h, copy = 0;
    LPCSTR p;
    BOOL ours = FALSE;
    if (!OpenClipboard(frame))
        return FALSE;
    h = GetClipboardData(cfOwnerLink);
    p = h ? (LPCSTR)GlobalLock(h) : NULL;
    if (p) {
        ours = !lstrcmpi(p, "Package");
        GlobalUnlock(h);
    }
    h = ours ? GetClipboardData(cfNative) : 0;
    if (h) {
        /* (a copy: reading it makes OLE objects, which may yield) */
        DWORD n = GlobalSize(h);
        copy = GlobalAlloc(GMEM_MOVEABLE, n);
        if (copy) {
            hmemcpy(GlobalLock(copy), GlobalLock(h), n);
            GlobalUnlock(copy);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    if (!copy)
        return FALSE;
    if (package_read(copy))
        dirty = TRUE;
    GlobalFree(copy);
    return TRUE;
}
