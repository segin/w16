/*
 * w32o.c - W32O.EXE, a Win32 probe of Win32s's OLE32 (ARCHITECTURE.md
 * 12.23a) called with real arguments: the task allocator, GUID strings,
 * a stream on global memory, a compound file (a stream, a storage, its
 * class; enumerated; opened again and read back), a docfile on lock
 * bytes in global memory (16-bit OLE 2 calling a Win32 ILockBytes back),
 * a file moniker's display name. C:\W32O.LOG gets a line each;
 * C:\W32O.END when done. Built by tests/win32s/w32orun.sh.
 */
#define COBJMACROS
#include <windows.h>
#include <ole2.h>

static HANDLE lf;

static void memcpy_(void *d, const void *s, DWORD n)
{
    BYTE *x = (BYTE *)d;
    const BYTE *y = (const BYTE *)s;
    while (n--)
        *x++ = *y++;
}

/* (no C library: IsEqualGUID is memcmp) */
int memcmp(const void *a, const void *b, size_t n)
{
    const BYTE *x = (const BYTE *)a, *y = (const BYTE *)b;
    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x < *y ? -1 : 1;
    return 0;
}

/* each line written through (a fault later still leaves the log) */
static void put(const char *s)
{
    DWORD n;
    HANDLE f = CreateFileA("C:\\W32O.LOG", GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, 0, NULL);
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, s, lstrlenA(s), &n, NULL);
    CloseHandle(f);
}

static void line(const char *what, DWORD v)
{
    char b[96];
    wsprintfA(b, "%s %08lX\r\n", what, v);
    put(b);
}

static void wtext(const char *what, const WCHAR *w)
{
    char b[160];
    int i, n = wsprintfA(b, "%s ", what);
    for (i = 0; w && w[i] && n < 150; i++)
        b[n++] = w[i] < 128 ? (char)w[i] : '?';
    b[n++] = '\r';
    b[n++] = '\n';
    b[n] = 0;
    put(b);
}

static int weq(const WCHAR *a, const char *b)
{
    while (*a && *a == (WCHAR)*b)
        a++, b++;
    return *a == 0 && *b == 0;
}

/* an OLE 1 stream on memory (OleConvert*) */
static BYTE obuf[4096];
static DWORD opos, olen, ogets, oputs;
static DWORD CALLBACK o_get(LPOLESTREAM s, void *pv, DWORD n)
{
    (void)s;
    ogets++;
    if (n > olen - opos)
        n = olen - opos;
    memcpy_(pv, obuf + opos, n);
    opos += n;
    return n;
}
static DWORD CALLBACK o_put(LPOLESTREAM s, const void *pv, DWORD n)
{
    (void)s;
    oputs++;
    if (n > sizeof obuf - olen)
        n = sizeof obuf - olen;
    memcpy_(obuf + olen, pv, n);
    olen += n;
    return n;
}
static OLESTREAMVTBL ovt = { o_get, o_put };
static OLESTREAM ostm = { &ovt };

static const WCHAR stgname[] = { 'C', ':', '\\', 'W', '3', '2', 'O', '.', 'S', 'T', 'G', 0 };
static const WCHAR data[] = { 'D', 'a', 't', 'a', 0 };
static const WCHAR sub[] = { 'S', 'u', 'b', 0 };

void w32omain(void)
{
    IMalloc *m = NULL;
    IStream *s = NULL;
    IStorage *g = NULL, *g2 = NULL;
    ILockBytes *lb = NULL;
    IEnumSTATSTG *e = NULL;
    IMoniker *mk = NULL;
    IBindCtx *bc = NULL;
    WCHAR w[64], *ws = NULL;
    GUID id, id2;
    STATSTG st;
    LARGE_INTEGER li;
    ULARGE_INTEGER ul;
    HGLOBAL h = NULL;
    BYTE buf[1000], back[1000];
    ULONG n, i, f;
    HRESULT r;
    void *p;

    lf = CreateFileA("C:\\W32O.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    CloseHandle(lf);
    line("build", CoBuildVersion());
    line("init", OleInitialize(NULL));

    /* the task allocator */
    line("malloc", CoGetMalloc(MEMCTX_TASK, &m));
    p = m ? IMalloc_Alloc(m, 100) : NULL;
    line("malloc.alloc.ok", p != NULL);
    line("malloc.size.ok", p && IMalloc_GetSize(m, p) >= 100);
    if (p)
        IMalloc_Free(m, p);

    /* GUID strings */
    line("guid2", StringFromGUID2(&IID_IStorage, w, 64));
    wtext("guid2.text", w);
    line("clsid.parse", CLSIDFromString(w, &id));
    line("clsid.same", IsEqualGUID(&id, &IID_IStorage));
    line("iid.bad", IIDFromString((LPOLESTR)data, &id2));
    line("guid.new", CoCreateGuid(&id2));
    line("guid.new.differs", !IsEqualGUID(&id2, &IID_IStorage));

    /* a stream on global memory */
    line("hstream", CreateStreamOnHGlobal(NULL, TRUE, &s));
    if (s) {
        line("hstream.write", IStream_Write(s, "hello, world", 12, &n));
        line("hstream.written", n);
        li.QuadPart = 7;
        line("hstream.seek", IStream_Seek(s, li, STREAM_SEEK_SET, &ul));
        line("hstream.pos", ul.LowPart);
        buf[0] = 0;
        line("hstream.read", IStream_Read(s, buf, 100, &n));
        line("hstream.got", n);
        line("hstream.byte", buf[0]);
        line("hstream.stat", IStream_Stat(s, &st, STATFLAG_NONAME));
        line("hstream.type", st.type);
        line("hstream.size", st.cbSize.LowPart);
        line("hstream.hglobal", GetHGlobalFromStream(s, &h));
        line("hstream.hglobal.ok", h != NULL);
        li.QuadPart = 0;
        IStream_Seek(s, li, STREAM_SEEK_SET, NULL);
        line("hstream.writeclass", WriteClassStm(s, &IID_IStorage));
        IStream_Seek(s, li, STREAM_SEEK_SET, NULL);
        line("hstream.readclass", ReadClassStm(s, &id));
        line("hstream.readclass.same", IsEqualGUID(&id, &IID_IStorage));
        line("hstream.release", IStream_Release(s));
        s = NULL;
    }

    /* a compound file */
    for (i = 0; i < sizeof buf; i++)
        buf[i] = (BYTE)(i * 7);
    r = StgCreateDocfile(stgname, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &g);
    line("docfile.direct", r);
    if (g) {
        IStorage_Release(g);
        g = NULL;
    }
    r = StgCreateDocfile(stgname, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE |
                         STGM_TRANSACTED, 0, &g);
    line("docfile", r);
    if (g) {
        line("docfile.stream", IStorage_CreateStream(g, data, STGM_CREATE | STGM_READWRITE |
                                                     STGM_SHARE_EXCLUSIVE, 0, 0, &s));
        if (s) {
            line("docfile.write", IStream_Write(s, buf, sizeof buf, &n));
            line("docfile.written", n);
            line("docfile.stream.stat", IStream_Stat(s, &st, STATFLAG_DEFAULT));
            wtext("docfile.stream.name", st.pwcsName);
            line("docfile.stream.size", st.cbSize.LowPart);
            if (st.pwcsName)
                CoTaskMemFree(st.pwcsName);
            IStream_Release(s);
            s = NULL;
        }
        line("docfile.sub", IStorage_CreateStorage(g, sub, STGM_CREATE | STGM_READWRITE |
                                                    STGM_SHARE_EXCLUSIVE, 0, 0, &g2));
        if (g2) {
            IStorage_Release(g2);
            g2 = NULL;
        }
        line("docfile.class", WriteClassStg(g, &IID_IStorage));
        line("docfile.commit", IStorage_Commit(g, STGC_DEFAULT));
        line("docfile.enum", IStorage_EnumElements(g, 0, NULL, 0, &e));
        if (e) {
            /* one at a time (3.1's Win32s: Next of 4 at once gave the
               first and a second whose name ended the program) */
            ULONG cnt = 0;
            while (IEnumSTATSTG_Next(e, 1, &st, &f) == S_OK && f == 1 && cnt < 8) {
                wtext("docfile.enum.name", st.pwcsName);
                line("docfile.enum.type", st.type);
                CoTaskMemFree(st.pwcsName);
                cnt++;
            }
            line("docfile.enum.count", cnt);
            IEnumSTATSTG_Release(e);
            e = NULL;
        }
        line("docfile.release", IStorage_Release(g));
        g = NULL;
    }
    line("isstorage", StgIsStorageFile(stgname));
    r = StgOpenStorage(stgname, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, NULL, 0, &g);
    line("open", r);
    if (g) {
        line("open.class", ReadClassStg(g, &id));
        line("open.class.same", IsEqualGUID(&id, &IID_IStorage));
        line("open.stream", IStorage_OpenStream(g, data, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE,
                                                0, &s));
        if (s) {
            line("open.read", IStream_Read(s, back, sizeof back, &n));
            line("open.got", n);
            line("open.same", memcmp(buf, back, sizeof buf) == 0);
            IStream_Release(s);
            s = NULL;
        }
        line("open.missing", IStorage_OpenStream(g, sub, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE,
                                                 0, &s));
        IStorage_Release(g);
        g = NULL;
    }

    /* a docfile on lock bytes in global memory: 16-bit OLE 2 reads and
       writes them through the Win32 object */
    line("lockbytes", CreateILockBytesOnHGlobal(NULL, TRUE, &lb));
    if (lb) {
        line("lockbytes.docfile", StgCreateDocfileOnILockBytes(lb, STGM_CREATE | STGM_READWRITE |
                                                               STGM_SHARE_EXCLUSIVE, 0, &g));
        if (g) {
            if (IStorage_CreateStream(g, data, STGM_CREATE | STGM_READWRITE |
                                      STGM_SHARE_EXCLUSIVE, 0, 0, &s) == S_OK) {
                IStream_Write(s, buf, 100, &n);
                IStream_Release(s);
                s = NULL;
            }
            line("lockbytes.commit", IStorage_Commit(g, STGC_DEFAULT));
            IStorage_Release(g);
            g = NULL;
        }
        line("lockbytes.isstorage", StgIsStorageILockBytes(lb));
        if (StgOpenStorageOnILockBytes(lb, NULL, STGM_READWRITE | STGM_SHARE_EXCLUSIVE, NULL, 0,
                                       &g) == S_OK) {
            line("ole1.tostream", OleConvertIStorageToOLESTREAM(g, &ostm));
            line("ole1.puts.any", oputs != 0);
            opos = olen = 0;
            line("ole1.fromstream", OleConvertOLESTREAMToIStorage(&ostm, g, NULL));
            line("ole1.gets.any", ogets != 0);
            IStorage_Release(g);
            g = NULL;
        }
        h = NULL;
        line("lockbytes.hglobal", GetHGlobalFromILockBytes(lb, &h));
        line("lockbytes.size.ok", h && GlobalSize(h) >= 512);
        line("lockbytes.release", ILockBytes_Release(lb));
    }

    /* a file moniker */
    line("moniker", CreateFileMoniker(stgname, &mk));
    line("bindctx", CreateBindCtx(0, &bc));
    if (mk && bc) {
        line("moniker.name", IMoniker_GetDisplayName(mk, bc, NULL, &ws));
        wtext("moniker.text", ws);
        line("moniker.text.same", ws && weq(ws, "C:\\W32O.STG"));
        if (ws)
            CoTaskMemFree(ws);
    }
    if (mk)
        IMoniker_Release(mk);
    if (bc)
        IBindCtx_Release(bc);

    OleUninitialize();
    put("W32O end\r\n");
    CloseHandle(CreateFileA("C:\\W32O.END", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL));
    ExitProcess(0);
}
