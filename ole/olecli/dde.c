/*
 * dde.c - OLECLI's conversations with OLE servers (ARCHITECTURE.md 16.3).
 *
 * The OLE 1.0 protocol is DDE (Windows 3.1 SDK, "DDE" and the OLE
 * protocol appendix); the exact sequences here are the ones probe OC1/
 * OCSPY observed between Microsoft's OLECLI and OLESVR servers
 * (Paintbrush, Sound Recorder):
 *
 *  - two kinds of hidden top-level windows: OleSrvrWndClass (title "")
 *    for the system topic, OleDocWndClass (title "Window Name") for a
 *    document; INITIATE is broadcast (SendMessage to -1);
 *  - the system topic is "OLEsystem", then "System"; when no server
 *    answers, the window is destroyed, the server is started with
 *    LoadModule("<server> -Embedding [file]") and a new window initiates;
 *  - an operation is a sequence of steps; each posted message waits for
 *    its ACK (or DATA); then OLE_RELEASE.
 *
 * An operation is a list of STEPs (olecli.h). dde_run executes steps until
 * one has to wait for a posted answer: the API then returns
 * OLE_WAIT_FOR_RELEASE and the window procedure continues the list as the
 * answers come; at the end the client gets OLE_RELEASE.
 */
#include "olecli.h"

#define SRVR_CLASS "OleSrvrWndClass"
#define DOC_CLASS "OleDocWndClass"

/* what a step waits for */
enum { W_NONE, W_ACK, W_DATA, W_TERM, W_DOCTERM, W_SYSTERM, W_SYSTERM_KEEP };

static HWND g_initiating;       /* the window whose INITIATE is out */
static HWND g_answer;           /* the first server that answered */

LRESULT OLEAPI OleWndProc(HWND w, UINT m, WPARAM wp, LPARAM lp);

BOOL dde_register(HINSTANCE inst)
{
    WNDCLASS wc;
    wc.style = CS_GLOBALCLASS;
    wc.lpfnWndProc = OleWndProc;
    wc.cbClsExtra = 0;
    wc.cbWndExtra = 4;
    wc.hInstance = inst;
    wc.hIcon = NULL;
    wc.hCursor = NULL;
    wc.hbrBackground = NULL;
    wc.lpszMenuName = NULL;
    wc.lpszClassName = SRVR_CLASS;
    if (!RegisterClass(&wc))
        return FALSE;
    wc.lpszClassName = DOC_CLASS;
    return RegisterClass(&wc);
}

void dde_unregister(HINSTANCE inst)
{
    UnregisterClass(SRVR_CLASS, inst);
    UnregisterClass(DOC_CLASS, inst);
}

static void clear_steps(LPOBJ o);
static HWND make_window(LPOBJ o, BOOL doc)
{
    HWND w = CreateWindow(doc ? DOC_CLASS : SRVR_CLASS, doc ? "Window Name" : "",
                          WS_OVERLAPPED, 0, 0, 0, 0, NULL, NULL, g_inst, NULL);
    if (w)
        SetWindowLong(w, 0, (LONG)o);
    return w;
}

static void kill_window(HWND FAR *w)
{
    if (*w && IsWindow(*w)) {
        SetWindowLong(*w, 0, 0);
        DestroyWindow(*w);
    }
    *w = NULL;
}

/* INITIATE app/topic from w; the first answer wins (others are
   terminated, as DDE requires) */
static HWND initiate(HWND w, LPCSTR app, LPCSTR topic)
{
    ATOM a = GlobalAddAtom(app), t = GlobalAddAtom(topic);
    HWND r;
    /* the library's data is every task's: a task answering this broadcast
       may initiate a conversation of its own through OLECLI meanwhile
       (SendMessage nests), so the outer one's state is kept */
    HWND prev_i = g_initiating, prev_a = g_answer;
    if (!w) {                           /* (no window: nobody to answer to) */
        if (a)
            GlobalDeleteAtom(a);
        if (t)
            GlobalDeleteAtom(t);
        return NULL;
    }
    g_initiating = w;
    g_answer = NULL;
    SendMessage((HWND)-1, WM_DDE_INITIATE, (WPARAM)w, MAKELONG(a, t));
    r = g_answer;
    g_initiating = prev_i;
    g_answer = prev_a;
    if (a)
        GlobalDeleteAtom(a);
    if (t)
        GlobalDeleteAtom(t);
    return r;
}

/* ---- the step list ---- */

static STEP FAR *steps(LPOBJ o)
{
    return (STEP FAR *)GlobalLock(o->hsteps);
}

/* a POKE's data: the DDEPOKE block and, for a picture, the handle in it */
void poke_free(WORD cf, HGLOBAL b)
{
    BYTE FAR *p;
    if (!b)
        return;
    p = (BYTE FAR *)GlobalLock(b);
    if (p && (cf == CF_METAFILEPICT || cf == CF_BITMAP || cf == CF_PALETTE)) {
        HANDLE h = *(HANDLE FAR *)(p + 4);
        if (h && cf == CF_METAFILEPICT) {
            METAFILEPICT FAR *m = (METAFILEPICT FAR *)GlobalLock(h);
            if (m) {
                DeleteMetaFile(m->hMF);
                GlobalUnlock(h);
            }
            GlobalFree(h);
        } else if (h)
            DeleteObject(h);
    }
    if (p)
        GlobalUnlock(b);
    GlobalFree(b);
}

/* a step's data that will not be sent */
static void step_data_free(WORD op, WORD fmt, HGLOBAL data)
{
    if (!data)
        return;
    if (op == ST_POKE)
        poke_free(fmt, data);
    else
        GlobalFree(data);
}

/* FALSE when there is no memory for the step (its data is freed) */
BOOL dde_add(LPOBJ o, WORD op, WORD fmt, HGLOBAL data, WORD arg)
{
    STEP FAR *s;
    WORD cap = o->hsteps ? (WORD)(GlobalSize(o->hsteps) / sizeof(STEP)) : 0;
    /* a command or a POKE whose data there was no memory for is not sent */
    if (!data && (op == ST_EXEC || op == ST_SYS_EXEC || op == ST_POKE)) {
        o->no_memory = TRUE;
        return FALSE;
    }
    if (o->nsteps >= cap) {
        HGLOBAL h;
        cap = cap ? cap * 2 : 8;
        h = o->hsteps ? GlobalReAlloc(o->hsteps, cap * sizeof(STEP), GMEM_MOVEABLE)
                      : GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, cap * sizeof(STEP));
        if (!h) {
            step_data_free(op, fmt, data);
            o->no_memory = TRUE;
            return FALSE;
        }
        o->hsteps = h;
    }
    s = steps(o);
    s[o->nsteps].op = op;
    s[o->nsteps].fmt = fmt;
    s[o->nsteps].data = data;
    s[o->nsteps].arg = arg;
    o->nsteps++;
    GlobalUnlock(o->hsteps);
    return TRUE;
}

/* insert a step right after the current one (FALSE: no memory; the data
   is freed) */
static BOOL insert_next(LPOBJ o, WORD op, WORD fmt, HGLOBAL data, WORD arg)
{
    STEP FAR *s;
    WORD i;
    if (!dde_add(o, ST_NONE, 0, NULL, 0)) {
        step_data_free(op, fmt, data);
        return FALSE;
    }
    s = steps(o);
    for (i = o->nsteps - 1; i > o->cur + 1; i--)
        s[i] = s[i - 1];
    s[o->cur + 1].op = op;
    s[o->cur + 1].fmt = fmt;
    s[o->cur + 1].data = data;
    s[o->cur + 1].arg = arg;
    GlobalUnlock(o->hsteps);
    return TRUE;
}

/* free the data of steps from..to-1; a POKE the server has (posted, its
   ACK not in) stays: after an ACK the client frees it, but the server may
   already own a picture in it */
static void drop_steps(LPOBJ o, WORD from, WORD to)
{
    STEP FAR *s;
    WORD i;
    if (!o->hsteps)
        return;
    s = steps(o);
    for (i = from; i < to && i < o->nsteps; i++) {
        if (s[i].op == ST_POKE && i == o->cur && o->wait == W_ACK)
            continue;
        step_data_free(s[i].op, s[i].fmt, s[i].data);
        s[i].data = NULL;
    }
    GlobalUnlock(o->hsteps);
}

static void clear_steps(LPOBJ o)
{
    if (!o->hsteps)
        return;
    drop_steps(o, o->cur, o->nsteps);
    o->nsteps = o->cur = 0;
}

void dde_set_arg(LPOBJ o, WORD i, WORD arg)
{
    STEP FAR *s = steps(o);
    s[i].arg = arg;
    GlobalUnlock(o->hsteps);
}

BOOL file_exists(LPCSTR f)
{
    OFSTRUCT of;
    return OpenFile(f, &of, OF_EXIST) != HFILE_ERROR;
}

OLESTATUS dde_start(LPOBJ o, OLE_RELEASE_METHOD m)
{
    clear_steps(o);
    o->launched_now = FALSE;
    o->rel_method = m;
    o->rel_error = OLE_OK;
    return OLE_OK;
}

/* "[cmd("a","b","c")]" with the quoted arguments given (NULL: fewer) */
HGLOBAL dde_exec_str(LPCSTR cmd, LPCSTR a, LPCSTR b)
{
    WORD n = slen(cmd) + slen(a) + slen(b) + 16;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, n);
    LPSTR p;
    if (!h)
        return NULL;
    p = (LPSTR)GlobalLock(h);
    lstrcpy(p, "[");
    lstrcat(p, cmd);
    if (a) {
        lstrcat(p, "(\"");
        lstrcat(p, a);
        lstrcat(p, "\"");
        if (b) {
            lstrcat(p, ",\"");
            lstrcat(p, b);
            lstrcat(p, "\"");
        }
        lstrcat(p, ")");
    }
    lstrcat(p, "]");
    GlobalUnlock(h);
    return h;
}

/* "[cmd("a","b","c")]" (StdNewFromTemplate) */
HGLOBAL dde_exec_str3(LPCSTR cmd, LPCSTR a, LPCSTR b, LPCSTR c)
{
    WORD n = slen(cmd) + slen(a) + slen(b) + slen(c) + 20;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, n);
    LPSTR p;
    if (!h)
        return NULL;
    p = (LPSTR)GlobalLock(h);
    lstrcpy(p, "[");
    lstrcat(p, cmd);
    lstrcat(p, "(\"");
    lstrcat(p, a);
    lstrcat(p, "\",\"");
    lstrcat(p, b);
    lstrcat(p, "\",\"");
    lstrcat(p, c);
    lstrcat(p, "\")]");
    GlobalUnlock(h);
    return h;
}

/* item names (step arg) */
static LPCSTR item_name(LPOBJ o, WORD arg, LPSTR buf, WORD cb)
{
    static const char *const names[] = {
        "", "/Save", "/Close", "StdDocumentName", "StdHostNames", "StdDocDimensions",
        "StdColorScheme", "StdTargetDevice"
    };
    if (arg == IT_LINK) {
        LPSTR s = gstr(o->hitem);
        lstrcpyn(buf, s, cb);
        gstr_unlock(o->hitem);
        return buf;
    }
    if (arg == IT_LINKSAVE || arg == IT_LINKCLOSE) {
        LPSTR s = gstr(o->hitem);
        lstrcpyn(buf, s, cb - 8);
        gstr_unlock(o->hitem);
        lstrcat(buf, arg == IT_LINKSAVE ? "/Save" : "/Close");
        return buf;
    }
    return names[arg];
}

/* ---- server start ---- */

static HINSTANCE launch(LPOBJ o, LPCSTR file, WORD show)
{
    char path[260];
    HGLOBAL ht;
    LPSTR tail;
    WORD showw[2];
    struct {
        WORD env;
        LPSTR tail;
        WORD FAR *show;
        DWORD reserved;
    } pb;
    LPSTR cls = gstr(o->hclass);
    BOOL ok = reg_server(cls, "StdFileEditing", path, sizeof path);
    HINSTANCE h;
    gstr_unlock(o->hclass);
    if (!ok)
        return NULL;
    /* The command tail is the string " -Embedding [file]" as it is: its
       first character, the space, is what LoadModule takes for the
       length byte (observed with OCSRV: the server's PSP tail has length
       32 and starts "-Embedding "; its command line is "-Embedding " for
       a new object, "-Embedding <file>" for a file). */
    ht = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 13 + slen(file) + 34);
    if (!ht)
        return NULL;
    tail = (LPSTR)GlobalLock(ht);
    lstrcpy(tail, " -Embedding ");
    if (file)
        lstrcat(tail, file);
    /* a file name that does not fit in those 32 bytes (more than 21
       characters) would be cut: then the length byte is the real length
       (at most 126, DOS's) and a CR ends the tail (UNVERIFIED what 3.1's
       OLECLI does there) */
    {
        WORD n = slen(tail) - 1;
        if (n > 32) {
            if (n > 126)
                n = 126;
            tail[0] = (char)n;
            tail[1 + n] = '\r';
            tail[2 + n] = 0;
        }
    }
    showw[0] = 2;
    showw[1] = show;
    pb.env = 0;
    pb.tail = tail;
    pb.show = showw;
    pb.reserved = 0;
    h = LoadModule(path, &pb);
    GlobalUnlock(ht);
    GlobalFree(ht);
    if ((UINT)h < 32)
        return NULL;
    return h;
}

/* initiate after a server start: it may take a while to register
   (UNVERIFIED how long OLECLI keeps trying; one answer was always there
   at once on the reference install) */
static HWND initiate_retry(HWND w, LPCSTR app, LPCSTR topic, HINSTANCE inst)
{
    DWORD end = GetTickCount() + 30000L, next = 0;
    HWND r;
    MSG msg;
    for (;;) {
        /* a broadcast every 100 ms, not on every pass (each one goes to
           every top-level window) */
        if ((long)(GetTickCount() - next) >= 0) {
            r = initiate(w, app, topic);
            if (r)
                return r;
            next = GetTickCount() + 100;
        }
        if ((long)(GetTickCount() - end) >= 0)
            return NULL;
        if (inst && !GetModuleUsage(inst))
            return NULL;
        if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                /* the client's: back in its queue, and no server */
                PostQuitMessage((int)msg.wParam);
                return NULL;
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        } else
            Yield();
    }
}

/* the current step's operation (ST_NONE: none) */
static WORD cur_op(LPOBJ o)
{
    STEP FAR *s;
    WORD op;
    if (!o->hsteps || o->cur >= o->nsteps)
        return ST_NONE;
    s = steps(o);
    op = s[o->cur].op;
    GlobalUnlock(o->hsteps);
    return op;
}

/* ---- running the steps ---- */

static void post_ack_neg(HWND to, HWND from, WORD item)
{
    PostMessage(to, WM_DDE_ACK, (WPARAM)from, MAKELONG(0, item));
}

enum { R_NEXT, R_WAIT, R_FAIL };

static int step_do(LPOBJ o, STEP FAR *s, OLESTATUS FAR *err)
{
    LPSTR cls;
    char buf[256];
    HWND r;
    switch (s->op) {
    case ST_NONE:
        return R_NEXT;

    case ST_CONNECT_SYS:
        if (o->hsrvsys && IsWindow(o->hsrvsys))
            return R_NEXT;
        cls = gstr(o->hclass);
        lstrcpyn(buf, cls, sizeof buf);
        gstr_unlock(o->hclass);
        kill_window(&o->hsys);          /* one whose server went silently */
        o->hsys = make_window(o, FALSE);
        r = initiate(o->hsys, buf, "OLEsystem");
        if (!r)
            r = initiate(o->hsys, buf, "System");
        if (!r) {
            HINSTANCE h;
            kill_window(&o->hsys);
            h = launch(o, NULL, s->arg);
            o->launched_now = TRUE;
            if (!h) {
                *err = OLE_ERROR_LAUNCH;
                return R_FAIL;
            }
            o->launched = h;
            o->hsys = make_window(o, FALSE);
            /* the client's messages are dispatched meanwhile: calls that
               would change or free the object are refused (OLE_BUSY) */
            o->in_step = TRUE;
            r = initiate_retry(o->hsys, buf, "OLEsystem", h);
            o->in_step = FALSE;
            if (!r) {
                kill_window(&o->hsys);
                *err = OLE_ERROR_COMM;
                return R_FAIL;
            }
        }
        o->hsrvsys = r;
        return R_NEXT;

    case ST_SYS_EXEC:
        if (!s->data) {                 /* no memory for the command */
            *err = OLE_ERROR_MEMORY;
            return R_FAIL;
        }
        o->wait = W_ACK;
        if (!PostMessage(o->hsrvsys, WM_DDE_EXECUTE, (WPARAM)o->hsys,
                         MAKELONG(0, s->data))) {
            *err = OLE_ERROR_COMM;
            return R_FAIL;
        }
        return R_WAIT;

    case ST_DOC_CONNECT:
        {
            HGLOBAL t = s->data ? s->data : o->htopic;
            LPSTR tp;
            cls = gstr(o->hclass);
            lstrcpyn(buf, cls, sizeof buf);
            gstr_unlock(o->hclass);
            kill_window(&o->hdoc);      /* one whose server went silently */
            o->hdoc = make_window(o, TRUE);
            tp = gstr(t);
            r = initiate(o->hdoc, buf, tp);
            gstr_unlock(t);
            if (!r) {
                kill_window(&o->hdoc);
                *err = s->arg ? s->arg : OLE_ERROR_OPEN;
                return R_FAIL;
            }
            o->hsrvdoc = r;
            o->open = TRUE;
            return R_NEXT;
        }

    case ST_CONNECT_DOC:
        /* a document by file name: a server that has it open answers its
           topic; else a running server is asked to open it; else one is
           started on it */
        {
            char file[260];
            LPSTR p;
            HINSTANCE h;
            if (o->hsrvdoc && IsWindow(o->hsrvdoc) && o->open)
                return R_NEXT;
            cls = gstr(o->hclass);
            lstrcpyn(buf, cls, sizeof buf);
            gstr_unlock(o->hclass);
            p = gstr(o->htopic);
            lstrcpyn(file, p, sizeof file);
            gstr_unlock(o->htopic);
            kill_window(&o->hdoc);
            o->hdoc = make_window(o, TRUE);
            r = initiate(o->hdoc, buf, file);
            if (r) {
                o->hsrvdoc = r;
                o->open = TRUE;
                return R_NEXT;
            }
            kill_window(&o->hdoc);
            if (o->hsys && o->hsrvsys && IsWindow(o->hsrvsys))
                /* the system conversation an earlier connect left open */
                r = o->hsrvsys;
            else {
                kill_window(&o->hsys);
                o->hsys = make_window(o, FALSE);
                r = initiate(o->hsys, buf, "OLEsystem");
                if (!r)
                    r = initiate(o->hsys, buf, "System");
            }
            if (r) {
                /* UNVERIFIED (not observed yet): StdOpenDocument on the
                   system topic, then the document */
                o->hsrvsys = r;
                if (!insert_next(o, ST_DOC_CONNECT, 0, NULL, 0) ||
                    !insert_next(o, ST_SYS_EXEC, 0,
                                 dde_exec_str("StdOpenDocument", file, NULL),
                                 OLE_ERROR_OPEN)) {
                    *err = OLE_ERROR_MEMORY;
                    return R_FAIL;
                }
                return R_NEXT;
            }
            kill_window(&o->hsys);
            if (!file_exists(file)) {
                /* observed for a file that is not there: one more INITIATE
                   on the document (a server may have it open unsaved),
                   then OLE_ERROR_OPEN; no server is started */
                o->hdoc = make_window(o, TRUE);
                r = initiate(o->hdoc, buf, file);
                if (r) {
                    o->hsrvdoc = r;
                    o->open = TRUE;
                    return R_NEXT;
                }
                kill_window(&o->hdoc);
                *err = OLE_ERROR_OPEN;
                return R_FAIL;
            }
            h = launch(o, file, s->arg);
            o->launched_now = TRUE;
            if (!h) {
                *err = OLE_ERROR_LAUNCH;
                return R_FAIL;
            }
            o->launched = h;
            o->hdoc = make_window(o, TRUE);
            o->in_step = TRUE;
            r = initiate_retry(o->hdoc, buf, file, h);
            o->in_step = FALSE;
            if (!r) {
                kill_window(&o->hdoc);
                *err = OLE_ERROR_OPEN;
                return R_FAIL;
            }
            o->hsrvdoc = r;
            o->open = TRUE;
            return R_NEXT;
        }

    case ST_EXEC:
        if (!s->data) {
            *err = OLE_ERROR_MEMORY;
            return R_FAIL;
        }
        o->wait = W_ACK;
        if (!o->hsrvdoc || !PostMessage(o->hsrvdoc, WM_DDE_EXECUTE, (WPARAM)o->hdoc,
                                        MAKELONG(0, s->data))) {
            *err = OLE_ERROR_COMM;
            return R_FAIL;
        }
        return R_WAIT;

    case ST_ADVISE:
        {
            HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, sizeof(DDEADVISE));
            DDEADVISE FAR *a;
            ATOM item;
            if (!h) {
                *err = OLE_ERROR_MEMORY;
                return R_FAIL;
            }
            a = (DDEADVISE FAR *)GlobalLock(h);
            *(WORD FAR *)a = 0x8000;            /* fAckReq (observed flags 8000) */
            a->cfFormat = s->fmt;
            GlobalUnlock(h);
            item = GlobalAddAtom(item_name(o, s->arg, buf, sizeof buf));
            s->data = h;
            o->wait = W_ACK;
            if (!PostMessage(o->hsrvdoc, WM_DDE_ADVISE, (WPARAM)o->hdoc, MAKELONG(h, item))) {
                GlobalFree(h);
                s->data = NULL;
                if (item)
                    GlobalDeleteAtom(item);
                *err = OLE_ERROR_COMM;
                return R_FAIL;
            }
            return R_WAIT;
        }

    case ST_UNADVISE:
        {
            ATOM item = GlobalAddAtom(item_name(o, s->arg, buf, sizeof buf));
            o->wait = W_ACK;
            if (!PostMessage(o->hsrvdoc, WM_DDE_UNADVISE, (WPARAM)o->hdoc, MAKELONG(0, item))) {
                if (item)
                    GlobalDeleteAtom(item);
                *err = OLE_ERROR_COMM;
                return R_FAIL;
            }
            return R_WAIT;
        }

    case ST_REQUEST:
        {
            ATOM item = GlobalAddAtom(item_name(o, s->arg, buf, sizeof buf));
            o->wait = W_DATA;
            if (!PostMessage(o->hsrvdoc, WM_DDE_REQUEST, (WPARAM)o->hdoc,
                             MAKELONG(s->fmt, item))) {
                if (item)
                    GlobalDeleteAtom(item);
                *err = OLE_ERROR_COMM;
                return R_FAIL;
            }
            return R_WAIT;
        }

    case ST_POKE:
        {
            ATOM item;
            if (!s->data) {
                *err = OLE_ERROR_MEMORY;
                return R_FAIL;
            }
            item = GlobalAddAtom(item_name(o, s->arg, buf, sizeof buf));
            o->wait = W_ACK;
            if (!PostMessage(o->hsrvdoc, WM_DDE_POKE, (WPARAM)o->hdoc,
                             MAKELONG(s->data, item))) {
                if (item)
                    GlobalDeleteAtom(item);
                poke_free(s->fmt, s->data);     /* never sent: still ours */
                s->data = NULL;
                *err = OLE_ERROR_COMM;
                return R_FAIL;
            }
            return R_WAIT;
        }

    case ST_TERMINATE:
        if (!o->hdoc || !o->hsrvdoc || !IsWindow(o->hsrvdoc)) {
            kill_window(&o->hdoc);
            o->hsrvdoc = NULL;
            o->open = FALSE;
            return R_NEXT;
        }
        o->wait = W_TERM;
        if (!PostMessage(o->hsrvdoc, WM_DDE_TERMINATE, (WPARAM)o->hdoc, 0)) {
            /* no answer will come: the conversation is over here */
            o->wait = W_NONE;
            kill_window(&o->hdoc);
            o->hsrvdoc = NULL;
            o->open = FALSE;
            return R_NEXT;
        }
        return R_WAIT;

    case ST_WAIT_DOCTERM:
        if (!o->hdoc)
            return R_NEXT;
        o->wait = W_DOCTERM;
        return R_WAIT;

    case ST_CLOSE_SYS:
        if (!o->hsys)
            return R_NEXT;
        if (!o->hsrvsys || !IsWindow(o->hsrvsys)) {
            kill_window(&o->hsys);
            o->hsrvsys = NULL;
            return R_NEXT;
        }
        o->wait = W_TERM;
        if (!PostMessage(o->hsrvsys, WM_DDE_TERMINATE, (WPARAM)o->hsys, 0)) {
            o->wait = W_NONE;           /* no answer will come */
            kill_window(&o->hsys);
            o->hsrvsys = NULL;
            return R_NEXT;
        }
        return R_WAIT;

    case ST_MAYBE_TERMINATE:
        /* a server nobody can see (started hidden for us) is let go;
           one the user has open keeps the conversation (observed) */
        if (!server_visible(o) && !insert_next(o, ST_TERMINATE, 0, NULL, 0)) {
            *err = OLE_ERROR_MEMORY;
            return R_FAIL;
        }
        return R_NEXT;

    case ST_DONE_CHANGED:
        callback(o, OLE_CHANGED);
        return R_NEXT;

    case ST_SKIP_UNLESS_LAUNCHED:
        if (!o->launched_now)
            o->cur += s->arg;
        return R_NEXT;

    case ST_FINISH_OPEN:
        /* observed: when the server refused an advise, OLECLI closes the
           new document again (the object stays blank, no error) */
        if (o->advfail) {
            o->advfail = FALSE;
            if (!insert_next(o, ST_WAIT_SYSTERM, 0, NULL, 1) ||
                !insert_next(o, ST_WAIT_DOCTERM, 0, NULL, 0) ||
                !insert_next(o, ST_EXEC, 0, dde_exec_str("StdCloseDocument", NULL, NULL), 0)) {
                *err = OLE_ERROR_MEMORY;
                return R_FAIL;
            }
        } else if (s->arg && !insert_next(o, ST_EXEC, 0,
                                          dde_exec_str("StdShowItem", "", NULL),
                                          OLE_ERROR_SHOW)) {
            *err = OLE_ERROR_MEMORY;
            return R_FAIL;
        }
        return R_NEXT;

    case ST_BECOME_EMBEDDED:
        obj_set_number(o);
        gfree(o->htopic);
        o->htopic = obj_embedded_topic(o);
        return R_NEXT;

    case ST_CONNECT_RUNNING:
        /* only a server that has the document open already */
        {
            char file[260];
            LPSTR p;
            cls = gstr(o->hclass);
            lstrcpyn(buf, cls, sizeof buf);
            gstr_unlock(o->hclass);
            p = gstr(o->htopic);
            lstrcpyn(file, p, sizeof file);
            gstr_unlock(o->htopic);
            kill_window(&o->hdoc);
            o->hdoc = make_window(o, TRUE);
            r = initiate(o->hdoc, buf, file);
            if (!r) {
                kill_window(&o->hdoc);
                clear_steps(o);
                return R_NEXT;
            }
            o->hsrvdoc = r;
            o->open = TRUE;
            return R_NEXT;
        }

    case ST_WAIT_SYSTERM:
        /* a server OLE started ends the system conversation itself when
           its document is closed (observed) */
        if (!o->hsys)
            return R_NEXT;
        if (!o->hsrvsys || !IsWindow(o->hsrvsys)) {
            kill_window(&o->hsys);
            o->hsrvsys = NULL;
            return R_NEXT;
        }
        if (!o->launched) {
            o->wait = W_TERM;
            PostMessage(o->hsrvsys, WM_DDE_TERMINATE, (WPARAM)o->hsys, 0);
            return R_WAIT;
        }
        o->wait = s->arg ? W_SYSTERM_KEEP : W_SYSTERM;
        return R_WAIT;
    }
    return R_NEXT;
}

/* an operation that waited is over: OLE_RELEASE, then the object goes
   if it was an OleDelete/OleRelease (also when the operation failed: the
   object was left on its document, and OleRevokeClientDoc then refused
   with OLE_ERROR_NOT_EMPTY). What the operation was for is decided
   before the callback: one the client starts from it (an OleDelete, say)
   runs on its own. */
static void release_done(LPOBJ o)
{
    BOOL fa = o->free_after;
    o->free_after = FALSE;
    o->busy = FALSE;
    callback(o, OLE_RELEASE);
    if (o->dead)
        return;
    if (fa && !o->busy) {
        dde_close_all(o);
        obj_free(o);
    } else if (fa)
        o->free_after = TRUE;
}

/* Run steps until one waits (OLE_WAIT_FOR_RELEASE) or all are done
   (OLE_OK, or the error). from_api: the steps started in an API call (the
   call returns the status; no OLE_RELEASE if nothing had to wait). */
static OLESTATUS run(LPOBJ o, BOOL from_api)
{
    OLESTATUS err = OLE_OK;
    for (;;) {
        STEP FAR *s;
        STEP st;
        int r;
        if (o->cur >= o->nsteps) {
            o->nsteps = o->cur = 0;
            o->wait = W_NONE;
            if (o->busy)
                release_done(o);
            return OLE_OK;
        }
        /* the step runs from a copy, the array unlocked: it may grow the
           array (insert_next: GlobalReAlloc), send messages and call the
           client; only its data comes back (POKE, ADVISE) */
        s = steps(o);
        st = s[o->cur];
        GlobalUnlock(o->hsteps);
        TRACE(("step %d/%d op %d arg %d launched_now %d open %d", o->cur, o->nsteps,
               st.op, st.arg, o->launched_now, o->open));
        r = step_do(o, &st, &err);
        if (o->dead)                    /* freed from a callback */
            return OLE_OK;
        if (o->hsteps && o->cur < o->nsteps) {
            s = steps(o);
            s[o->cur].data = st.data;
            GlobalUnlock(o->hsteps);
        }
        if (r == R_WAIT) {
            if (!o->busy) {
                o->busy = TRUE;
                return OLE_WAIT_FOR_RELEASE;
            }
            return OLE_WAIT_FOR_RELEASE;
        }
        if (r == R_FAIL) {
            BOOL was_busy = o->busy;
            o->rel_error = err;
            clear_steps(o);
            o->wait = W_NONE;
            /* (one that failed without waiting: the caller, finish(),
               frees the object itself) */
            if (was_busy)
                release_done(o);
            else
                o->free_after = FALSE;
            return from_api ? err : OLE_OK;
        }
        o->cur++;
    }
}

OLESTATUS dde_run(LPOBJ o)
{
    if (o->no_memory) {
        /* the whole operation fails, instead of running with a step gone */
        o->no_memory = FALSE;
        clear_steps(o);
        return OLE_ERROR_MEMORY;
    }
    return run(o, TRUE);
}

static void step_next(LPOBJ o)
{
    o->wait = W_NONE;
    o->cur++;
    run(o, FALSE);
}

static void step_fail(LPOBJ o, OLESTATUS e)
{
    o->rel_error = e;
    clear_steps(o);
    o->wait = W_NONE;
    if (o->busy)
        release_done(o);
}

/* ---- incoming ---- */

/* data from the server: Native, a presentation, or the document's name */
static void take_data(LPOBJ o, HGLOBAL h, ATOM item, BOOL FAR *saved, BOOL FAR *closed)
{
    DDEDATA FAR *d = (DDEDATA FAR *)GlobalLock(h);
    WORD flags, cf;
    char name[256];                     /* (an atom's longest) */
    BOOL release, ackreq;
    DWORD size = GlobalSize(h);
    *saved = *closed = FALSE;
    if (!d)
        return;
    flags = *(WORD FAR *)d;
    cf = d->cfFormat;
    release = (flags & 0x2000) != 0;
    ackreq = (flags & 0x8000) != 0;
    size = size > 4 ? size - 4 : 0;
    name[0] = 0;
    if (item)
        GlobalGetAtomName(item, name, sizeof name);
    if (cf == cf_native) {
        DWORD n = size;
        /* a block of the DDE data's size less the header: its GlobalSize
           is what a stream gets (observed); the rounding is zeroed (in
           Microsoft's it is whatever memory held) */
        HGLOBAL nh = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, n);
        if (nh) {
            hmemcpy(GlobalLock(nh), (BYTE FAR *)d + 4, n);
            GlobalUnlock(nh);
            gfree(o->hnative);
            o->hnative = nh;
        }
        GlobalUnlock(h);
        if (release)
            GlobalFree(h);
    } else if (cf == cf_binary && !lstrcmp(name, "StdDocumentName")) {
        /* the linked document was renamed: the new name is the data (at
           most the block's: one without its NUL ends there) */
        WORD cb = size < 0x7FFF ? (WORD)size + 1 : 0x7FFF;
        HGLOBAL t = GlobalAlloc(GMEM_MOVEABLE, cb);
        if (t) {
            LPSTR p = (LPSTR)GlobalLock(t);
            lstrcpyn(p, (LPSTR)d + 4, cb);
            gfree(o->htopic);
            o->htopic = gstr_new(p);
            GlobalUnlock(t);
            GlobalFree(t);
        }
        GlobalUnlock(h);
        if (release)
            GlobalFree(h);
        callback(o, OLE_RENAMED);
    } else {
        HANDLE ph = size >= sizeof(HANDLE) ? *(HANDLE FAR *)((BYTE FAR *)d + 4) : (HANDLE)0;
        HANDLE keep;
        if (cf == CF_METAFILEPICT || cf == CF_BITMAP || cf == CF_PALETTE) {
            /* always a copy: the server's blocks belong to its task and go
               when it exits (observed: a picture kept as sent was gone
               after the server closed); with fRelease the originals are
               freed here, as DDE has the receiver do */
            keep = pres_copy(cf, ph);
            GlobalUnlock(h);
            if (release) {
                if (cf == CF_METAFILEPICT) {
                    METAFILEPICT FAR *m = (METAFILEPICT FAR *)GlobalLock(ph);
                    if (m) {
                        DeleteMetaFile(m->hMF);
                        GlobalUnlock(ph);
                    }
                    GlobalFree(ph);
                } else
                    DeleteObject(ph);
                GlobalFree(h);
            }
        } else {
            DWORD n = size;
            keep = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, n);
            if (keep) {
                hmemcpy(GlobalLock(keep), (BYTE FAR *)d + 4, n);
                GlobalUnlock(keep);
            }
            GlobalUnlock(h);
            if (release)
                GlobalFree(h);
        }
        if (keep)
            pres_set(o, cf, keep);
    }
    (void)ackreq;
    if (!lstrcmpi(name + slen(name) - (slen(name) >= 5 ? 5 : slen(name)), "/Save"))
        *saved = TRUE;
    if (slen(name) >= 6 && !lstrcmpi(name + slen(name) - 6, "/Close"))
        *closed = TRUE;
}

/* the format the advise batch ends with: the presentation's, or Native
   when the object keeps no presentation of its own */
static BOOL last_of_batch(LPOBJ o, WORD cf)
{
    WORD pf = obj_advise_pres(o);
    return pf ? cf == pf : cf == cf_native;
}

static void on_ack(LPOBJ o, HWND w, HWND from, LPARAM lp)
{
    STEP FAR *s;
    WORD status = LOWORD(lp), hi = HIWORD(lp);
    BOOL ok = (status & 0x8000) != 0;
    WORD op;
    if (o->wait != W_ACK && o->wait != W_DATA) {
        /* an answer nobody waits for: the command it returns, or its atom */
        if (hi && hi == (WORD)o->hloose) {
            GlobalFree(o->hloose);
            o->hloose = NULL;
        } else if (hi >= 0xC000)
            GlobalDeleteAtom(hi);
        return;
    }
    (void)w;
    (void)from;
    s = steps(o);
    op = s[o->cur].op;
    switch (op) {
    case ST_SYS_EXEC:
    case ST_EXEC:
        /* the command string comes back with the ACK */
        if (hi && s[o->cur].data == (HGLOBAL)hi) {
            GlobalFree((HGLOBAL)hi);
            s[o->cur].data = NULL;
        }
        if (!ok && s[o->cur].arg) {
            OLESTATUS e = s[o->cur].arg;
            GlobalUnlock(o->hsteps);
            step_fail(o, e);
            return;
        }
        break;
    case ST_ADVISE:
        if (hi)
            GlobalDeleteAtom(hi);
        if (!ok) {
            if (s[o->cur].data)
                GlobalFree(s[o->cur].data);
            o->advfail = TRUE;
        }
        s[o->cur].data = NULL;
        break;
    case ST_UNADVISE:                   /* (a refusal changes nothing) */
        if (hi)
            GlobalDeleteAtom(hi);
        break;
    case ST_POKE:
        if (hi)
            GlobalDeleteAtom(hi);
        /* fRelease was not set: the poked data is ours to free, with the
           picture (bitmap, palette, metafile) copied into it */
        if (s[o->cur].data) {
            poke_free(s[o->cur].fmt, s[o->cur].data);
            s[o->cur].data = NULL;
        }
        break;
    case ST_REQUEST:
        /* a negative answer instead of data */
        if (hi)
            GlobalDeleteAtom(hi);
        if (!ok) {
            OLESTATUS e = s[o->cur].fmt == cf_native ? OLE_ERROR_REQUEST_NATIVE
                                                     : OLE_ERROR_REQUEST_PICT;
            GlobalUnlock(o->hsteps);
            step_fail(o, e);
            return;
        }
        break;
    }
    GlobalUnlock(o->hsteps);
    step_next(o);
}

static void on_data(LPOBJ o, HWND w, HWND from, LPARAM lp)
{
    HGLOBAL h = (HGLOBAL)LOWORD(lp);
    ATOM item = HIWORD(lp);
    DDEDATA FAR *d;
    WORD flags, cf;
    BOOL saved, closed, response;
    if (!h || !(d = (DDEDATA FAR *)GlobalLock(h))) {
        /* no data (a warm link's notice; w16 asks for none) or a bad
           handle: the atom goes; a REQUEST answered so fails */
        if (item)
            GlobalDeleteAtom(item);
        if (o->wait == W_DATA)
            step_fail(o, OLE_ERROR_COMM);
        return;
    }
    flags = *(WORD FAR *)d;
    cf = d->cfFormat;
    GlobalUnlock(h);
    response = (flags & 0x1000) != 0;
    /* the data first: the ACK gives the item atom back to the server,
       which may delete it; an ACK that cannot be posted leaves it ours */
    take_data(o, h, item, &saved, &closed);
    if (!(flags & 0x8000) ||            /* fAckReq */
        !PostMessage(from, WM_DDE_ACK, (WPARAM)w, MAKELONG(0x8000, item)))
        if (item)
            GlobalDeleteAtom(item);
    if (o->dead)                        /* deleted on OLE_RENAMED */
        return;
    if (response && o->wait == W_DATA) {
        step_next(o);
        return;
    }
    /* advise data: one callback when the batch is complete */
    /* (the data on "/Close", sent when the server closes a changed
       object, is OLE_CHANGED: Write, given nothing then, dropped the new
       object; UNVERIFIED by a probe client: tests/ole/obs/srvclose.txt) */
    if (!last_of_batch(o, cf))
        return;
    callback(o, saved ? OLE_SAVED : OLE_CHANGED);
    if (o->dead)
        return;
    if (closed && o->hdoc && o->hsrvdoc && o->wait == W_NONE) {
        /* observed: after the "/Close" data OLECLI sends
           [StdCloseDocument] and the client gets OLE_CLOSED at once, before
           the server's TERMINATE (which is then just answered) */
        /* (one still out is that very command: not a second) */
        HGLOBAL c = o->hloose ? (HGLOBAL)0 : dde_exec_str("StdCloseDocument", NULL, NULL);
        if (!c)
            ;                           /* (no memory: only not told) */
        else if (!PostMessage(o->hsrvdoc, WM_DDE_EXECUTE, (WPARAM)o->hdoc, MAKELONG(0, c)))
            GlobalFree(c);
        else {
            o->hloose = c;
            o->hloose_to = o->hsrvdoc;
        }
        o->closing = TRUE;
        callback(o, OLE_CLOSED);
    }
}

/* the index of the next step op from the current one, or 0xFFFF */
static WORD find_step(LPOBJ o, WORD op)
{
    STEP FAR *s;
    WORD i, r = 0xFFFF;
    if (!o->hsteps)
        return r;
    s = steps(o);
    for (i = o->cur; i < o->nsteps; i++)
        if (s[i].op == op) {
            r = i;
            break;
        }
    GlobalUnlock(o->hsteps);
    return r;
}

static void on_terminate(LPOBJ o, HWND w, HWND from)
{
    BOOL doc = (w == o->hdoc);
    if (doc) {
        WORD at;
        if (o->wait != W_TERM)
            PostMessage(from, WM_DDE_TERMINATE, (WPARAM)w, 0);
        kill_window(&o->hdoc);
        o->hsrvdoc = NULL;
        o->open = FALSE;
        if (o->wait == W_TERM || o->wait == W_DOCTERM)
            step_next(o);
        else if (o->wait != W_NONE && (at = find_step(o, ST_WAIT_DOCTERM)) != 0xFFFF) {
            /* closing anyway: the server's end is the close's (observed:
               no OLE_CLOSED then); the steps skipped are never sent */
            if (cur_op(o) == ST_EXEC || cur_op(o) == ST_SYS_EXEC) {
                /* its command comes back with no ACK any more */
                STEP FAR *s = steps(o);
                step_data_free(s[o->cur].op, s[o->cur].fmt, s[o->cur].data);
                s[o->cur].data = NULL;
                GlobalUnlock(o->hsteps);
            }
            drop_steps(o, o->cur + 1, at);
            o->cur = at;
            step_next(o);
        } else {
            if (o->type == OT_EMBEDDED && !o->closing)
                callback(o, OLE_CLOSED);
            if (o->dead)
                return;
            o->closing = FALSE;
            if (o->wait != W_NONE)
                step_fail(o, OLE_ERROR_TERMINATE);
        }
    } else if (w == o->hsys && o->wait == W_SYSTERM_KEEP) {
        /* after a refused advise: the server's end is noted and the window
           kept; it is answered only when the object goes, with [StdExit]
           (observed: OleDelete then sends StdExit and TERMINATE from it) */
        step_next(o);
    } else if (w == o->hsys) {
        if (o->wait != W_TERM)
            PostMessage(from, WM_DDE_TERMINATE, (WPARAM)w, 0);
        kill_window(&o->hsys);
        o->hsrvsys = NULL;
        if (o->wait == W_TERM || o->wait == W_SYSTERM)
            step_next(o);
        else if (o->wait != W_NONE && cur_op(o) == ST_SYS_EXEC)
            /* the server went while a command on this conversation waited
               for its ACK (it crashed or quit): the operation fails
               instead of staying busy */
            step_fail(o, OLE_ERROR_TERMINATE);
    } else
        PostMessage(from, WM_DDE_TERMINATE, (WPARAM)w, 0);
}

LRESULT OLEAPI OleWndProc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    LPOBJ o;
    if (m < WM_DDE_FIRST || m > WM_DDE_LAST)
        return DefWindowProc(w, m, wp, lp);
    if (m == WM_DDE_ACK)
        TRACE(("ack to %x initiating %x from %x lp %lx", (WORD)w, (WORD)g_initiating,
               (WORD)wp, lp));
    if (m == WM_DDE_ACK && w == g_initiating) {
        /* an answer to our INITIATE (sent): the atoms are the server's */
        if (!g_answer)
            g_answer = (HWND)wp;
        else
            PostMessage((HWND)wp, WM_DDE_TERMINATE, (WPARAM)w, 0);
        if (LOWORD(lp))
            GlobalDeleteAtom(LOWORD(lp));
        if (HIWORD(lp))
            GlobalDeleteAtom(HIWORD(lp));
        return 0;
    }
    if (m == WM_DDE_INITIATE)
        return 0;
    o = (LPOBJ)GetWindowLong(w, 0);
    if (!o || o->magic != OBJ_MAGIC) {
        if (m == WM_DDE_TERMINATE)
            PostMessage((HWND)wp, WM_DDE_TERMINATE, (WPARAM)w, 0);
        return 0;
    }
    o->depth++;
    switch (m) {
    case WM_DDE_ACK:
        on_ack(o, w, (HWND)wp, lp);
        break;
    case WM_DDE_DATA:
        on_data(o, w, (HWND)wp, lp);
        break;
    case WM_DDE_TERMINATE:
        on_terminate(o, w, (HWND)wp);
        break;
    case WM_DDE_POKE:
    case WM_DDE_EXECUTE:
    case WM_DDE_ADVISE:
    case WM_DDE_UNADVISE:
    case WM_DDE_REQUEST:
        /* a client's messages: we are none's server */
        post_ack_neg((HWND)wp, w, HIWORD(lp));
        break;
    }
    if (!--o->depth && o->dead)
        obj_free_self(o);
    return 0;
}

/* ---- visibility of a server (GetTaskVisibleWindow, OLECLI.954) ---- */

static HWND g_vis;

BOOL OLEAPI VisEnum(HWND w, LPARAM lp)
{
    (void)lp;
    if (IsWindowVisible(w)) {
        g_vis = w;
        return FALSE;
    }
    return TRUE;
}

/* OLECLI.954: a visible top-level window of the task, or NULL */
HWND OLEAPI GetTaskVisibleWindow(HTASK t)
{
    HWND prev = g_vis, r;               /* (shared data: kept, as initiate's) */
    g_vis = NULL;
    EnumTaskWindows(t, (WNDENUMPROC)VisEnum, 0);
    r = g_vis;
    g_vis = prev;
    return r;
}

BOOL server_visible(LPOBJ o)
{
    if (!o->hsrvdoc || !IsWindow(o->hsrvdoc))
        return FALSE;
    return GetTaskVisibleWindow(GetWindowTask(o->hsrvdoc)) != NULL;
}

/* end every conversation at once (object deleted) */
void dde_close_all(LPOBJ o)
{
    if (o->hdoc) {
        if (o->hsrvdoc && IsWindow(o->hsrvdoc))
            PostMessage(o->hsrvdoc, WM_DDE_TERMINATE, (WPARAM)o->hdoc, 0);
        kill_window(&o->hdoc);
    }
    if (o->hloose && !IsWindow(o->hloose_to)) {
        /* the server it went to is gone: nobody reads or returns it (one
           whose window is there may still read it, its TERMINATE having
           crossed the command) */
        GlobalFree(o->hloose);
        o->hloose = NULL;
    }
    if (o->hsys) {
        if (o->hsrvsys && IsWindow(o->hsrvsys)) {
            /* the window goes at once, as 3.1's (observed: the server
               reads [StdExit] from a window already destroyed), so the
               command its ACK would return is never freed */
            HGLOBAL h = dde_exec_str("StdExit", NULL, NULL);
            if (h && !PostMessage(o->hsrvsys, WM_DDE_EXECUTE, (WPARAM)o->hsys,
                                  MAKELONG(0, h)))
                GlobalFree(h);
            PostMessage(o->hsrvsys, WM_DDE_TERMINATE, (WPARAM)o->hsys, 0);
        }
        kill_window(&o->hsys);
    }
    o->hsrvdoc = o->hsrvsys = NULL;
    o->open = FALSE;
    clear_steps(o);
}

/* ---- OleLockServer, OleUnlockServer (OLECLI.54, 55) ----
   UNVERIFIED (not observed): a lock is a system conversation of OLECLI's
   own with the server (started hidden if none runs), one per server
   class, counted; it outlives the object it was taken through, and the
   last unlock ends it. The LHSERVER is the lock's record. */

typedef struct LOCK LOCK;
struct LOCK {
    WORD magic;                 /* LOCK_MAGIC */
    HGLOBAL hself;
    LOCK FAR *next;
    HWND w;                     /* our system window (no object) */
    HWND srv;                   /* the server's */
    WORD count;
    char cls[128];
};
#define LOCK_MAGIC 0x4C4F       /* "OL" */

static LOCK FAR *g_locks;

OLESTATUS dde_lock(LPOBJ o, LHSERVER FAR *lh)
{
    LOCK FAR *k;
    HGLOBAL hk;
    char cls[128];
    HWND w, r;
    lstrcpyn(cls, gstr(o->hclass), sizeof cls);
    gstr_unlock(o->hclass);
    for (k = g_locks; k; k = k->next)
        if (!lstrcmpi(k->cls, cls) && IsWindow(k->srv)) {
            k->count++;
            *lh = (LHSERVER)k;
            return OLE_OK;
        }
    w = make_window(NULL, FALSE);
    if (!w)
        return OLE_ERROR_MEMORY;
    r = initiate(w, cls, "OLEsystem");
    if (!r)
        r = initiate(w, cls, "System");
    if (!r) {
        HINSTANCE h = launch(o, NULL, SW_HIDE);
        if (!h) {
            DestroyWindow(w);
            return OLE_ERROR_LAUNCH;
        }
        /* o is not used after this: the client may free it meanwhile */
        r = initiate_retry(w, cls, "OLEsystem", h);
        if (!r) {
            DestroyWindow(w);
            return OLE_ERROR_COMM;
        }
    }
    hk = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_DDESHARE, sizeof(LOCK));
    if (!hk) {
        PostMessage(r, WM_DDE_TERMINATE, (WPARAM)w, 0);
        DestroyWindow(w);
        return OLE_ERROR_MEMORY;
    }
    k = (LOCK FAR *)GlobalLock(hk);
    k->magic = LOCK_MAGIC;
    k->hself = hk;
    k->w = w;
    k->srv = r;
    k->count = 1;
    lstrcpy(k->cls, cls);
    k->next = g_locks;
    g_locks = k;
    *lh = (LHSERVER)k;
    return OLE_OK;
}

OLESTATUS dde_unlock(LHSERVER lh)
{
    LOCK FAR *k, FAR *FAR *pp;
    HGLOBAL hk;
    for (pp = &g_locks; *pp; pp = &(*pp)->next)
        if (*pp == (LOCK FAR *)lh)
            break;
    k = *pp;
    if (!k || k->magic != LOCK_MAGIC || !k->count)
        return OLE_ERROR_HANDLE;
    if (--k->count)
        return OLE_OK;
    *pp = k->next;
    if (IsWindow(k->srv))
        PostMessage(k->srv, WM_DDE_TERMINATE, (WPARAM)k->w, 0);
    if (IsWindow(k->w))
        DestroyWindow(k->w);
    k->magic = 0;
    hk = k->hself;
    GlobalUnlock(hk);
    GlobalFree(hk);
    return OLE_OK;
}
