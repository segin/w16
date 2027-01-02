/**
 * @file o2_p2_ops.c
 * @brief OLE2.DLL's monikers: paths as they are stored, and every operation on
 *        pairs of them, with the results in a log. Nothing is bound here.
 */
#include "o2_mk.h"

/** @brief Logs a moniker's saved bytes and its largest size. */
static void saved(LPMONIKER m)
{
    LPSTREAM s;
    ULARGE_INTEGER z;
    BYTE b[200];
    LARGE_INTEGER o;
    DWORD n = 0, i;
    HRESULT hr;
    z.LowPart = z.HighPart = 0;
    hr = m->lpVtbl->GetSizeMax(m, &z);
    out(" max %lx %ld", GetScode(hr), z.LowPart);
    CreateStreamOnHGlobal(0, TRUE, &s);
    hr = m->lpVtbl->Save(m, s, FALSE);
    o.LowPart = 0; o.HighPart = 0;
    s->lpVtbl->Seek(s, o, 0, NULL);
    s->lpVtbl->Read(s, b, sizeof b, &n);
    out(" save %lx %ld:", GetScode(hr), n);
    for (i = 0; i < n; i++) out("%02x", b[(int)i]);
    s->lpVtbl->Release(s);
}

static const char *paths[] = {
    "C:\\DIR\\FILE.TXT", "C:/DIR/FILE.TXT", "C:\\DIR\\", "C:\\", "C:", "C:FILE.TXT", "\\DIR\\FILE.TXT", "\\", "FILE.TXT", ".\\FILE.TXT",
    ".", "..", "..\\", "..\\..", "../A.B", "..\\A\\..\\B.TXT", "C:\\DIR\\..\\FILE.TXT", "C:\\DIR\\.\\FILE.TXT", "DIR\\FILE.TXT", "DIR\\",
    "\\\\SRV", "\\\\SRV\\SH", "\\\\SRV\\SH\\", "\\\\SRV\\SH\\D\\F.X", "...", "C:\\A B\\C", "C:\\DIR\\..\\..\\X", "C:\\LONGFILENAME.TEXT", " C:\\X",
    "A\\\\B", "C:\\\\A", "A*?", "..X\\Y", "...\\Y", ".X"
};
static const char *items[][2] = { { "!", "x" }, { "", "x" }, { "!", "" }, { "/", "A!B" }, { NULL, "x" }, { "!", NULL }, { NULL, NULL }, { "ab", "cd" } };

static const char *left[] = {
    "FC:\\A\\B\\C.X", "FC:\\", "FA\\B", "FX", "F..\\A\\B", "F\\A\\B", "F", "F\\\\S\\H\\D\\E", "FC:\\A", "F..", "F..\\..", "FC:\\A\\"
};
static const char *right[] = {
    "FC:\\A\\B\\C.X", "FC:\\A\\D.X", "FC:\\A", "Fc:\\a\\b\\e", "FD:\\A\\B", "FY", "FY\\Z", "F..\\Y", "F..\\..\\Y", "F..\\..\\..\\Y", "F..", "F",
    "F\\Y", "F\\\\S\\H\\D\\F", "F\\\\S\\I", "FA\\C", "F..\\A\\C", "FC:\\AB\\C", "A1", "A2", "A3", "A4", "FC:\\A\\B"
};
static const char *comps[] = {
    "FC:\\A|Ix", "FC:\\A|Ix|Iy", "FC:\\A|Ix|Iz", "FC:\\B|Ix", "FC:\\A\\B|Ix", "Ix|Iy", "Ix|Iy|Iz", "Ix", "IX", "FC:\\A", "FB|Ix", "F..\\B|Ix",
    "P|Ix", "Ix|P", "A1", "A2", "A1|Ix", "A2|FB", "A1|Ix|Iy"
};
#define N(a) (sizeof(a) / sizeof *(a))

static BOOL careful;                    /* composites: see pair */
/** @brief Logs all operations on one pair. */
static void pair(LPCSTR a, LPCSTR b)
{
    LPMONIKER x = make(a), y = make(b), r;
    HRESULT hr;
    out("%s + %s:", a, b);
    if (!x || !y) { out(" none\r\n"); goto done; }
    r = NULL; hr = x->lpVtbl->ComposeWith(x, y, FALSE, &r); out(" with "); result(hr, r);
    r = NULL; hr = x->lpVtbl->ComposeWith(x, y, TRUE, &r); out(", only "); result(hr, r);
    r = NULL; hr = CreateGenericComposite(x, y, &r); out(", gen "); result(hr, r);
    out("\r\n  same %lx", GetScode(x->lpVtbl->IsEqual(x, y)));
    r = NULL; hr = x->lpVtbl->CommonPrefixWith(x, y, &r); out(", prefix "); result(hr, r);
    r = NULL; hr = MonikerCommonPrefixWith(x, y, &r); out(", api "); result(hr, r);
    r = NULL; hr = x->lpVtbl->RelativePathTo(x, y, &r); out(", rel ");
    /* (Microsoft's does not count a composite's rest for its caller) */
    if (careful && r) r->lpVtbl->AddRef(r);
    result(hr, r);
    if (!careful) { r = NULL; hr = MonikerRelativePathTo(x, y, &r, TRUE); out(", api "); result(hr, r); }    /* (Microsoft's crashes with composites) */
    out("\r\n");
done:
    if (x) x->lpVtbl->Release(x);
    if (y) y->lpVtbl->Release(y);
}

/** @brief Logs what one moniker says of itself, and what is read back of it. */
static void one(LPCSTR a)
{
    LPMONIKER x = make(a), r;
    LPSTREAM s;
    LARGE_INTEGER o;
    DWORD h = 0, sys = 99;
    HRESULT hr;
    out("%s:", a);
    if (!x) { out(" none\r\n"); return; }
    hr = x->lpVtbl->Hash(x, &h);
    out(" hash %lx %lx", GetScode(hr), a[0] == 'P' || a[lstrlen(a) - 1] == 'P' ? 0L : h);
    hr = x->lpVtbl->IsSystemMoniker(x, &sys);
    out(" sys %lx %ld", GetScode(hr), sys);
    r = NULL; hr = x->lpVtbl->Inverse(x, &r); out(" inv "); result(hr, r);
    saved(x);
    CreateStreamOnHGlobal(0, TRUE, &s);
    hr = OleSaveToStream((LPPERSISTSTREAM)x, s);
    out(" ole %lx", GetScode(hr));
    o.LowPart = 0; o.HighPart = 0;
    s->lpVtbl->Seek(s, o, 0, NULL);
    r = NULL; hr = OleLoadFromStream(s, &I_moniker, (LPVOID FAR *)&r);
    out(" back "); result(hr, r);
    s->lpVtbl->Release(s);
    out("\r\n");
    x->lpVtbl->Release(x);
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    LPMONIKER m;
    LPSTORAGE g;
    HRESULT hr;
    int i, k;
    (void)inst, (void)prev, (void)cmd, (void)show;
    log_name = "C:\\P2_OPS.LOG";
    OleInitialize(NULL);
    CoGetMalloc(MEMCTX_TASK, &task_mem);
    CreateStreamOnHGlobal(0, TRUE, (LPSTREAM FAR *)&g);
    ptr_obj = (IUnknown FAR *)g;
    out("== paths\r\n");
    for (i = 0; i < N(paths); i++) {
        m = NULL; hr = CreateFileMoniker((LPSTR)paths[i], &m);
        out("'%s' ", (LPSTR)paths[i]);
        if (m) saved(m);
        out(" = "); result(hr, m);
        out("\r\n");
    }
    flush();
    out("== items\r\n");
    for (i = 0; i < N(items); i++) {
        m = NULL; hr = CreateItemMoniker((LPSTR)items[i][0], (LPSTR)items[i][1], &m);
        out("%d ", i);
        if (m) saved(m);
        out(" = "); result(hr, m);
        out("\r\n");
    }
    flush();
    out("== single\r\n");
    for (i = 0; i < N(left); i++) one(left[i]);
    for (i = 0; i < N(comps); i++) one(comps[i]);
    out("== file pairs\r\n");
    for (i = 0; i < N(left); i++) { for (k = 0; k < N(right); k++) pair(left[i], right[k]); flush(); }
    careful = TRUE;
    out("== other pairs\r\n");
    for (i = 0; i < N(comps); i++) { for (k = 0; k < N(comps); k++) pair(comps[i], comps[k]); flush(); }
    out("DONE\r\n");
    flush();
    OleUninitialize();
    return 0;
}
