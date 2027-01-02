/* p2_mk.c - Part 2 test: All 5 moniker classes (File, Item, Anti, Pointer,
   Generic Composite): full 5x5 matrices for ComposeWith (FALSE/TRUE), IsEqual,
   CommonPrefixWith, RelativePathTo, Inverse; Reduce (all 4); Hash (12+ values);
   GetDisplayName, IsSystemMoniker, GetClassID, IsDirty, GetSizeMax, QI;
   Composite flattening, Anti cancellation, Enum(TRUE/FALSE); Save/Load binary
   dumps (p2_*.bin) and IMarshal wire dumps (p2_mar_*.bin).
   Build: wcl -q -ml -zw -bt=windows -l=windows p2_mk.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P2_MK.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\P2_MK.LOG", 0);
    if (hf == HFILE_ERROR) return;
    _llseek(hf, 0, 2);
    _lwrite(hf, s, lstrlen(s));
    _lclose(hf);
}
static void log_fmt(LPCSTR fmt, ...)
{
    static char buf[256];
    wvsprintf(buf, fmt, (LPCSTR)(&fmt + 1));
    log_s(buf);
}
static void check(LPCSTR name, int cond)
{
    if (cond) { g_pass++; log_fmt("  CHECK %-46s PASS\r\n", name); }
    else      { g_fail++; log_fmt("  CHECK %-46s FAIL\r\n", name); }
}

static const GUID II_Unk      = {0x0000L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_Marshal  = {0x0003L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_Moniker  = {0x000FL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_PStream  = {0x0109L, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID II_Persist  = {0x010CL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

static DWORD g_puRefs = 1;
static HRESULT STDMETHODCALLTYPE __loadds pu_qi(IUnknown FAR* p, REFIID r, LPVOID FAR* pp)
{
    if (_fmemcmp(r, &II_Unk, 16) == 0) { *pp = p; g_puRefs++; return NOERROR; }
    *pp = NULL; return ResultFromScode(E_NOINTERFACE);
}
static ULONG STDMETHODCALLTYPE __loadds pu_ar(IUnknown FAR* p) { (void)p; return ++g_puRefs; }
static ULONG STDMETHODCALLTYPE __loadds pu_rl(IUnknown FAR* p) { (void)p; return --g_puRefs; }
static IUnknownVtbl g_puv = { pu_qi, pu_ar, pu_rl };
static IUnknown g_pu = { &g_puv };

static LPCSTR sys_name(LPMONIKER pmk)
{
    DWORD s = 0;
    if (!pmk) return "NULL";
    pmk->lpVtbl->IsSystemMoniker(pmk, &s);
    switch (s) {
        case MKSYS_GENERICCOMPOSITE: return "Comp";
        case MKSYS_FILEMONIKER:      return "File";
        case MKSYS_ANTIMONIKER:      return "Anti";
        case MKSYS_ITEMMONIKER:      return "Item";
        case MKSYS_POINTERMONIKER:   return "Ptr";
        default:                     return "Other";
    }
}

static void save_bin(LPCSTR label, LPCSTR fname, LPMONIKER pmk)
{
    LPSTREAM pstm = NULL;
    HGLOBAL hg = NULL;
    STATSTG st;
    LPBYTE pb;
    HFILE hf;
    DWORD i;
    HRESULT hr;
    ULARGE_INTEGER szMax = {0, 0};
    CreateStreamOnHGlobal(NULL, TRUE, &pstm);
    pmk->lpVtbl->GetSizeMax(pmk, &szMax);
    hr = pmk->lpVtbl->Save(pmk, pstm, FALSE);
    pstm->lpVtbl->Stat(pstm, &st, STATFLAG_NONAME);
    GetHGlobalFromStream(pstm, &hg);
    pb = (LPBYTE)GlobalLock(hg);
    log_fmt("  SAVE %-16s hr=%08lX szMax=%lu actual=%lu:\r\n    ", label, (DWORD)hr, szMax.LowPart, st.cbSize.LowPart);
    for (i = 0; i < st.cbSize.LowPart && i < 96; i++) {
        log_fmt("%02X ", (UINT)pb[i]);
        if ((i & 15) == 15 && i + 1 < st.cbSize.LowPart) log_s("\r\n    ");
    }
    log_s("\r\n");
    hf = _lcreat(fname, 0);
    if (hf != HFILE_ERROR) { _lwrite(hf, pb, (UINT)st.cbSize.LowPart); _lclose(hf); }
    GlobalUnlock(hg);
    pstm->lpVtbl->Release(pstm);
}

static void marshal_bin(LPCSTR label, LPCSTR fname, LPMONIKER pmk)
{
    LPSTREAM pstm = NULL;
    HGLOBAL hg = NULL;
    STATSTG st;
    LPBYTE pb;
    HFILE hf;
    DWORD i;
    HRESULT hr;
    CreateStreamOnHGlobal(NULL, TRUE, &pstm);
    hr = CoMarshalInterface(pstm, &II_Moniker, (LPUNKNOWN)pmk, MSHCTX_LOCAL, NULL, MSHLFLAGS_NORMAL);
    pstm->lpVtbl->Stat(pstm, &st, STATFLAG_NONAME);
    GetHGlobalFromStream(pstm, &hg);
    pb = (LPBYTE)GlobalLock(hg);
    log_fmt("  MARSHAL %-12s hr=%08lX actual=%lu:\r\n    ", label, (DWORD)hr, st.cbSize.LowPart);
    for (i = 0; i < st.cbSize.LowPart && i < 96; i++) {
        log_fmt("%02X ", (UINT)pb[i]);
        if ((i & 15) == 15 && i + 1 < st.cbSize.LowPart) log_s("\r\n    ");
    }
    log_s("\r\n");
    if (hr == 0 && fname) {
        hf = _lcreat(fname, 0);
        if (hf != HFILE_ERROR) { _lwrite(hf, pb, (UINT)st.cbSize.LowPart); _lclose(hf); }
    }
    GlobalUnlock(hg);
    pstm->lpVtbl->Release(pstm);
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    LPBC pbc = NULL;
    LPMALLOC pm = NULL;
    LPMONIKER m[5], r = NULL, mF1 = NULL, mF2 = NULL, mFrel = NULL, mFunc = NULL, mFemp = NULL, mFnat = NULL;
    LPMONIKER mI1 = NULL, mI2 = NULL, mA2 = NULL, mC3 = NULL, mNest = NULL, mArr[4];
    LPENUMMONIKER pen = NULL, pen2 = NULL;
    LPUNKNOWN punk = NULL;
    LPSTR dn = NULL;
    CLSID cl;
    DWORD dw = 0, fetched = 0;
    HRESULT hr;
    int i, j;
    static LPCSTR nm[5] = { "File", "Item", "Anti", "Ptr", "Comp" };
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    _lclose(_lcreat("C:\\P2_MK.LOG", 0));
    OleInitialize(NULL);
    CreateBindCtx(0, &pbc);
    CoGetMalloc(MEMCTX_TASK, &pm);

    CreateFileMoniker("C:\\DIR\\FILE.TXT", &m[0]);
    CreateItemMoniker("!", "Item1", &m[1]);
    CreateAntiMoniker(&m[2]);
    CreatePointerMoniker(&g_pu, &m[3]);
    CreateGenericComposite(m[0], m[1], &m[4]);

    log_s("=== 1. QI, GetClassID, IsSystemMoniker, IsDirty, GetDisplayName ===\r\n");
    for (i = 0; i < 5; i++) {
        HRESULT qP, qPS, qM;
        m[i]->lpVtbl->GetClassID(m[i], &cl);
        m[i]->lpVtbl->IsSystemMoniker(m[i], &dw);
        hr = m[i]->lpVtbl->IsDirty(m[i]);
        dn = NULL;
        m[i]->lpVtbl->GetDisplayName(m[i], pbc, NULL, &dn);
        qP  = m[i]->lpVtbl->QueryInterface(m[i], &II_Persist, (LPVOID FAR*)&punk);
        if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }
        qPS = m[i]->lpVtbl->QueryInterface(m[i], &II_PStream, (LPVOID FAR*)&punk);
        if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }
        qM  = m[i]->lpVtbl->QueryInterface(m[i], &II_Marshal, (LPVOID FAR*)&punk);
        if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }
        log_fmt("  %-4s CLSID=%04lX sys=%lu dirty=%08lX QI(P=%08lX PS=%08lX M=%08lX) dn='%s'\r\n",
                nm[i], cl.Data1, dw, (DWORD)hr, (DWORD)qP, (DWORD)qPS, (DWORD)qM, dn ? dn : (LPSTR)"<NULL>");
        if (dn) pm->lpVtbl->Free(pm, dn);
    }
    check("All 5 monikers created & queried", m[0]&&m[1]&&m[2]&&m[3]&&m[4]);

    log_s("=== 2. 5x5 MATRIX: ComposeWith(fOnlyIfNotGeneric=FALSE) ===\r\n");
    for (i = 0; i < 5; i++) {
        log_fmt("  %-4s:", nm[i]);
        for (j = 0; j < 5; j++) {
            r = NULL;
            hr = m[i]->lpVtbl->ComposeWith(m[i], m[j], FALSE, &r);
            log_fmt(" %-4s=%08lX(%s)", nm[j], (DWORD)hr, sys_name(r));
            if (r) r->lpVtbl->Release(r);
        }
        log_s("\r\n");
    }

    log_s("=== 3. 5x5 MATRIX: ComposeWith(fOnlyIfNotGeneric=TRUE) ===\r\n");
    for (i = 0; i < 5; i++) {
        log_fmt("  %-4s:", nm[i]);
        for (j = 0; j < 5; j++) {
            r = NULL;
            hr = m[i]->lpVtbl->ComposeWith(m[i], m[j], TRUE, &r);
            log_fmt(" %-4s=%08lX(%s)", nm[j], (DWORD)hr, sys_name(r));
            if (r) r->lpVtbl->Release(r);
        }
        log_s("\r\n");
    }

    log_s("=== 4. 5x5 MATRIX: IsEqual ===\r\n");
    for (i = 0; i < 5; i++) {
        log_fmt("  %-4s:", nm[i]);
        for (j = 0; j < 5; j++) {
            hr = m[i]->lpVtbl->IsEqual(m[i], m[j]);
            log_fmt(" %-4s=%08lX", nm[j], (DWORD)hr);
        }
        log_s("\r\n");
    }

    log_s("=== 5. 5x5 MATRIX: CommonPrefixWith ===\r\n");
    for (i = 0; i < 5; i++) {
        log_fmt("  %-4s:", nm[i]);
        for (j = 0; j < 5; j++) {
            r = NULL;
            hr = m[i]->lpVtbl->CommonPrefixWith(m[i], m[j], &r);
            log_fmt(" %-4s=%08lX(%s)", nm[j], (DWORD)hr, sys_name(r));
            if (r) r->lpVtbl->Release(r);
        }
        log_s("\r\n");
    }

    log_s("=== 6. 5x5 MATRIX: RelativePathTo ===\r\n");
    for (i = 0; i < 5; i++) {
        log_fmt("  %-4s:", nm[i]);
        for (j = 0; j < 5; j++) {
            r = NULL;
            hr = m[i]->lpVtbl->RelativePathTo(m[i], m[j], &r);
            log_fmt(" %-4s=%08lX(%s)", nm[j], (DWORD)hr, sys_name(r));
            if (r) r->lpVtbl->Release(r);
        }
        log_s("\r\n");
    }

    log_s("=== 7. Inverse & Reduce(4 ways) ===\r\n");
    for (i = 0; i < 5; i++) {
        r = NULL;
        hr = m[i]->lpVtbl->Inverse(m[i], &r);
        log_fmt("  Inverse(%-4s)=%08lX(%s) | Reduce:", nm[i], (DWORD)hr, sys_name(r));
        if (r) r->lpVtbl->Release(r);
        {
            static DWORD hows[4] = { MKRREDUCE_ONE, MKRREDUCE_TOUSER, MKRREDUCE_THROUGHUSER, MKRREDUCE_ALL };
            int k;
            for (k = 0; k < 4; k++) {
                r = NULL;
                hr = m[i]->lpVtbl->Reduce(m[i], pbc, hows[k], NULL, &r);
                log_fmt(" %08lX", (DWORD)hr);
                if (r) r->lpVtbl->Release(r);
            }
        }
        log_s("\r\n");
    }

    log_s("=== 8. Hash (12 values) ===\r\n");
    CreateFileMoniker("c:\\dir\\file.txt", &mF1);
    CreateFileMoniker("C:\\DIR\\OTHER.TXT", &mF2);
    CreateFileMoniker("..\\..\\SUB\\A.DOC", &mFrel);
    CreateFileMoniker("\\\\SERVER\\SHARE\\DOC.XLS", &mFunc);
    CreateFileMoniker("", &mFemp);
    CreateFileMoniker("C:\\\xC4\xD6\xDC.TXT", &mFnat);
    CreateItemMoniker("\\", "Item1", &mI1);
    CreateItemMoniker("!", "Item2", &mI2);
    m[2]->lpVtbl->ComposeWith(m[2], m[2], FALSE, &mA2);
    {
        LPMONIKER hlist[12];
        static LPCSTR hnm[12] = {
            "File(C:\\DIR\\FILE.TXT)", "File(c:\\dir\\file.txt)", "File(C:\\DIR\\OTHER.TXT)",
            "File(..\\..\\SUB\\A.DOC)", "File(\\\\SERVER\\SHARE\\DOC.XLS)", "File('')",
            "File(C:\\C4D6DC.TXT)", "Item(!,Item1)", "Item(\\,Item1)",
            "Anti(1)", "Anti(2)", "Comp(File+Item1)"
        };
        hlist[0]=m[0]; hlist[1]=mF1; hlist[2]=mF2; hlist[3]=mFrel; hlist[4]=mFunc; hlist[5]=mFemp;
        hlist[6]=mFnat; hlist[7]=m[1]; hlist[8]=mI1; hlist[9]=m[2]; hlist[10]=mA2; hlist[11]=m[4];
        for (i = 0; i < 12; i++) {
            dw = 0;
            hr = hlist[i]->lpVtbl->Hash(hlist[i], &dw);
            log_fmt("  Hash %-28s = %08lX (hr=%08lX)\r\n", hnm[i], dw, (DWORD)hr);
        }
        {
            DWORD h0=0, h1=0, hi0=0, hi1=0;
            m[0]->lpVtbl->Hash(m[0], &h0); mF1->lpVtbl->Hash(mF1, &h1);
            m[1]->lpVtbl->Hash(m[1], &hi0); mI1->lpVtbl->Hash(mI1, &hi1);
            check("File Hash case-insensitive", h0 == h1);
            check("Item Hash ignores delimiter", hi0 == hi1);
        }
    }

    log_s("=== 9. Composite Flattening, Anti Cancellation & Enum(TRUE/FALSE) ===\r\n");
    CreateGenericComposite(m[4], mI2, &mC3);
    /* (File + Item1) + Anti -> File */
    r = NULL;
    hr = m[4]->lpVtbl->ComposeWith(m[4], m[2], FALSE, &r);
    check("(File+Item1)+Anti cancels to File", hr == 0 && r && r->lpVtbl->IsEqual(r, m[0]) == 0);
    if (r) r->lpVtbl->Release(r);
    /* Enum(TRUE) and Enum(FALSE) on 3-element composite */
    hr = mC3->lpVtbl->Enum(mC3, TRUE, &pen);
    check("Comp3::Enum(TRUE) -> S_OK", hr == 0 && pen != NULL);
    if (pen) {
        hr = pen->lpVtbl->Next(pen, 0, mArr, &fetched);
        check("CompEnum::Next(0) -> S_OK fetched=0", hr == 0 && fetched == 0);
        hr = pen->lpVtbl->Next(pen, 4, mArr, &fetched);
        log_fmt("  Comp3 Enum(TRUE) Next(4) hr=%08lX fetched=%lu (%s,%s,%s)\r\n",
                (DWORD)hr, fetched, sys_name(mArr[0]), sys_name(mArr[1]), sys_name(mArr[2]));
        check("Comp3 Enum(TRUE) yields 3 (File,Item,Item)", (DWORD)hr == 1UL && fetched == 3);
        for (i = 0; i < (int)fetched; i++) mArr[i]->lpVtbl->Release(mArr[i]);
        pen->lpVtbl->Reset(pen);
        check("CompEnum::Skip(2) -> S_OK", pen->lpVtbl->Skip(pen, 2) == 0);
        check("CompEnum::Skip(2) past end -> S_FALSE", (DWORD)pen->lpVtbl->Skip(pen, 2) == 1UL);
        hr = pen->lpVtbl->Clone(pen, &pen2);
        log_fmt("  CompEnum::Clone hr=%08lX\r\n", (DWORD)hr);
        check("CompEnum::Clone -> E_NOTIMPL", (DWORD)hr == 0x80000001UL);
        pen->lpVtbl->Release(pen);
    }
    hr = mC3->lpVtbl->Enum(mC3, FALSE, &pen);
    if (pen) {
        hr = pen->lpVtbl->Next(pen, 4, mArr, &fetched);
        log_fmt("  Comp3 Enum(FALSE) Next(4) hr=%08lX fetched=%lu (%s,%s,%s)\r\n",
                (DWORD)hr, fetched, sys_name(mArr[0]), sys_name(mArr[1]), sys_name(mArr[2]));
        check("Comp3 Enum(FALSE) reverses (Item,Item,File)", fetched == 3 && lstrcmp(sys_name(mArr[0]), "Item") == 0 && lstrcmp(sys_name(mArr[2]), "File") == 0);
        for (i = 0; i < (int)fetched; i++) mArr[i]->lpVtbl->Release(mArr[i]);
        pen->lpVtbl->Release(pen);
    }
    /* Non-composite Enum returns S_OK & NULL */
    pen = (LPENUMMONIKER)1;
    hr = m[0]->lpVtbl->Enum(m[0], TRUE, &pen);
    check("FileMoniker::Enum -> S_OK & NULL", hr == 0 && pen == NULL);

    log_s("=== 10. Save/Load Binary Files & IMarshal Packets ===\r\n");
    save_bin("File(abs)",   "C:\\P2_FILE.BIN",  m[0]);
    save_bin("File(rel)",   "C:\\P2_FREL.BIN",  mFrel);
    save_bin("File(UNC)",   "C:\\P2_FUNC.BIN",  mFunc);
    save_bin("File(empty)", "C:\\P2_FEMP.BIN",  mFemp);
    save_bin("Item",        "C:\\P2_ITEM.BIN",  m[1]);
    save_bin("Anti",        "C:\\P2_ANTI.BIN",  m[2]);
    save_bin("Comp3",       "C:\\P2_COMP.BIN",  mC3);
    {
        LPSTREAM ps = NULL;
        CreateStreamOnHGlobal(NULL, TRUE, &ps);
        hr = m[3]->lpVtbl->Save(m[3], ps, FALSE);
        log_fmt("  PointerMoniker::Save hr=%08lX\r\n", (DWORD)hr);
        check("PointerMoniker::Save -> E_NOTIMPL", (DWORD)hr == 0x80000001UL);
        ps->lpVtbl->Release(ps);
    }
    marshal_bin("File", "C:\\P2_MFILE.BIN", m[0]);
    marshal_bin("Item", "C:\\P2_MITEM.BIN", m[1]);
    marshal_bin("Anti", "C:\\P2_MANTI.BIN", m[2]);
    marshal_bin("Ptr",  NULL,               m[3]);
    marshal_bin("Comp", "C:\\P2_MCOMP.BIN", m[4]);

    /* Cleanup */
    for (i = 0; i < 5; i++) m[i]->lpVtbl->Release(m[i]);
    mF1->lpVtbl->Release(mF1); mF2->lpVtbl->Release(mF2); mFrel->lpVtbl->Release(mFrel);
    mFunc->lpVtbl->Release(mFunc); mFemp->lpVtbl->Release(mFemp); mFnat->lpVtbl->Release(mFnat);
    mI1->lpVtbl->Release(mI1); mI2->lpVtbl->Release(mI2); mA2->lpVtbl->Release(mA2); mC3->lpVtbl->Release(mC3);
    pm->lpVtbl->Release(pm);
    pbc->lpVtbl->Release(pbc);
    OleUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
