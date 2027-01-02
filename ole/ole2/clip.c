/**
 * @file clip.c
 * @brief A data object on the clipboard, and the clipboard as a data object.
 *
 * Each task has a hidden window that owns the clipboard for it. The formats are
 * only announced there; they are fetched from the object when somebody asks for
 * one. "DataObject" is the object itself, as a packet: programs with OLE 2 get
 * to it that way. What OLE 1's programs are offered besides is a part to come.
 */
#include "o2.h"

#define TASKS 64
static const char s_class[] = "CLIPBOARDWNDCLASS";
static HWND windows[TASKS];             /* one a task */
static BOOL registered;
static WORD cf_object;

/* what is on the clipboard: an object of owner's */
static DATA FAR *current;
static HTASK owner;
static HGLOBAL packet;                  /* "DataObject" has been asked for: its handle */
static BOOL active;                     /* for OLE2THK.DLL */

/* ---- formats for OLE2THK.DLL, by the object's number ---- */

typedef struct KNOWN { DWORD oid; WORD n; FMT f[1]; } KNOWN;
static KNOWN FAR *known[2];

/**
 * @brief Forgets the formats of a drag or of the clipboard, and learns those of
 * an object, in shared memory. Only an object that other tasks can reach has a
 * number to find them by.
 * @param slot KNOWN_DRAG or KNOWN_BOARD
 * @param d the object, or 0 for none
 */
void known_set(int slot, DATA FAR *d)
{
    struct { GUID clsid; DWORD oid, r; UNK FAR *ident, FAR *stub; } how;
    KNOWN FAR *k = known[slot];
    ENUMFMT FAR *e;
    FMT f;
    WORD i, n = 0;
    known[slot] = 0;
    if (k) {
        for (i = 0; i < k->n; i++)
            COMEMFREE(k->f[i].ptd, 2);
        COMEMFREE(k, 2);
    }
    if (!d)
        return;
    if (REMLOOKUPSHUNK(d, 0, &how) != OK)
        return;
    RELEASE(how.stub);                  /* (counted for us) */
    if (d->v->EnumFormatEtc(d, GET_, &e) != OK || !e)
        return;
    while (n < 1000 && e->v->Next(e, 1, &f, 0) == OK) {
        task_free(f.ptd);
        n++;
    }
    k = (KNOWN FAR *)COMEMALLOC(sizeof *k + n * sizeof(FMT), 2, 0);
    if (k) {
        k->oid = how.oid;
        k->n = 0;
        e->v->Reset(e);
        while (k->n < n && e->v->Next(e, 1, &f, 0) == OK) {
            k->f[k->n] = f;
            k->f[k->n].ptd = device_copy(f.ptd, 2);
            if (!f.aspect)
                k->f[k->n].aspect = 1;
            task_free(f.ptd);
            k->n++;
        }
        known[slot] = k;
    }
    RELEASE(e);
}

/**
 * @brief OLE2.93, for OLE2THK.DLL: the formats of the object that is being
 * dragged or on the clipboard, without asking it.
 * @param oid the object's number among those other tasks can reach
 * @param pp receives the enumerator, counted for the caller; left as it is when
 *         there is none
 * @return OK, NO (S_FALSE) when it is neither, or E_MEMORY
 */
HRES API OLEGETENUMFORMATETC(DWORD oid, ENUMFMT FAR * FAR *pp)
{
    int i;
    for (i = 0; i < 2; i++)
        if (known[i] && known[i]->oid == oid)
            return fmts_new(known[i]->f, known[i]->n, FALSE, pp);
    return NO;
}

/* ---- the object on the clipboard ---- */

/**
 * @brief The object is not on the clipboard any more: it is released, and its
 * packet is given back.
 */
static void let_go(void)
{
    DATA FAR *d = current;
    HGLOBAL h = packet;
    STM FAR *s;
    current = 0;
    packet = 0;
    owner = 0;
    active = FALSE;
    known_set(KNOWN_BOARD, 0);
    if (h) {
        s = (STM FAR *)CLONEMEMSTM(h);
        if (s) {
            CORELEASEMARSHALDATA(s);
            RELEASE(s);
        }
        block_hollow(h);                /* (the handle itself is the clipboard's) */
    }
    if (d)
        RELEASE(d);
}

/**
 * @brief Which kind of handle a format has on the clipboard.
 * @param cf the format
 * @return T_MFPICT, T_GDI or T_GLOBAL
 */
static DWORD kind_of(WORD cf)
{
    return cf == CF_METAFILEPICT ? T_MFPICT : cf == CF_BITMAP || cf == CF_PALETTE ? T_GDI : T_GLOBAL;
}

/**
 * @brief Somebody wants a format that has only been announced: it is fetched
 * from the object and put on the clipboard, which is open.
 * @param cf the format
 */
static void render(WORD cf)
{
    static const DWORD aspects[4] = { 1, 8, 2, 4 };     /* content, printed, small, icon */
    DATA FAR *d = current;
    STM FAR *s;
    MEDIUM m;
    HANDLE h;
    FMT f;
    int i;
    if (!d)
        return;
    if (cf == cf_object) {
        s = (STM FAR *)CREATEMEMSTM(0, &h);
        if (!s)
            return;
        if (BAD(COMARSHALINTERFACE(s, &iid_data, (UNK FAR *)d, 0, 0, 1))) {
            RELEASE(s);
            RELEASEMEMSTM(&h, FALSE);
            return;
        }
        RELEASE(s);
        packet = h;
        known_set(KNOWN_BOARD, d);
        SetClipboardData(cf, h);
        return;
    }
    ADDREF(d);
    f.cf = cf;
    f.ptd = 0;
    f.lindex = -1;
    f.tymed = kind_of(cf);
    for (i = 0; i < 4; i++) {
        f.aspect = aspects[i];
        m.tymed = 0;
        m.u.p = m.owner = 0;
        if (d->v->GetData(d, &f, &m) != OK)
            continue;
        h = m.u.h;
        if (m.owner) {
            h = OLEDUPLICATEDATA(h, cf, GMEM_MOVEABLE | GMEM_DDESHARE);
            RELEASESTGMEDIUM(&m);
        }
        if (h)
            SetClipboardData(cf, h);
        break;
    }
    RELEASE(d);
}

/**
 * @brief The window procedure of a task's clipboard window.
 * @param w the window
 * @param msg the message
 * @param wp its wParam
 * @param lp its lParam
 * @return 0, or what DefWindowProc returns
 */
LONG FAR PASCAL __loadds clip_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_RENDERFORMAT:
        render(wp);
        return 0;
    case WM_RENDERALLFORMATS:
        /* The task ends with its object there. As in Microsoft's, a program that
         * wants its data to stay calls OleFlushClipboard before. */
        if (OpenClipboard(w)) {
            EmptyClipboard();
            CloseClipboard();
        }
        let_go();
        return 0;
    case WM_DESTROYCLIPBOARD:
        let_go();
        return 0;
    }
    return DefWindowProc(w, msg, wp, lp);
}

/**
 * @brief The running task's clipboard window, which is made when it has none.
 * @return the window, or 0
 */
HWND clip_window(void)
{
    WNDCLASS c;
    BYTE FAR *p = (BYTE FAR *)&c;
    int i, at = -1;
    for (i = 0; i < TASKS; i++)
        if (!windows[i] || !IsWindow(windows[i])) {
            if (at < 0)
                at = i;
        } else if (GetWindowTask(windows[i]) == GetCurrentTask())
            return windows[i];
    if (at < 0)
        return 0;
    if (!registered) {
        for (i = 0; i < sizeof c; i++)
            p[i] = 0;
        c.lpfnWndProc = (WNDPROC)clip_proc;
        c.cbWndExtra = 4;
        c.hInstance = o2_inst;
        c.lpszClassName = s_class;
        registered = RegisterClass(&c) != 0;
        cf_object = RegisterClipboardFormat("DataObject");
    }
    windows[at] = CreateWindow(s_class, "", WS_POPUP, 0, 0, 0, 0, 0, 0, o2_inst, 0);
    return windows[at];
}

/**
 * @brief The running task ends with OLE: its clipboard window goes, and what it
 * has on the clipboard with it.
 */
void clip_leave(void)
{
    int i;
    for (i = 0; i < TASKS; i++)
        if (windows[i] && IsWindow(windows[i]) && GetWindowTask(windows[i]) == GetCurrentTask()) {
            DestroyWindow(windows[i]);
            windows[i] = 0;
        }
    if (owner == GetCurrentTask())
        let_go();
}

/**
 * @brief OLE2.49, OleSetClipboard: puts a data object on the clipboard. Its
 * formats can be had by all programs.
 * @param d the object, which is counted until something else is put there; 0 to
 *         empty the clipboard
 * @return OK, E_ARG, or E_BOARDOPEN, E_BOARDEMPTY, E_BOARDCLOSE when the
 *         clipboard cannot be had
 */
HRES API OLESETCLIPBOARD(DATA FAR *d)
{
    ENUMFMT FAR *e;
    HWND w;
    FMT f;
    if (d && !VALID(d))
        return E_ARG;
    w = clip_window();
    if (!w || !OpenClipboard(w))
        return E_BOARDOPEN;
    if (!EmptyClipboard()) {
        CloseClipboard();
        return E_BOARDEMPTY;
    }
    let_go();                           /* (if nobody was told) */
    if (d) {
        current = d;
        owner = GetCurrentTask();
        active = TRUE;
        ADDREF(d);
        SetClipboardData(cf_object, 0);
        if (d->v->EnumFormatEtc(d, GET_, &e) == OK && e) {
            while (e->v->Next(e, 1, &f, 0) == OK) {
                if (f.ptd)
                    task_free(f.ptd);
                else if ((f.tymed & (T_GLOBAL | T_GDI | T_MFPICT)) && !IsClipboardFormatAvailable(f.cf) &&
                         d->v->QueryGetData(d, &f) == OK)
                    SetClipboardData(f.cf, 0);
            }
            RELEASE(e);
        }
    }
    return CloseClipboard() ? OK : E_BOARDCLOSE;
}

/**
 * @brief Does the running task's object own the clipboard?
 * @return TRUE when it does
 */
static BOOL ours(void)
{
    return current && owner == GetCurrentTask() && GetClipboardOwner() == clip_window();
}

/**
 * @brief OLE2.76, OleFlushClipboard: fetches all formats from the object, so that
 * they stay on the clipboard without it, and lets go of it.
 * @return OK, also when something else is there, or E_BOARDOPEN
 */
HRES API OLEFLUSHCLIPBOARD(void)
{
    WORD cf = 0;
    if (!ours())
        return OK;
    if (!OpenClipboard(clip_window()))
        return E_BOARDOPEN;
    while ((cf = EnumClipboardFormats(cf)) != 0)
        if (cf != cf_object)
            GetClipboardData(cf);
    let_go();
    CloseClipboard();
    return OK;
}

/**
 * @brief OLE2.77, OleIsCurrentClipboard: is this object of the running task's on
 * the clipboard?
 * @param d the object
 * @return OK when it is, NO (S_FALSE) when not, or E_ARG
 */
HRES API OLEISCURRENTCLIPBOARD(DATA FAR *d)
{
    if (!VALID(d))
        return E_ARG;
    return ours() && current == d ? OK : NO;
}

/**
 * @brief OLE2.103, for OLE2THK.DLL: is there an object on the clipboard?
 * @return TRUE when there is
 */
BOOL API OLE2ISCLIPBOARDSET(void)
{
    return active;
}

/**
 * @brief OLE2.164, for OLE2THK.DLL: notes whether there is an object on the
 * clipboard.
 * @param on TRUE when there is
 */
void API OLE2SETCLIPBOARDSTATE(BOOL on)
{
    active = on;
}

/* ---- the clipboard as a data object: it has no state of its own ---- */

typedef struct BOARD { const void FAR *v; DWORD refs; } BOARD;

/**
 * @brief QueryInterface of the clipboard's data object.
 * @param b the object
 * @param iid the interface asked for
 * @param pp receives the object, counted once more, or 0
 * @return OK, E_NOIFACE or E_ARG
 */
static HRES METHOD b_query(BOARD FAR *b, RGUID iid, void FAR * FAR *pp)
{
    OUT0(pp);
    if (!same_guid(iid, &iid_unknown) && !same_guid(iid, &iid_data))
        return E_NOIFACE;
    b->refs++;
    *pp = b;
    return OK;
}

/**
 * @brief AddRef of the clipboard's data object.
 * @param b the object
 * @return the new count
 */
static DWORD METHOD b_addref(BOARD FAR *b)
{
    return ++b->refs;
}

/**
 * @brief Release of the clipboard's data object.
 * @param b the object
 * @return the new count
 */
static DWORD METHOD b_release(BOARD FAR *b)
{
    DWORD n = --b->refs;
    if (!n)
        task_free(b);
    return n;
}

/**
 * @brief Looks whether the clipboard can give a format.
 * @param f the format. The aspect has to have the content in it, or be 0
 * @return OK, E_TARGETDEVICE, E_LINDEX, E_ASPECT, E_TYMED, or E_CLIPFORMAT when
 *         it is not there
 */
static HRES has(FMT FAR *f)
{
    if (!RPTR(f, sizeof *f))
        return E_ARG;
    if (f->ptd)
        return E_TARGETDEVICE;
    if (f->lindex != -1)
        return E_LINDEX;
    if (f->aspect && !(f->aspect & 1))
        return E_ASPECT;
    if (!(f->tymed & (T_GLOBAL | T_GDI | T_MFPICT)))
        return E_TYMED;
    if (!f->cf || !IsClipboardFormatAvailable(f->cf))
        return E_CLIPFORMAT;
    /* (Microsoft's gives a bitmap's handle as one of memory) */
    return f->tymed & kind_of(f->cf) ? OK : E_TYMED;
}

/**
 * @brief GetData of the clipboard's data object.
 * @param b the object, not used
 * @param f the format
 * @param m receives a copy of the data, which is the caller's
 * @return OK, has' error, E_BOARDOPEN, or E_MEMORY
 */
static HRES METHOD b_get(BOARD FAR *b, FMT FAR *f, MEDIUM FAR *m)
{
    HANDLE h;
    BOOL opened;
    (void)b;
    if (!WPTR(m, sizeof *m))
        return E_ARG;
    m->tymed = 0;
    m->u.p = m->owner = 0;
    TRY(has(f));
    opened = OpenClipboard(clip_window());
    h = GetClipboardData(f->cf);        /* (the caller may have opened it) */
    if (h)
        h = OLEDUPLICATEDATA(h, f->cf, GMEM_MOVEABLE | GMEM_DDESHARE);
    if (opened)
        CloseClipboard();
    if (!h)
        return opened ? E_MEMORY : E_BOARDOPEN;
    m->tymed = kind_of(f->cf);
    m->u.h = h;
    return OK;
}

/**
 * @brief GetDataHere of the clipboard's data object, which it does not have.
 * @param b not used
 * @param f not used
 * @param m not used
 * @return E_NOTIMPL
 */
static HRES METHOD b_here(BOARD FAR *b, FMT FAR *f, MEDIUM FAR *m)
{
    (void)b; (void)f; (void)m;
    return E_NOTIMPL;
}

/**
 * @brief QueryGetData of the clipboard's data object.
 * @param b the object, not used
 * @param f the format
 * @return OK when it can be had, else NO (S_FALSE)
 */
static HRES METHOD b_ask(BOARD FAR *b, FMT FAR *f)
{
    (void)b;
    return has(f) == OK ? OK : NO;
}

/**
 * @brief GetCanonicalFormatEtc of the clipboard's data object: the same format
 * without a target device.
 * @param b the object, not used
 * @param f the format
 * @param out receives it
 * @return OK or E_ARG
 */
static HRES METHOD b_same(BOARD FAR *b, FMT FAR *f, FMT FAR *out)
{
    (void)b;
    if (!RPTR(f, sizeof *f) || !WPTR(out, sizeof *out))
        return E_ARG;
    *out = *f;
    out->ptd = 0;
    return OK;
}

/**
 * @brief SetData of the clipboard's data object, which it does not have.
 * @param b not used
 * @param f not used
 * @param m not used
 * @param release not used
 * @return E_NOTIMPL
 */
static HRES METHOD b_set(BOARD FAR *b, FMT FAR *f, MEDIUM FAR *m, BOOL release)
{
    (void)b; (void)f; (void)m; (void)release;
    return E_NOTIMPL;
}

/**
 * @brief EnumFormatEtc of the clipboard's data object: what is there now.
 * @param b the object, not used
 * @param dir must be DATADIR_GET
 * @param pp receives the enumerator, or 0
 * @return OK, E_ARG, E_BOARDOPEN or E_MEMORY
 */
static HRES METHOD b_enum(BOARD FAR *b, DWORD dir, ENUMFMT FAR * FAR *pp)
{
    FMT FAR *f;
    WORD cf = 0, n = 0;
    BOOL opened;
    HRES h;
    (void)b;
    OUT0(pp);
    if (dir != GET_)
        return E_ARG;
    f = (FMT FAR *)task_new((CountClipboardFormats() + 1) * sizeof *f);
    if (!f)
        return E_MEMORY;
    opened = OpenClipboard(clip_window());
    while (n < (WORD)CountClipboardFormats() && (cf = EnumClipboardFormats(cf)) != 0)
        if (cf != cf_object) {
            f[n].cf = cf;
            f[n].aspect = 1;
            f[n].lindex = -1;
            f[n++].tymed = kind_of(cf);
        }
    if (opened)
        CloseClipboard();
    h = fmts_new(f, n, FALSE, pp);
    task_free(f);
    return h;
}

/**
 * @brief DAdvise of the clipboard's data object: nobody is told of changes.
 * @param b not used
 * @param f the format
 * @param advf not used
 * @param s the sink
 * @param number receives 0
 * @return E_NOTIMPL, or E_ARG for bad pointers
 */
static HRES METHOD b_advise(BOARD FAR *b, FMT FAR *f, DWORD advf, SINK FAR *s, DWORD FAR *number)
{
    (void)b; (void)advf;
    if (!RPTR(f, sizeof *f) || !VALID(s) || !WPTR(number, 4))
        return E_ARG;
    *number = 0;
    return E_NOTIMPL;
}

/**
 * @brief DUnadvise of the clipboard's data object.
 * @param b not used
 * @param number not used
 * @return E_NOTIMPL
 */
static HRES METHOD b_unadvise(BOARD FAR *b, DWORD number)
{
    (void)b; (void)number;
    return E_NOTIMPL;
}

/**
 * @brief EnumDAdvise of the clipboard's data object.
 * @param b not used
 * @param pp receives 0
 * @return E_NOTIMPL
 */
static HRES METHOD b_enuma(BOARD FAR *b, void FAR * FAR *pp)
{
    (void)b;
    OUT0(pp);
    return E_NOTIMPL;
}
#define F(f) ((const void FAR *)(f))
static const void FAR *const board_v[12] = {
    F(b_query), F(b_addref), F(b_release), F(b_get), F(b_here), F(b_ask), F(b_same), F(b_set), F(b_enum), F(b_advise),
    F(b_unadvise), F(b_enuma)
};

/**
 * @brief OLE2.50, OleGetClipboard: what is on the clipboard, as a data object: the
 * one that was put there, in whatever task it is, or one that stands for the
 * clipboard itself.
 * @param pp receives the object, counted for the caller, or 0
 * @return OK, E_ARG, NO (S_FALSE) while another program has the clipboard open,
 *         E_BLANK when nothing is there, or E_MEMORY
 */
HRES API OLEGETCLIPBOARD(DATA FAR * FAR *pp)
{
    BOARD FAR *b;
    STM FAR *s;
    HGLOBAL h;
    HWND w;
    OUT0(pp);
    w = clip_window();
    if (!w || !OpenClipboard(w))
        return NO;
    if (!CountClipboardFormats()) {
        CloseClipboard();
        return E_BLANK;
    }
    if (ours()) {
        *pp = current;
        ADDREF(current);
    } else if (current && IsClipboardFormatAvailable(cf_object) && (h = GetClipboardData(cf_object)) != 0 &&
               (s = (STM FAR *)CLONEMEMSTM(h)) != 0) {
        if (BAD(COUNMARSHALINTERFACE(s, &iid_data, (void FAR * FAR *)pp)))
            *pp = 0;
        RELEASE(s);
    }
    CloseClipboard();
    if (*pp)
        return OK;
    b = (BOARD FAR *)task_new(sizeof *b);
    if (!b)
        return E_MEMORY;
    b->v = board_v;
    b->refs = 1;
    *pp = (DATA FAR *)b;
    return OK;
}
