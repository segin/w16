/*
 * ole.c - w16 Write: OLE objects through OLECLI.DLL (OLE 1.0).
 *
 * The document is registered as class "WINWRITE" with its name (or
 * "(Untitled)"); an object's name is its header's dwObjNum as 8 hex
 * digits, so embedded documents are "WINWRITE%<doc>%<num>#nnn" as
 * observed on 3.1 (ARCHITECTURE.md 16.10). An object paragraph's data is
 * OLECLI's stream (16.4); the object is loaded from it when it is first
 * drawn (OleLoadFromStream, protocol "Static" for static objects, else
 * "StdFileEditing") and drawn with OleDraw. When the server reports new
 * data (OLE_CHANGED, OLE_SAVED, and OLE_CHANGED before OLE_CLOSED for a
 * changed object closed by the user: without it a new object would be
 * lost, 16.3) the object is saved into its paragraph again
 * (OleSaveToStream). Insert Object lists the classes of the registration
 * database that have a StdFileEditing server.
 *
 * Calls used are those 3.1's Write imports (ARCHITECTURE.md 15.6).
 * UNVERIFIED: the exact order of Write's own OLECLI calls (an OC1 log of
 * Write against this one is the next check: tests/olescenarios.sh with
 * OLESCEN_FILES=build/dos/WRITE.EXE=WINDOWS/WRITE.EXE).
 */
#include "write.h"
#include <ole.h>
#include <shellapi.h>
#include <commdlg.h>

#define PICHDR 40

typedef struct {
    OLECLIENT cl;                       /* first: OLECLI passes it back */
    DWORD num;                          /* dwObjNum */
    LPOLEOBJECT obj;
    BOOL failed;                        /* could not load: drawn by pict.c */
    BOOL dirty;                         /* new data to store */
    BOOL unavail;                       /* an update failed: "Unavailable" */
    OLESTATUS relErr;                   /* OleQueryReleaseError at OLE_RELEASE */
} WOBJ;

typedef struct {
    OLESTREAM st;
    DWORD cp, lim;                      /* reading: the document's text */
    HMEM out;                           /* writing */
    DWORD outLen;
} WSTREAM;

static LHCLIENTDOC lhdoc;
static OLECLIENTVTBL clvt;
static OLESTREAMVTBL stvt;
static HLOCAL hobjs;                    /* WOBJ * table, grows as needed */
static int nobjs;
static BOOL inited;
static DWORD lastNum;

/* ---- streams ----
 * OLECLI hands Get and Put blocks that may be larger than 64K (Native
 * data): huge pointers, stepped through in pieces that stay inside one
 * 64K segment of the block. */

static BYTE FAR *huge_add(const void FAR *p, DWORD n)
{
    DWORD lin = OFFSETOF(p) + n;
    return (BYTE FAR *)MAKELP(SELECTOROF(p) + HIWORD(lin) * ahincr(), LOWORD(lin));
}

DWORD CALLBACK __export StreamGet(LPOLESTREAM s, void FAR *buf, DWORD n)
{
    WSTREAM *w = (WSTREAM *)OFFSETOF(s);    /* ours, in our data segment */
    DWORD got = 0;
    while (got < n && w->cp < w->lim) {
        BYTE FAR *d = huge_add(buf, got);
        DWORD k = 0x10000L - OFFSETOF(d);
        if (k > n - got)
            k = n - got;
        if (k > w->lim - w->cp)
            k = w->lim - w->cp;
        if (k > 0xFFF0L)
            k = 0xFFF0L;
        doc_get(&g_doc, w->cp, (char FAR *)d, k);
        w->cp += k;
        got += k;
    }
    return got;
}

DWORD CALLBACK __export StreamPut(LPOLESTREAM s, const void FAR *buf, DWORD n)
{
    WSTREAM *w = (WSTREAM *)OFFSETOF(s);
    DWORD done = 0;
    /* the room doubles: OLECLI puts a stream in many small pieces */
    if (w->outLen + n > w->out.size && !hm_resize(&w->out, w->outLen + n + (w->out.size > 1024 ? w->out.size : 1024)))
        return 0;
    while (done < n) {
        BYTE FAR *src = huge_add(buf, done);
        DWORD k = 0x10000L - OFFSETOF(src);
        if (k > n - done)
            k = n - done;
        if (k > 0xFFF0L)
            k = 0xFFF0L;
        hm_put(&w->out, w->outLen + done, src, k);
        done += k;
    }
    w->outLen += n;
    return n;
}

/* ---- the object table ---- */

static WOBJ **objs(void)
{
    return hobjs ? (WOBJ **)LocalLock(hobjs) : NULL;
}

static WOBJ *find_obj(DWORD num)
{
    WOBJ **t = objs(), *o = NULL;
    int i;
    for (i = 0; i < nobjs; i++)
        if (t[i]->num == num) {
            o = t[i];
            break;
        }
    if (hobjs)
        LocalUnlock(hobjs);
    return o;
}

static WOBJ *add_obj(DWORD num)
{
    WOBJ *o = (WOBJ NEAR *)LocalAlloc(LMEM_FIXED | LMEM_ZEROINIT, sizeof(WOBJ));
    HLOCAL h;
    WOBJ **t;
    if (!o)
        return NULL;
    h = hobjs ? LocalReAlloc(hobjs, (nobjs + 1) * sizeof(WOBJ *), LMEM_MOVEABLE)
              : LocalAlloc(LMEM_MOVEABLE, sizeof(WOBJ *));
    if (!h) {
        LocalFree((HLOCAL)o);
        return NULL;
    }
    hobjs = h;
    t = (WOBJ **)LocalLock(hobjs);
    t[nobjs++] = o;
    LocalUnlock(hobjs);
    o->cl.lpvtbl = &clvt;
    o->num = num;
    return o;
}

/* the picture paragraph holding object num: its bounds */
static BOOL find_para(DWORD num, DWORD *pf, DWORD *pl)
{
    DWORD i;
    for (i = 0; i < g_doc.nparas; i++) {
        ATOM32 a;
        PAPX p;
        para_get(&g_doc, i, pf, pl, &a);
        pap_decode(&g_doc, a, &p);
        if (p.fGraphics && *pl <= g_doc.cpMac && *pl >= *pf + PICHDR) {
            WORD mm = 0;
            DWORD n = 0;
            doc_get(&g_doc, *pf, (char FAR *)&mm, 2);
            doc_get(&g_doc, *pf + 24, (char FAR *)&n, 4);
            if (mm == 0xE4 && n == num)
                return TRUE;
        }
    }
    return FALSE;
}

static void obj_name(char *s, DWORD num)
{
    int i;
    for (i = 7; i >= 0; i--, num >>= 4)
        s[i] = "0123456789ABCDEF"[(WORD)num & 15];
    s[8] = 0;
}

/* HIMETRIC to twips by way of the screen's pixels, as the MM_HIMETRIC
   and MM_TWIPS mapping modes do it from HORZSIZE/HORZRES (VERTSIZE/
   VERTRES): the size in pixels (rounded), then those pixels in twips
   (px * mm * 14400 / (254 * res), rounded). Black-box (WR10, WR15, WR16), on VGA (208 x 156 mm, 640 x 480):
   1058 x 529 HIMETRIC gives 33 x 16 pixels, stored as 608 x 295;
   5080 x 2540 gives 2874 x 1437; 16931 x 11693 gives 9600 x 6633. */
static int hm2tw(long hm, BOOL vert)
{
    static int mm[2], res[2];
    long px, ext;
    int i = vert ? 1 : 0;
    if (!res[0]) {
        HDC dc = GetDC(NULL);
        mm[0] = GetDeviceCaps(dc, HORZSIZE);
        mm[1] = GetDeviceCaps(dc, VERTSIZE);
        res[0] = GetDeviceCaps(dc, HORZRES);
        res[1] = GetDeviceCaps(dc, VERTRES);
        ReleaseDC(NULL, dc);
    }
    if (hm < 0)
        hm = -hm;
    if (!mm[i] || !res[i])
        return (int)((hm * 1440 + 1270) / 2540);
    ext = (long)mm[i] * 100;
    px = (hm * res[i] * 2 + ext) / (ext * 2);
    /* px * mm * 14400 / (254 * res) with the fraction reduced, so that
       the product stays in a long */
    {
        long n = 14400, d = 254L * res[i], a = n, b = d, t;
        while (b) {
            t = a % b;
            a = b;
            b = t;
        }
        n /= a;
        d /= a;
        return (int)((px * mm[i] * n * 2 + d) / (d * 2));
    }
}

/* store the object's stream (and size) in its paragraph */
static void store(WOBJ *o)
{
    WSTREAM ws;
    DWORD pf, pl, o2;
    BYTE hdr[PICHDR];
    RECT r;
    LONG type = 0;
    ATOM32 pap, chp, dchp;
    DWORD i, rf, rl;
    if (!o->obj || !find_para(o->num, &pf, &pl))
        return;
    m_set(&ws, 0, sizeof ws);
    ws.st.lpstbl = &stvt;
    if (OleSaveToStream(o->obj, &ws.st) != OLE_OK || !ws.outLen) {
        hm_free(&ws.out);
        return;
    }
    doc_get(&g_doc, pf, (char FAR *)hdr, PICHDR);
    *(DWORD *)(hdr + 16) = ws.outLen;
    if (OleQueryType(o->obj, &type) == OLE_OK)
        *(WORD *)(hdr + 6) = type == OT_STATIC ? 1 : type == OT_LINK ? 3 : 2;
    if (OleQueryBounds(o->obj, &r) == OLE_OK && r.right != r.left) {
        *(WORD *)(hdr + 10) = hm2tw((long)r.right - r.left, FALSE);
        *(WORD *)(hdr + 12) = hm2tw((long)r.bottom - r.top, TRUE);
    }
    i = para_at(&g_doc, pf, &rf, &rl, &pap);
    (void)i;
    run_at(&g_doc, pf, &rf, &rl, &chp);
    run_at(&g_doc, pl > pf + PICHDR ? pf + PICHDR : pf, &rf, &rl, &dchp);
    doc_delete(&g_doc, pf, pl - pf);
    doc_insert_para(&g_doc, pf, (const char FAR *)hdr, PICHDR, chp, pap);
    /* straight from the stream's block, a 64K piece at a time */
    for (o2 = 0; o2 < ws.outLen;) {
        WORD k = hm_span(o2, ws.outLen - o2);
        if (!doc_append_para(&g_doc, pf + PICHDR + o2, (const char FAR *)hm_ptr(&ws.out, o2), k, dchp))
            break;
        o2 += k;
    }
    hm_free(&ws.out);
    o->dirty = FALSE;
    /* a caret inside the object goes after it (typing never goes into a
       picture's bytes) */
    {
        DWORD end = pf + PICHDR + ws.outLen;
        if (g_selFirst > pf && g_selFirst < end)
            g_selFirst = end;
        if (g_selLim > pf && g_selLim < end)
            g_selLim = end;
    }
    view_changed(pf);
}

static void wait_release(LPOLEOBJECT obj, OLESTATUS st);

/* an entry out of the table, freed */
static void remove_obj(WOBJ *o)
{
    WOBJ **t = objs();
    int i;
    for (i = 0; i < nobjs; i++)
        if (t[i] == o) {
            for (; i + 1 < nobjs; i++)
                t[i] = t[i + 1];
            nobjs--;
            break;
        }
    if (hobjs)
        LocalUnlock(hobjs);
    LocalFree((HLOCAL)o);
}

/* the outcome of making a new object (new_obj_para's): waited for, and
   with rel the asynchronous part's release error too; one not made
   takes its empty paragraph and its entry with it */
static BOOL created(WOBJ *o, OLESTATUS st, BOOL rel)
{
    DWORD pf, pl;
    if (st == OLE_WAIT_FOR_RELEASE) {
        wait_release(o->obj, st);
        st = rel ? o->relErr : OLE_OK;
    }
    if (st == OLE_OK && o->obj)
        return TRUE;
    if (o->obj)
        wait_release(o->obj, OleDelete(o->obj));
    o->obj = NULL;
    if (find_para(o->num, &pf, &pl)) {
        doc_delete(&g_doc, pf, pl - pf);
        g_selFirst = g_selLim = pf;
        view_changed(pf);
    }
    remove_obj(o);
    return FALSE;
}

/* Undo swapped the document: an object whose paragraph now says another
   kind (a link Cancel Link made static, undone) is let go, so that the
   paragraph's own stream is loaded when it is drawn; objects not in the
   text stay for a second Undo */
void ole_undone(void)
{
    int i = 0;
    while (i < nobjs) {
        WOBJ *o = objs()[i];
        DWORD pf, pl;
        WORD type = 0;
        LONG ot = 0;
        LocalUnlock(hobjs);
        if (o->obj && find_para(o->num, &pf, &pl) &&
            (doc_get(&g_doc, pf + 6, (char FAR *)&type, 2),
             OleQueryType(o->obj, &ot) == OLE_OK) &&
            type != (ot == OT_STATIC ? 1 : ot == OT_LINK ? 3 : 2)) {
            wait_release(o->obj, OleDelete(o->obj));
            o->obj = NULL;
            remove_obj(o);
            continue;
        }
        i++;
    }
}

int CALLBACK __export ClientCallBack(LPOLECLIENT c, OLE_NOTIFICATION n, LPOLEOBJECT obj)
{
    WOBJ *o = (WOBJ NEAR *)OFFSETOF(c);   /* ours: in our data segment */
    (void)obj;
    switch (n) {
    case OLE_CHANGED:
    case OLE_SAVED:
        o->dirty = TRUE;
        PostMessage(g_frame, WM_USER + 1, 0, (LPARAM)o->num);
        break;
    case OLE_CLOSED:
        PostMessage(g_frame, WM_USER + 1, 1, (LPARAM)o->num);
        break;
    case OLE_RELEASE:
        /* the outcome of an asynchronous call, read while it is told
           (3.1's OLECLI: afterwards it reads OLE_OK, WR33) */
        o->relErr = OleQueryReleaseError(obj);
        break;
    case OLE_QUERY_PAINT:
    case OLE_QUERY_RETRY:
        return TRUE;
    default:
        break;
    }
    return TRUE;
}

/* the frame's WM_USER + 1: an object's data changed (wp 0) or it closed */
void ole_notify(WPARAM wp, LPARAM lp)
{
    WOBJ *o = find_obj((DWORD)lp);
    (void)wp;
    if (o && o->dirty) {
        store(o);
        g_doc.dirty = TRUE;
    }
}

/* Waiting for OLECLI: messages go on (the server's DDE comes that way),
   but the frame takes no commands meanwhile (main.c, ole_waiting), so
   nothing frees the object or the document waited on. A WM_QUIT met
   here is posted again for the main loop. */
static int waiting;
static BOOL quitSeen;
static int quitCode;

BOOL ole_waiting(void)
{
    return waiting > 0;
}

static void wait_release(LPOLEOBJECT obj, OLESTATUS st)
{
    MSG m;
    if (st != OLE_WAIT_FOR_RELEASE)
        return;
    waiting++;
    while (OleQueryReleaseStatus(obj) == OLE_BUSY) {
        if (GetMessage(&m, NULL, 0, 0)) {
            TranslateMessage(&m);
            DispatchMessage(&m);
        } else {
            quitSeen = TRUE;
            quitCode = (int)m.wParam;
        }
    }
    if (!--waiting && quitSeen) {
        quitSeen = FALSE;
        PostQuitMessage(quitCode);
    }
}

/* ---- the client document ---- */

void ole_init(void)
{
    char name[PATH_MAX_DOS];
    if (!inited) {
        *(FARPROC *)&clvt.CallBack = MakeProcInstance((FARPROC)ClientCallBack, g_hinst);
        *(FARPROC *)&stvt.Get = MakeProcInstance((FARPROC)StreamGet, g_hinst);
        *(FARPROC *)&stvt.Put = MakeProcInstance((FARPROC)StreamPut, g_hinst);
        inited = TRUE;
    }
    ole_done();
    if (g_path[0])
        s_cpy(name, g_path, sizeof name);
    else
        load_str(IDS_UNTITLED, name, sizeof name);
    if (OleRegisterClientDoc("WINWRITE", name, 0, &lhdoc) != OLE_OK)
        lhdoc = 0;
}

void ole_done(void)
{
    /* the table and the client document are taken out of reach first:
       messages handled while a deletion is waited for (a paint, a
       server's notification) find no objects and load none, and never
       one already freed */
    HLOCAL h = hobjs;
    int i, n = nobjs;
    LHCLIENTDOC lh = lhdoc;
    hobjs = NULL;
    nobjs = 0;
    lhdoc = 0;
    for (i = 0; i < n; i++) {
        WOBJ *o = ((WOBJ **)LocalLock(h))[i];
        LocalUnlock(h);
        if (o->obj)
            wait_release(o->obj, OleDelete(o->obj));
        LocalFree((HLOCAL)o);
    }
    if (h)
        LocalFree(h);
    if (lh)
        OleRevokeClientDoc(lh);
}

void ole_saved(void)
{
    char name[PATH_MAX_DOS];
    if (!lhdoc)
        return;
    s_cpy(name, g_path, sizeof name);
    OleRenameClientDoc(lhdoc, name);
    OleSavedClientDoc(lhdoc);
}

/* The names the server shows: Write's and the document's (WR10: an
   embedded Paintbrush picture's window reads "Paintbrush Picture in
   (Untitled)"). UNVERIFIED: the client name, and a saved document's name
   as its file name without the path. */
static void host_names(LPOLEOBJECT obj)
{
    char app[16], doc[PATH_MAX_DOS];
    const char *p, *base;
    load_str(IDS_WRITE, app, sizeof app);
    if (g_path[0]) {
        for (p = base = g_path; *p; p++)
            if (*p == '\\' || *p == ':')
                base = p + 1;
        s_cpy(doc, base, sizeof doc);
    } else {
        load_str(IDS_UNTITLED, doc, sizeof doc);
    }
    wait_release(obj, OleSetHostNames(obj, app, doc));
}

/* ---- drawing ---- */

static WOBJ *load(DWORD pf, DWORD pl)
{
    DWORD num = 0;
    WORD type = 0;
    WOBJ *o;
    WSTREAM ws;
    char name[9];
    OLESTATUS st;
    WORD mm = 0;
    /* only an object paragraph (header mm E4h) is OLECLI's: a picture's
       bytes are no stream (a double-click on one) */
    doc_get(&g_doc, pf, (char FAR *)&mm, 2);
    if (mm != 0xE4 || pl < pf + PICHDR || !lhdoc)
        return NULL;
    doc_get(&g_doc, pf + 24, (char FAR *)&num, 4);
    doc_get(&g_doc, pf + 6, (char FAR *)&type, 2);
    o = find_obj(num);
    if (o)
        return o;
    o = add_obj(num);
    if (!o)
        return o;
    m_set(&ws, 0, sizeof ws);
    ws.st.lpstbl = &stvt;
    ws.cp = pf + PICHDR;
    ws.lim = pl;
    obj_name(name, num);
    st = OleLoadFromStream(&ws.st, type == 1 ? "Static" : "StdFileEditing", &o->cl, lhdoc,
                           name, &o->obj);
    if (st == OLE_WAIT_FOR_RELEASE)
        wait_release(o->obj, st);
    else if (st != OLE_OK)
        o->obj = NULL;
    o->failed = o->obj == NULL;
    return o;
}

/* draw the object paragraph [pf, pl) into r; FALSE: draw it otherwise */
BOOL ole_draw(HDC dc, DWORD pf, DWORD pl, const RECT *r)
{
    WOBJ *o;
    if (!lhdoc)
        return FALSE;
    o = load(pf, pl);
    if (!o || !o->obj)
        return FALSE;
    return OleDraw(o->obj, dc, r, NULL, NULL) == OLE_OK;
}

/* double-click: the server opens the object */
void ole_activate(DWORD pf, DWORD pl, const RECT *r)
{
    WOBJ *o = load(pf, pl);
    if (o && o->obj) {
        wait_release(o->obj, OleActivate(o->obj, OLEVERB_PRIMARY, TRUE, TRUE, g_docwnd, r));
        host_names(o->obj);
    }
}

/* ---- Insert Object ---- */

static char newClass[64];

BOOL CALLBACK __export InsertObjDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == WM_INITDIALOG) {
        HKEY root;
        char key[64], val[128], path[96];
        DWORD i;
        HWND lb = GetDlgItem(d, 265);
        /* the registration database: every class with a StdFileEditing
           server, by its readable name; the class name kept as item data */
        if (RegOpenKey(HKEY_CLASSES_ROOT, NULL, &root) == ERROR_SUCCESS) {
            for (i = 0; RegEnumKey(root, i, key, sizeof key) == ERROR_SUCCESS; i++) {
                LONG cb = sizeof val;
                HKEY k;
                if (key[0] == '.')
                    continue;
                s_cpy(path, key, sizeof path);
                s_cat(path, "\\protocol\\StdFileEditing\\server", sizeof path);
                if (RegOpenKey(HKEY_CLASSES_ROOT, path, &k) != ERROR_SUCCESS)
                    continue;
                RegCloseKey(k);
                if (RegQueryValue(HKEY_CLASSES_ROOT, key, val, &cb) != ERROR_SUCCESS || !val[0])
                    continue;
                {
                    /* a line only with its class name kept */
                    char *c = (char NEAR *)LocalAlloc(LMEM_FIXED, s_len(key) + 1);
                    int ix;
                    if (!c)
                        continue;
                    s_cpy(c, key, s_len(key) + 1);
                    ix = (int)SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)(LPSTR)val);
                    if (ix < 0) {
                        LocalFree((HLOCAL)c);
                        continue;
                    }
                    SendMessage(lb, LB_SETITEMDATA, ix, (LPARAM)(WORD)c);    /* castcheck: ok (a near pointer as data) */
                }
            }
            RegCloseKey(root);
        }
        SendMessage(lb, LB_SETCURSEL, 0, 0);
        return TRUE;
    }
    if (msg == WM_COMMAND) {
        HWND lb = GetDlgItem(d, 265);
        if (wp == IDOK || (wp == 265 && HIWORD(lp) == LBN_DBLCLK)) {
            int ix = (int)SendMessage(lb, LB_GETCURSEL, 0, 0);
            if (ix >= 0) {
                char *c = (char NEAR *)(WORD)SendMessage(lb, LB_GETITEMDATA, ix, 0);
                s_cpy(newClass, c, sizeof newClass);
            }
            wp = ix >= 0 ? IDOK : IDCANCEL;
        }
        if (wp == IDOK || wp == IDCANCEL) {
            int i, n = (int)SendMessage(lb, LB_GETCOUNT, 0, 0);
            for (i = 0; i < n; i++)
                LocalFree((HLOCAL)(WORD)SendMessage(lb, LB_GETITEMDATA, i, 0));
            EndDialog(d, wp);
            return TRUE;
        }
    }
    return FALSE;
}

/* A new object paragraph at the caret (type 1 static, 2 embedded): its
   table entry, its name in name; the caret goes after it */
static WOBJ *new_obj_para(WORD type, char *name)
{
    DWORD num, cp, pf, pl;
    WOBJ *o;
    BYTE hdr[PICHDR];
    ATOM32 pa, chp;
    PAPX p;
    CHPX c;
    /* the object's number: the clock, as the original's (ARCHITECTURE.md
       16.6), never the same twice */
    num = GetCurrentTime();
    if (num <= lastNum)
        num = lastNum + 1;
    lastNum = num;
    o = add_obj(num);
    if (!o)
        return NULL;
    /* a paragraph of its own at the caret: after a paragraph mark first
       when the caret is inside a paragraph (UNVERIFIED) */
    if (g_selLim > g_selFirst)
        doc_delete(&g_doc, g_selFirst, g_selLim - g_selFirst);
    cp = g_selFirst;
    para_at(&g_doc, cp, &pf, &pl, &pa);
    sel_props(&c);
    chp = chp_atom(&g_doc, &c);
    if (cp != pf) {
        doc_insert(&g_doc, cp, "\r\n", 2, chp);
        cp += 2;
    }
    pap_default(&p);
    p.rhc = 0x10;                       /* a picture (SDK ch. 8, WR7) */
    p.fGraphics = TRUE;
    pa = pap_atom(&g_doc, &p);
    m_set(hdr, 0, sizeof hdr);
    *(WORD *)hdr = 0xE4;
    *(WORD *)(hdr + 6) = type;
    *(DWORD *)(hdr + 24) = num;
    *(WORD *)(hdr + 30) = PICHDR;
    *(WORD *)(hdr + 36) = 1000;
    *(WORD *)(hdr + 38) = 1000;
    /* in the typing properties (WR10: one run with the text around it) */
    doc_insert_para(&g_doc, cp, (const char FAR *)hdr, PICHDR, chp, pa);
    g_doc.ident = 0xBE32;
    g_selFirst = g_selLim = cp + PICHDR;
    view_changed(cp);
    obj_name(name, num);
    return o;
}

void cmd_insertobj(void)
{
    FARPROC fp;
    int r;
    WOBJ *o;
    char name[9];
    if (!lhdoc)
        return;
    fp = MakeProcInstance((FARPROC)InsertObjDlgProc, g_hinst);
    r = DialogBox(g_hinst, "DTCREATE", g_frame, (DLGPROC)fp);
    FreeProcInstance(fp);
    if (r != IDOK || !newClass[0])
        return;
    o = new_obj_para(2, name);
    if (!o)
        return;
    r = OleCreate("StdFileEditing", &o->cl, newClass, lhdoc, name, &o->obj, olerender_draw, 0);
    /* the server's start is asynchronous: its outcome is the release
       error (SDK: OleQueryReleaseError) */
    if (created(o, r, TRUE))
        host_names(o->obj);
}

/* Paste: an object on the clipboard (Native and OwnerLink) is embedded;
   a picture alone (a bitmap, a DIB, a metafile picture) becomes a static
   object (WR7: 3.1 stores a pasted picture as one). TRUE when done. */
BOOL ole_paste(void)
{
    WOBJ *o;
    char name[9];
    const char *proto;
    OLESTATUS st;
    if (!lhdoc)
        return FALSE;
    if (OleQueryCreateFromClip("StdFileEditing", olerender_draw, 0) == OLE_OK)
        proto = "StdFileEditing";
    else if (!IsClipboardFormatAvailable(CF_TEXT) &&
             OleQueryCreateFromClip("Static", olerender_draw, 0) == OLE_OK)
        proto = "Static";
    else
        return FALSE;
    o = new_obj_para((WORD)(proto[0] == 'S' && proto[1] == 't' && proto[2] == 'a' ? 1 : 2), name);
    if (!o)
        return TRUE;
    if (!OpenClipboard(g_frame)) {
        created(o, OLE_ERROR_GENERIC, FALSE);
        return TRUE;
    }
    st = OleCreateFromClip(proto, &o->cl, lhdoc, name, &o->obj, olerender_draw, 0);
    CloseClipboard();
    if (created(o, st, FALSE)) {
        o->dirty = TRUE;
        store(o);
    }
    return TRUE;
}

/* ---- links: Paste Link and Edit > Links (WR30) ---- */

/* Paste Link: enabled when the clipboard offers a link (ObjectLink: WR30
   E1); the object a linked one (header type 3, stream format 1) */
BOOL ole_can_pastelink(void)
{
    return lhdoc && OleQueryLinkFromClip("StdFileEditing", olerender_draw, 0) == OLE_OK;
}

void ole_pastelink(void)
{
    WOBJ *o;
    char name[9];
    OLESTATUS st;
    if (!ole_can_pastelink())
        return;
    /* the caret off until it blinks, as after Paste (WR30 L1) */
    view_caret_defer();
    undo_save(IDS_EDITING);
    o = new_obj_para(3, name);
    if (!o)
        return;
    if (!OpenClipboard(g_frame)) {
        created(o, OLE_ERROR_GENERIC, FALSE);
        return;
    }
    st = OleCreateLinkFromClip("StdFileEditing", &o->cl, lhdoc, name, &o->obj, olerender_draw, 0);
    CloseClipboard();
    if (created(o, st, FALSE)) {
        o->dirty = TRUE;
        store(o);
    }
    g_doc.dirty = TRUE;
}

/* The Links box (the original's DTPROP): one line per linked object,
   "class name<tab>document<tab>item<tab>update", the class's name from
   the registration database ("Paintbrush Picture"), the document without
   its path, the update "Automatic", "Manual" or "Unavailable" (strings
   34-36; WR30 K1). Automatic and Manual set the selected links' update
   option; Update Now updates them (a failure: string 8470, the link
   "Unavailable"); Cancel Link turns them into static pictures; Change
   Link names another document (COMMDLG Open); Activate and Edit open
   them. UNVERIFIED: whether Cancel undoes what the box did (here every
   button acts at once). */
#define LK_LIST     265
#define LK_AUTO     258
#define LK_MANUAL   259
#define LK_UPDATE   1031
#define LK_CANCEL   1032
#define LK_CHANGE   262
#define LK_ACTIVATE 273
#define LK_EDIT     1030

static HLOCAL hlinks;                   /* WOBJ * of each line */
static int nlinks;

static WOBJ *link_obj(int i)
{
    WOBJ *o = ((WOBJ **)LocalLock(hlinks))[i];
    LocalUnlock(hlinks);
    return o;
}

static UINT cf_objectlink(void)
{
    return RegisterClipboardFormat("ObjectLink");
}

/* the object's class, document and item (ObjectLink) */
static BOOL link_names(WOBJ *o, char *cls, char *doc, char *item)
{
    HANDLE h = NULL;
    char FAR *p;
    cls[0] = doc[0] = item[0] = 0;
    if (!o->obj || OleGetData(o->obj, cf_objectlink(), &h) != OLE_OK || !h)
        return FALSE;
    p = GlobalLock(h);
    if (!p)
        return FALSE;
    s_cpy(cls, p, 64);
    p += s_len(p) + 1;
    s_cpy(doc, p, PATH_MAX_DOS);
    p += s_len(p) + 1;
    s_cpy(item, p, 64);
    GlobalUnlock(h);
    return TRUE;
}

static void link_line(HWND d, int i, BOOL replace)
{
    WOBJ *o = link_obj(i);
    char cls[65], doc[PATH_MAX_DOS], item[65], name[80], line[300], *b;
    LONG cb = sizeof name;
    OLEOPT_UPDATE opt = oleupdate_always;
    link_names(o, cls, doc, item);
    if (RegQueryValue(HKEY_CLASSES_ROOT, cls, name, &cb) != ERROR_SUCCESS || !name[0])
        s_cpy(name, cls, sizeof name);
    for (b = doc; *b; b++)
        ;
    while (b > doc && b[-1] != '\\' && b[-1] != ':')
        b--;
    s_cpy(line, name, sizeof line);
    s_cat(line, "\t", sizeof line);
    s_cat(line, b, sizeof line);
    s_cat(line, "\t", sizeof line);
    s_cat(line, item, sizeof line);
    s_cat(line, "\t", sizeof line);
    if (o->obj)
        OleGetLinkUpdateOptions(o->obj, &opt);
    load_str(o->unavail ? IDS_UNAVAILABLE : opt == oleupdate_always ? IDS_AUTOMATIC : IDS_MANUAL,
             line + s_len(line), (int)(sizeof line - s_len(line)));
    if (replace) {
        BOOL sel = (BOOL)SendDlgItemMessage(d, LK_LIST, LB_GETSEL, i, 0);
        SendDlgItemMessage(d, LK_LIST, LB_DELETESTRING, i, 0);
        SendDlgItemMessage(d, LK_LIST, LB_INSERTSTRING, i, (LPARAM)(LPSTR)line);
        SendDlgItemMessage(d, LK_LIST, LB_SETSEL, sel, MAKELPARAM(i, 0));
    } else {
        SendDlgItemMessage(d, LK_LIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)line);
    }
}

/* the radio buttons show the first selected link's option; with no
   link selected they and the buttons for links are grayed (WR30 K3) */
static void link_radios(HWND d)
{
    static const int ids[] = { LK_AUTO, LK_MANUAL, LK_UPDATE, LK_CANCEL, LK_CHANGE,
                               LK_ACTIVATE, LK_EDIT };
    int i, any = 0;
    for (i = 0; i < nlinks; i++)
        if (SendDlgItemMessage(d, LK_LIST, LB_GETSEL, i, 0))
            any = 1;
    for (i = 0; i < (int)(sizeof ids / sizeof ids[0]); i++)
        EnableWindow(GetDlgItem(d, ids[i]), any);
    for (i = 0; i < nlinks; i++)
        if (SendDlgItemMessage(d, LK_LIST, LB_GETSEL, i, 0)) {
            WOBJ *o = link_obj(i);
            OLEOPT_UPDATE opt = oleupdate_always;
            if (o->obj)
                OleGetLinkUpdateOptions(o->obj, &opt);
            CheckRadioButton(d, LK_AUTO, LK_MANUAL, opt == oleupdate_always ? LK_AUTO : LK_MANUAL);
            return;
        }
    CheckRadioButton(d, LK_AUTO, LK_MANUAL, 0);
}

static ATOM32 chp_plain(DOC *d, ATOM32 a, WORD unused)
{
    CHPX c;
    (void)a;
    (void)unused;
    chp_default(&c);
    return chp_atom(d, &c);
}

/* a linked object made a static one (Cancel Link); its characters lose
   their properties (WR30C: the run's FOD FFFFh) */
static BOOL link_cancel(WOBJ *o)
{
    LPOLEOBJECT st = NULL;
    char name[9];
    OLESTATUS r;
    DWORD pf, pl;
    if (!o->obj)
        return FALSE;
    obj_name(name, o->num);
    r = OleObjectConvert(o->obj, "Static", &o->cl, lhdoc, name, &st);
    if (r == OLE_WAIT_FOR_RELEASE)
        wait_release(st, r);
    else if (r != OLE_OK)
        return FALSE;
    if (!st)
        return FALSE;
    wait_release(o->obj, OleDelete(o->obj));
    o->obj = st;
    if (find_para(o->num, &pf, &pl)) {
        WORD one = 1;
        doc_put(&g_doc, pf + 6, &one, 2);
    }
    o->dirty = TRUE;
    store(o);
    if (find_para(o->num, &pf, &pl))
        doc_set_chp(&g_doc, pf, pl, chp_plain, 0);
    return TRUE;
}

static void link_each(HWND d, WORD id)
{
    int i;
    for (i = 0; i < nlinks; i++) {
        WOBJ *o;
        OLESTATUS r;
        if (!SendDlgItemMessage(d, LK_LIST, LB_GETSEL, i, 0))
            continue;
        o = link_obj(i);
        if (!o->obj)
            continue;
        switch (id) {
        case LK_AUTO:
        case LK_MANUAL:
            r = OleSetLinkUpdateOptions(o->obj, id == LK_AUTO ? oleupdate_always : oleupdate_oncall);
            wait_release(o->obj, r);
            o->dirty = TRUE;
            store(o);
            break;
        case LK_UPDATE:
            o->relErr = OLE_OK;
            r = OleUpdate(o->obj);
            if (r == OLE_WAIT_FOR_RELEASE) {
                wait_release(o->obj, r);
                r = o->relErr;
            }
            if (r != OLE_OK) {
                msgbox(d, IDS_NOSOURCE, NULL, MB_OK | MB_ICONEXCLAMATION);
                o->unavail = TRUE;
            } else {
                o->unavail = FALSE;
                o->dirty = TRUE;
                store(o);
            }
            break;
        default:                        /* Activate, Edit */
            wait_release(o->obj, OleActivate(o->obj, OLEVERB_PRIMARY, TRUE, TRUE, g_docwnd, NULL));
            break;
        }
        if (id != LK_ACTIVATE && id != LK_EDIT)
            link_line(d, i, TRUE);
    }
    g_doc.dirty = TRUE;
}

static void link_change(HWND d)
{
    OPENFILENAME ofn;
    char path[PATH_MAX_DOS];
    int i;
    path[0] = 0;
    m_set(&ofn, 0, sizeof ofn);
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = d;
    ofn.lpstrFilter = "All Files (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = sizeof path;
    ofn.Flags = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST;
    if (!GetOpenFileName(&ofn))
        return;
    for (i = 0; i < nlinks; i++) {
        WOBJ *o;
        char cls[65], doc[PATH_MAX_DOS], item[65];
        HGLOBAL h;
        char FAR *p;
        int n;
        if (!SendDlgItemMessage(d, LK_LIST, LB_GETSEL, i, 0))
            continue;
        o = link_obj(i);
        if (!link_names(o, cls, doc, item))
            continue;
        n = s_len(cls) + s_len(path) + s_len(item) + 4;
        h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, n);
        if (!h)
            continue;
        p = GlobalLock(h);
        s_cpy(p, cls, n);
        s_cpy(p + s_len(cls) + 1, path, n);
        s_cpy(p + s_len(cls) + s_len(path) + 2, item, n);
        GlobalUnlock(h);
        wait_release(o->obj, OleSetData(o->obj, cf_objectlink(), h));
        wait_release(o->obj, OleUpdate(o->obj));
        o->dirty = TRUE;
        store(o);
        link_line(d, i, TRUE);
    }
    g_doc.dirty = TRUE;
}

BOOL CALLBACK __export LinksDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    int i;
    switch (msg) {
    case WM_INITDIALOG:
        for (i = 0; i < nlinks; i++)
            link_line(d, i, FALSE);
        /* every link selected (WR30 K1: the one there highlighted) */
        if (nlinks)
            SendDlgItemMessage(d, LK_LIST, LB_SELITEMRANGE, TRUE, MAKELPARAM(0, nlinks - 1));
        link_radios(d);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case LK_LIST:
            if (HIWORD(lp) == LBN_SELCHANGE)
                link_radios(d);
            return TRUE;
        case LK_AUTO:
        case LK_MANUAL:
            CheckRadioButton(d, LK_AUTO, LK_MANUAL, wp);
            link_each(d, wp);
            return TRUE;
        case LK_UPDATE:
        case LK_ACTIVATE:
        case LK_EDIT:
            link_each(d, wp);
            return TRUE;
        case LK_CANCEL:
            for (i = nlinks - 1; i >= 0; i--)
                if (SendDlgItemMessage(d, LK_LIST, LB_GETSEL, i, 0)) {
                    /* off the list only once it is a picture: a link that
                       could not be converted stays a link */
                    WOBJ **t;
                    int k;
                    if (!link_cancel(link_obj(i)))
                        continue;
                    t = (WOBJ **)LocalLock(hlinks);
                    for (k = i; k + 1 < nlinks; k++)
                        t[k] = t[k + 1];
                    LocalUnlock(hlinks);
                    nlinks--;
                    SendDlgItemMessage(d, LK_LIST, LB_DELETESTRING, i, 0);
                }
            g_doc.dirty = TRUE;
            link_radios(d);
            return TRUE;
        case LK_CHANGE:
            link_change(d);
            return TRUE;
        case IDOK:
        case IDCANCEL:
            EndDialog(d, wp);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

void cmd_links(void)
{
    DWORD i, pf, pl;
    ATOM32 a;
    PAPX p;
    FARPROC fp;
    if (!lhdoc)
        return;
    nlinks = 0;
    hlinks = LocalAlloc(LMEM_MOVEABLE, sizeof(WOBJ *));
    if (!hlinks)
        return;
    for (i = 0; i < g_doc.nparas; i++) {
        WORD type = 0, mm = 0;
        WOBJ *o;
        HLOCAL h;
        para_get(&g_doc, i, &pf, &pl, &a);
        pap_decode(&g_doc, a, &p);
        if (!p.fGraphics || pl < pf + PICHDR || pl > g_doc.cpMac)
            continue;
        doc_get(&g_doc, pf, (char FAR *)&mm, 2);
        doc_get(&g_doc, pf + 6, (char FAR *)&type, 2);
        if (mm != 0xE4 || type != 3)
            continue;
        o = load(pf, pl);
        if (!o)
            continue;
        h = LocalReAlloc(hlinks, (nlinks + 1) * sizeof(WOBJ *), LMEM_MOVEABLE);
        if (!h)
            break;
        hlinks = h;
        ((WOBJ **)LocalLock(hlinks))[nlinks++] = o;
        LocalUnlock(hlinks);
    }
    undo_save(IDS_EDITING);
    fp = MakeProcInstance((FARPROC)LinksDlgProc, g_hinst);
    DialogBox(g_hinst, "DTPROP", g_frame, (DLGPROC)fp);
    FreeProcInstance(fp);
    LocalFree(hlinks);
    hlinks = NULL;
    nlinks = 0;
}

/* ---- Edit > Paste Special (WR32) ----
   The original's PASTESPECIAL box: with a link or an object on the
   clipboard (OwnerLink or ObjectLink) "Source:" shows its class's name
   (the registration database's, "Paintbrush Picture") and below it the
   document's name and the item ("ARCADE.BMP 0 0 40 20"); without one
   "Source:" is hidden and both are empty. "Data Type:" lists what can be
   pasted, first selected: "<class name> Object", "Picture" (a metafile),
   "Device Independent Bitmap", "Bitmap", "Text" (strings 112, 108, 109,
   107, 110; WR32 S1, S2). Paste Link is enabled for a link. Paste pastes
   the chosen type: an object embedded, a picture static. UNVERIFIED: Text
   chosen (pasted as by Paste), Picture or Bitmap chosen beside a DIB (the
   static object takes OLECLI's preferred picture). */
#define PS_PASTE    281
#define PS_LINK     282
#define PS_SOURCE   283
#define PS_CLASS    279
#define PS_NAME     280
#define PS_LIST     265

static WORD psKind[6];                  /* per list line: 0 object, else a format */
static int psN;

static BOOL clip_names(char *cls, char *doc, char *item)
{
    UINT f = RegisterClipboardFormat("OwnerLink");
    HANDLE h;
    char FAR *p;
    cls[0] = doc[0] = item[0] = 0;
    if (!IsClipboardFormatAvailable(f))
        f = RegisterClipboardFormat("ObjectLink");
    if (!IsClipboardFormatAvailable(f) || !OpenClipboard(g_frame))
        return FALSE;
    h = GetClipboardData(f);
    p = h ? GlobalLock(h) : NULL;
    if (p) {
        s_cpy(cls, p, 64);
        p += s_len(p) + 1;
        s_cpy(doc, p, PATH_MAX_DOS);
        p += s_len(p) + 1;
        s_cpy(item, p, 64);
        GlobalUnlock(h);
    }
    CloseClipboard();
    return cls[0] != 0;
}

BOOL CALLBACK __export PasteSpecialDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    char cls[65], doc[PATH_MAX_DOS], item[65], name[80], s[120], *b;
    LONG cb = sizeof name;
    int i;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        psN = 0;
        if (clip_names(cls, doc, item)) {
            if (RegQueryValue(HKEY_CLASSES_ROOT, cls, name, &cb) != ERROR_SUCCESS || !name[0])
                s_cpy(name, cls, sizeof name);
            SetDlgItemText(d, PS_CLASS, name);
            for (b = doc; *b; b++)
                ;
            while (b > doc && b[-1] != '\\' && b[-1] != ':')
                b--;
            s_cpy(s, b, sizeof s);
            s_cat(s, " ", sizeof s);
            s_cat(s, item, sizeof s);
            SetDlgItemText(d, PS_NAME, s);
            if (OleQueryCreateFromClip("StdFileEditing", olerender_draw, 0) == OLE_OK ||
                ole_can_pastelink()) {
                s_cpy(s, name, sizeof s);
                s_cat(s, " ", sizeof s);
                load_str(IDS_FMTOBJECT, s + s_len(s), (int)(sizeof s - s_len(s)));
                SendDlgItemMessage(d, PS_LIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s);
                psKind[psN++] = 0;
            }
        } else {
            ShowWindow(GetDlgItem(d, PS_SOURCE), SW_HIDE);
        }
        {
            static const WORD fmt[4] = { CF_METAFILEPICT, CF_DIB, CF_BITMAP, CF_TEXT };
            static const WORD ids[4] = { IDS_FMTPICTURE, IDS_FMTDIB, IDS_FMTBITMAP, IDS_FMTTEXT };
            for (i = 0; i < 4; i++)
                if (IsClipboardFormatAvailable(fmt[i])) {
                    load_str(ids[i], s, sizeof s);
                    SendDlgItemMessage(d, PS_LIST, LB_ADDSTRING, 0, (LPARAM)(LPSTR)s);
                    psKind[psN++] = fmt[i];
                }
        }
        SendDlgItemMessage(d, PS_LIST, LB_SETCURSEL, 0, 0);
        EnableWindow(GetDlgItem(d, PS_LINK), ole_can_pastelink());
        return TRUE;
    case WM_COMMAND:
        if (wp == PS_LIST && HIWORD(lp) == LBN_DBLCLK)
            wp = PS_PASTE;
        if (wp == PS_PASTE) {
            i = (int)SendDlgItemMessage(d, PS_LIST, LB_GETCURSEL, 0, 0);
            EndDialog(d, i >= 0 && i < psN ? 100 + i : IDCANCEL);
            return TRUE;
        }
        if (wp == PS_LINK || wp == IDCANCEL) {
            EndDialog(d, wp);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

void cmd_pastespecial(void)
{
    FARPROC fp = MakeProcInstance((FARPROC)PasteSpecialDlgProc, g_hinst);
    int r = DialogBox(g_hinst, "PASTESPECIAL", g_frame, (DLGPROC)fp);
    FreeProcInstance(fp);
    if (r == PS_LINK) {
        ole_pastelink();
    } else if (r >= 100 && r - 100 < psN) {
        WORD k = psKind[r - 100];
        if (!k) {
            cmd_paste();                /* the object as Paste embeds it */
        } else if (k == CF_TEXT) {
            /* the text, though an object is there too (Paste would take
               the object) */
            view_caret_defer();
            undo_end_typing();
            cmd_paste_text();
        } else if (lhdoc) {
            WOBJ *o;
            char name[9];
            OLESTATUS st;
            view_caret_defer();
            undo_save(IDS_EDITING);
            o = new_obj_para(1, name);
            if (!o)
                return;
            if (!OpenClipboard(g_frame)) {
                created(o, OLE_ERROR_GENERIC, FALSE);
                return;
            }
            st = OleCreateFromClip("Static", &o->cl, lhdoc, name, &o->obj, olerender_draw, 0);
            CloseClipboard();
            if (created(o, st, FALSE)) {
                o->dirty = TRUE;
                store(o);
            }
            g_doc.dirty = TRUE;
        }
    }
}

/* ---- links when a document is opened (WR33) ----
   A document with automatic links asks "This document contains links to
   other documents. Do you want to update links now?" (string 8473, Yes
   and No, the exclamation icon); Yes updates them, and when some cannot
   be updated DTINVALIDLINK ("Linked document is unavailable.", one link)
   or DTINVALIDLINKS (several) offers OK or Links..., which opens the
   Links box with them "Unavailable". UNVERIFIED: whether manual links
   count, and which box several links with one failure give. */
BOOL CALLBACK __export InvalidLinkDlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    if (msg == WM_INITDIALOG)
        return TRUE;
    if (msg == WM_COMMAND && (wp == IDOK || wp == IDCANCEL || wp == 262)) {
        EndDialog(d, wp);
        return TRUE;
    }
    return FALSE;
}

/* the linked object of paragraph i, loaded; NULL if it is none */
static WOBJ *para_link(DWORD i)
{
    DWORD pf, pl;
    ATOM32 a;
    PAPX p;
    WORD type = 0, mm = 0;
    para_get(&g_doc, i, &pf, &pl, &a);
    pap_decode(&g_doc, a, &p);
    if (!p.fGraphics || pl < pf + PICHDR || pl > g_doc.cpMac)
        return NULL;
    doc_get(&g_doc, pf, (char FAR *)&mm, 2);
    doc_get(&g_doc, pf + 6, (char FAR *)&type, 2);
    if (mm != 0xE4 || type != 3)
        return NULL;
    return load(pf, pl);
}

void ole_opened(int show)
{
    DWORD i;
    int n = 0, bad = 0, r;
    WOBJ *o;
    if (!lhdoc)
        return;
    for (i = 0; i < g_doc.nparas; i++) {
        OLEOPT_UPDATE opt = oleupdate_oncall;
        o = para_link(i);
        if (o && o->obj)
            OleGetLinkUpdateOptions(o->obj, &opt);
        if (o && opt == oleupdate_always)
            n++;
    }
    if (!n || msgbox(g_frame, IDS_UPDATELINKS, NULL, MB_YESNO | MB_ICONEXCLAMATION) != IDYES)
        return;
    /* the window shows, its text not drawn while the links update and
       while a box says some could not be (WR33 O2) */
    g_holdPaint = TRUE;
    if (!IsWindowVisible(g_frame))
        ShowWindow(g_frame, show);
    for (i = 0; i < g_doc.nparas; i++) {
        OLESTATUS st;
        o = para_link(i);
        if (!o)
            continue;
        if (!o->obj) {
            o->unavail = TRUE;
            bad++;
            continue;
        }
        /* the automatic links only: manual ones are updated on request
           (SDK vol. 1, 6.3.2: "list any objects with manual links so that
           the user can update them; automatically update any automatic
           links") */
        {
            OLEOPT_UPDATE opt = oleupdate_oncall;
            OleGetLinkUpdateOptions(o->obj, &opt);
            if (opt != oleupdate_always)
                continue;
        }
        o->relErr = OLE_OK;
        st = OleUpdate(o->obj);
        if (st == OLE_WAIT_FOR_RELEASE) {
            wait_release(o->obj, st);
            st = o->relErr;
        }
        if (st != OLE_OK) {
            o->unavail = TRUE;
            bad++;
        }
    }
    if (!bad) {
        g_holdPaint = FALSE;
        InvalidateRect(g_docwnd, NULL, TRUE);
        return;
    }
    {
        FARPROC fp = MakeProcInstance((FARPROC)InvalidLinkDlgProc, g_hinst);
        r = DialogBox(g_hinst, n > 1 ? "DTINVALIDLINKS" : "DTINVALIDLINK", g_frame, (DLGPROC)fp);
        FreeProcInstance(fp);
    }
    g_holdPaint = FALSE;
    InvalidateRect(g_docwnd, NULL, TRUE);
    if (r == 262)
        cmd_links();
}

/* ---- the Edit menu's object item (WR33 O3) ----
   With a linked or embedded object selected the item names its verb and
   class: "Edit Paintbrush Picture &Object" (the verb and the class's name
   from the registration database), command 5122 for the first verb;
   choosing it does the verb. With several verbs the item is a popup
   "<class name> &Object" of the verbs (UNVERIFIED: its look and IDs, as
   5122 on). A static picture: "&Object", grayed (WR7). */
#define OBJ_VERB0   (IDM_OBJECT + 2)
#define OBJ_VERBS   16

/* the selected object's class name and its verbs; FALSE: none selected
   that has verbs */
static BOOL sel_verbs(char *name, char verbs[][40], int *n, DWORD *ppf, DWORD *ppl)
{
    DWORD pf, pl;
    ATOM32 a;
    PAPX p;
    WORD type = 0, mm = 0;
    WOBJ *o;
    char cls[65], key[120];
    LONG cb;
    HANDLE h = NULL;
    char FAR *q;
    *n = 0;
    if (!lhdoc)
        return FALSE;
    para_at(&g_doc, g_selFirst, &pf, &pl, &a);
    pap_decode(&g_doc, a, &p);
    if (!p.fGraphics || g_selFirst != pf || g_selLim != pl || pl < pf + PICHDR)
        return FALSE;
    doc_get(&g_doc, pf, (char FAR *)&mm, 2);
    doc_get(&g_doc, pf + 6, (char FAR *)&type, 2);
    if (mm != 0xE4 || (type != 2 && type != 3))
        return FALSE;
    o = load(pf, pl);
    if (!o || !o->obj)
        return FALSE;
    if (OleGetData(o->obj, RegisterClipboardFormat(type == 3 ? "ObjectLink" : "OwnerLink"), &h) != OLE_OK ||
        !h || !(q = GlobalLock(h)))
        return FALSE;
    s_cpy(cls, q, sizeof cls);
    GlobalUnlock(h);
    cb = 80;
    if (RegQueryValue(HKEY_CLASSES_ROOT, cls, name, &cb) != ERROR_SUCCESS || !name[0])
        s_cpy(name, cls, 80);
    for (*n = 0; *n < OBJ_VERBS; (*n)++) {
        char num[8];
        s_cpy(key, cls, sizeof key);
        s_cat(key, "\\protocol\\StdFileEditing\\verb\\", sizeof key);
        s_utoa(num, *n);
        s_cat(key, num, sizeof key);
        cb = 40;
        if (RegQueryValue(HKEY_CLASSES_ROOT, key, verbs[*n], &cb) != ERROR_SUCCESS || !verbs[*n][0])
            break;
    }
    if (ppf)
        *ppf = pf;
    if (ppl)
        *ppl = pl;
    return *n > 0;
}

/* the Edit menu (its item 9 is the object item) */
void ole_menu(HMENU m)
{
    char name[80], verbs[OBJ_VERBS][40], s[160], obj[32];
    int n, i;
    UINT id = GetMenuItemID(m, 9);
    HMENU sub;
    if (GetMenuItemID(m, 8) != IDM_LINKS)
        return;
    if (id == (UINT)-1 && (sub = GetSubMenu(m, 9)) != NULL)
        DestroyMenu(sub);
    if (!sel_verbs(name, verbs, &n, NULL, NULL)) {
        load_str(IDS_OBJECTNONE, s, sizeof s);
        ModifyMenu(m, 9, MF_BYPOSITION | MF_STRING | MF_GRAYED, IDM_OBJECT, s);
        return;
    }
    load_str(IDS_OBJECTNONE, obj, sizeof obj);  /* "&Object" */
    if (n == 1) {
        s_cpy(s, verbs[0], sizeof s);
        s_cat(s, " ", sizeof s);
        s_cat(s, name, sizeof s);
        s_cat(s, " ", sizeof s);
        s_cat(s, obj, sizeof s);
        ModifyMenu(m, 9, MF_BYPOSITION | MF_STRING, OBJ_VERB0, s);
        return;
    }
    sub = CreatePopupMenu();
    for (i = 0; i < n; i++)
        AppendMenu(sub, MF_STRING, OBJ_VERB0 + i, verbs[i]);
    s_cpy(s, name, sizeof s);
    s_cat(s, " ", sizeof s);
    s_cat(s, obj, sizeof s);
    ModifyMenu(m, 9, MF_BYPOSITION | MF_POPUP, (UINT)sub, s);
}

/* a verb chosen from the menu: id OBJ_VERB0 + verb; FALSE if not one */
BOOL ole_verb(WORD id)
{
    char name[80], verbs[OBJ_VERBS][40];
    int n;
    DWORD pf, pl;
    WOBJ *o;
    if (id < OBJ_VERB0 || id >= OBJ_VERB0 + OBJ_VERBS)
        return FALSE;
    if (!sel_verbs(name, verbs, &n, &pf, &pl) || id - OBJ_VERB0 >= n)
        return TRUE;
    o = load(pf, pl);
    if (o && o->obj) {
        OLESTATUS st;
        o->relErr = OLE_OK;
        st = OleActivate(o->obj, id - OBJ_VERB0, TRUE, TRUE, g_docwnd, NULL);
        if (st == OLE_WAIT_FOR_RELEASE) {
            wait_release(o->obj, st);
            st = o->relErr;
        }
        /* a link whose document cannot be opened (WR33 O4) */
        if (st != OLE_OK && st != OLE_WAIT_FOR_RELEASE) {
            FARPROC fp = MakeProcInstance((FARPROC)InvalidLinkDlgProc, g_hinst);
            int r;
            o->unavail = TRUE;
            r = DialogBox(g_hinst, "DTINVALIDLINK", g_frame, (DLGPROC)fp);
            FreeProcInstance(fp);
            if (r == 262)
                cmd_links();
            return TRUE;
        }
        host_names(o->obj);
    }
    return TRUE;
}
