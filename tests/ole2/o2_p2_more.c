/**
 * @file o2_p2_more.c
 * @brief OLE2.DLL's monikers in use: the running object table with its counts
 *        of references, binding without a server, and the texts that
 *        MkParseDisplayName takes. The results are in a log.
 */
#include "o2_mk.h"

/* ---- an object that tells its count ---- */

typedef struct OBJ { IUnknownVtbl FAR *v; DWORD refs; } OBJ;
static const GUID I_storage = {0xB, 0, 0, {0xC0,0,0,0,0,0,0,0x46}}, I_stream = {0xC, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID I_container = {0x11C, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

static HRESULT STDMETHODCALLTYPE __loadds obj_query(IUnknown FAR *p, REFIID r, LPVOID FAR *pp)
{
    *pp = NULL;
    if (_fmemcmp(r, &I_unk, 16)) return ResultFromScode(E_NOINTERFACE);
    ((OBJ FAR *)p)->refs++;
    *pp = p;
    return NOERROR;
}
static ULONG STDMETHODCALLTYPE __loadds obj_addref(IUnknown FAR *p) { return ++((OBJ FAR *)p)->refs; }
static ULONG STDMETHODCALLTYPE __loadds obj_release(IUnknown FAR *p) { return --((OBJ FAR *)p)->refs; }
static IUnknownVtbl obj_v = { obj_query, obj_addref, obj_release };
static OBJ one = { &obj_v, 1 }, two = { &obj_v, 1 };

static LPRUNNINGOBJECTTABLE rot;

/** @brief Logs all that is in the running object table, in its order. */
static void list(void)
{
    LPENUMMONIKER e = NULL;
    LPMONIKER m;
    char t[200];
    HRESULT hr = rot->lpVtbl->EnumRunning(rot, &e);
    out("  list %lx:", GetScode(hr));
    while (e && e->lpVtbl->Next(e, 1, &m, NULL) == NOERROR) { tell(m, t); out(" %s", (LPSTR)t); m->lpVtbl->Release(m); }
    if (e) e->lpVtbl->Release(e);
    out("\r\n");
    flush();
}

/** @brief Registers an object under a moniker, looks it up and logs the counts. @return the number */
static DWORD enter(LPCSTR name, OBJ FAR *o, DWORD flags)
{
    LPMONIKER m = make(name);
    IUnknown FAR *u = NULL;
    DWORD reg = 0;
    FILETIME ft;
    HRESULT hr = rot->lpVtbl->Register(rot, flags, (LPUNKNOWN)o, m, &reg);
    out("%s flags %ld: %lx number %d refs %ld", name, flags, GetScode(hr), reg != 0, o->refs);
    hr = rot->lpVtbl->GetObject(rot, m, &u);
    out(" get %lx %d refs %ld", GetScode(hr), u == (IUnknown FAR *)o, o->refs);
    if (u) u->lpVtbl->Release(u);
    ft.dwLowDateTime = ft.dwHighDateTime = 7;
    hr = rot->lpVtbl->GetTimeOfLastChange(rot, m, &ft);
    out(" refs %ld time %lx %d running %lx\r\n", o->refs, GetScode(hr), ft.dwHighDateTime > 7 ? 1 : ft.dwHighDateTime ? 7 : 0,
        GetScode(rot->lpVtbl->IsRunning(rot, m)));
    m->lpVtbl->Release(m);
    flush();
    return reg;
}

static void table(void)
{
    DWORD a, b, c, d;
    LPMONIKER m;
    HRESULT hr;
    a = enter("FC:\\ONE", &one, 0);
    b = enter("FC:\\TWO|Ix", &one, 1);
    c = enter("Fc:\\one", &two, 0);
    d = enter("Iitem", &two, 1);
    list();
    hr = rot->lpVtbl->Revoke(rot, c); out("revoke %lx refs %ld %ld\r\n", GetScode(hr), one.refs, two.refs);
    m = make("FC:\\ONE"); out("running %lx\r\n", GetScode(rot->lpVtbl->IsRunning(rot, m))); m->lpVtbl->Release(m);
    hr = rot->lpVtbl->Revoke(rot, a); out("revoke %lx refs %ld %ld\r\n", GetScode(hr), one.refs, two.refs);
    hr = rot->lpVtbl->Revoke(rot, d); out("revoke %lx refs %ld %ld\r\n", GetScode(hr), one.refs, two.refs);
    list();
    hr = rot->lpVtbl->Revoke(rot, b); out("revoke %lx refs %ld %ld\r\n", GetScode(hr), one.refs, two.refs);
    hr = rot->lpVtbl->Register(rot, 0, NULL, NULL, &a); out("nothing %lx\r\n", GetScode(hr));
    CoDisconnectObject((LPUNKNOWN)&one, 0); CoDisconnectObject((LPUNKNOWN)&two, 0);
    out("refs at the end %ld %ld\r\n", one.refs, two.refs);
    flush();
}

/** @brief Logs what binding and asking a moniker gives when no server is there. */
static void bind(LPCSTR name, LPCSTR left)
{
    LPMONIKER m = make(name), l = *left ? make(left) : NULL, r;
    LPBC bc;
    LPVOID p;
    LPSTR n;
    ULONG eaten;
    FILETIME ft;
    HRESULT hr;
    out("%s of '%s':", name, left);
    CreateBindCtx(0, &bc);
    flush();
    p = (LPVOID)1; hr = m->lpVtbl->BindToObject(m, bc, l, &I_unk, &p); out(" object %lx %d", GetScode(hr), p != NULL); flush();
    if (hr == NOERROR && p) ((LPUNKNOWN)p)->lpVtbl->Release((LPUNKNOWN)p);
    p = (LPVOID)1; hr = m->lpVtbl->BindToStorage(m, bc, l, &I_storage, &p); out(" storage %lx %d", GetScode(hr), p != NULL); flush();
    if (hr == NOERROR && p) ((LPUNKNOWN)p)->lpVtbl->Release((LPUNKNOWN)p);
    p = (LPVOID)1; hr = m->lpVtbl->BindToStorage(m, bc, l, &I_stream, &p); out(" stream %lx %d", GetScode(hr), p != NULL); flush();
    hr = m->lpVtbl->IsRunning(m, bc, l, NULL); out(" running %lx", GetScode(hr)); flush();
    ft.dwHighDateTime = 0; hr = m->lpVtbl->GetTimeOfLastChange(m, bc, l, &ft); out(" time %lx %d", GetScode(hr), ft.dwHighDateTime != 0); flush();
    r = l; if (r) r->lpVtbl->AddRef(r);
    hr = m->lpVtbl->Reduce(m, bc, MKRREDUCE_ALL, NULL, &r); out(" reduce "); result(hr, r); flush();
    n = NULL; hr = m->lpVtbl->GetDisplayName(m, bc, l, &n); out(" name %lx '%s'", GetScode(hr), n ? n : (LPSTR)"-"); if (n) task_mem->lpVtbl->Free(task_mem, n);
    n = NULL; hr = m->lpVtbl->GetDisplayName(m, NULL, NULL, &n); out(" without context %lx", GetScode(hr)); if (n) task_mem->lpVtbl->Free(task_mem, n);
    flush();
    r = NULL; eaten = 77; hr = m->lpVtbl->ParseDisplayName(m, bc, l, "!y!z", &eaten, &r); out(" parse %ld ", eaten); result(hr, r);
    out("\r\n");
    flush();
    bc->lpVtbl->Release(bc);
    m->lpVtbl->Release(m);
    if (l) l->lpVtbl->Release(l);
}

/** @brief Logs what MkParseDisplayName makes of a text. */
static void parse(LPCSTR s)
{
    LPMONIKER m = NULL;
    LPBC bc;
    ULONG eaten = 77;
    HRESULT hr;
    CreateBindCtx(0, &bc);
    hr = MkParseDisplayName(bc, (LPSTR)s, &eaten, &m);
    out("'%s' %ld ", s, eaten); result(hr, m); out("\r\n");
    flush();
    bc->lpVtbl->Release(bc);
}

static const char *texts[] = {
    "", "C:\\WINDOWS\\WIN.INI", "c:\\windows\\win.ini", "C:/WINDOWS/WIN.INI", "C:\\WINDOWS\\WIN.INI junk", "C:\\WINDOWS\\WIN.INI ", " C:\\WINDOWS\\WIN.INI",
    "C:\\WINDOWS", "C:\\WINDOWS\\", "C:\\", "C:", "WIN.INI", "\\WINDOWS\\WIN.INI", "C:\\WINDOWS\\WIN.INIX", "C:\\WINDOWS\\WIN", "C:\\WINDOWS\\NO.NO\\X",
    "\"C:\\WINDOWS\\WIN.INI\"", "C:\\WINDOWS\\WIN.INI,x", "C:\\WINDOWS\\WIN.INI\\x", "C:\\RUN.ME", "C:\\RUN.ME!a", "C:\\RUN.ME\\a", "C:\\RUN.ME a", "C:\\RUN.MEa",
    "c:\\run.me", "C:\\RUN", "@", "@!x", "@NoSuchClass", "@NoSuchClass!x", "@1abc!x", "@a b", "!x", "item", "\\\\NOSRV\\SHARE\\F", "C:\\WINDOWS\\WIN.INI!x"
};
#define N(a) (sizeof(a) / sizeof *(a))

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    LPSTORAGE g = NULL;
    DWORD reg;
    LPMONIKER m;
    HFILE f;
    int i;
    (void)inst, (void)prev, (void)cmd, (void)show;
    log_name = "C:\\P2_MORE.LOG";
    out("before OleInitialize %lx\r\n", GetScode(GetRunningObjectTable(0, &rot)));
    OleInitialize(NULL);
    CoGetMalloc(MEMCTX_TASK, &task_mem);
    ptr_obj = (IUnknown FAR *)&one;
    GetRunningObjectTable(0, &rot);
    out("== table\r\n");
    table();
    out("== binding\r\n");
    StgCreateDocfile("C:\\REAL.DOC", STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_CREATE, 0, &g);
    if (g) g->lpVtbl->Release(g);
    f = _lcreat("C:\\FLAT.ZZZ", 0); _lwrite(f, "hello", 5); _lclose(f);
    bind("FC:\\REAL.DOC", "");
    bind("FC:\\FLAT.ZZZ", "");
    bind("FC:\\NONE.ZZZ", "");
    bind("FNONE.ZZZ", "");
    bind("F..\\REAL.DOC", "FC:\\X");
    bind("F", "");
    bind("Ix", "");
    bind("Ix", "FC:\\NONE.ZZZ");
    bind("Ix", "FC:\\FLAT.ZZZ");
    bind("A1", "");
    bind("A1", "FC:\\X");
    bind("P", "");
    bind("P", "FC:\\X");
    bind("FC:\\NONE.ZZZ|Ix", "");
    bind("Ix|Iy", "FC:\\FLAT.ZZZ");
    bind("P|Ix", "");
    out("pointer refs %ld\r\n", one.refs);
    out("== texts\r\n");
    m = make("FC:\\RUN.ME");
    rot->lpVtbl->Register(rot, 0, (LPUNKNOWN)&two, m, &reg);
    m->lpVtbl->Release(m);
    for (i = 0; i < N(texts); i++) parse(texts[i]);
    rot->lpVtbl->Revoke(rot, reg);
    rot->lpVtbl->Release(rot);
    out("DONE\r\n");
    flush();
    OleUninitialize();
    return 0;
}
