/* s5_gen.c - Generate all reference compound files written by Microsoft's STORAGE.DLL.
   Build: wcl -q -ml -zw -bt=windows -l=windows s5_gen.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

static HFILE g_hf = HFILE_ERROR;
static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s) { if (g_hf != HFILE_ERROR) _lwrite(g_hf, s, lstrlen(s)); }
static void log_fmt(LPCSTR fmt, ...)
{
    static char buf[256];
    wvsprintf(buf, fmt, (LPCSTR)(&fmt + 1));
    log_s(buf);
}
static void check(LPCSTR name, int cond)
{
    if (cond) { g_pass++; log_fmt("  CHECK %-34s PASS\r\n", name); }
    else      { g_fail++; log_fmt("  CHECK %-34s FAIL\r\n", name); }
}

static BYTE g_chunk[4096];

static HRESULT make_sized(LPCSTR path, DWORD sz)
{
    LPSTORAGE stg = NULL;
    LPSTREAM stm = NULL;
    HRESULT hr;
    ULONG cb = 0;
    DWORD rem = sz, pos = 0;
    hr = StgCreateDocfile(path, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_DIRECT, 0, &stg);
    if (hr != 0) return hr;
    hr = stg->lpVtbl->CreateStream(stg, "DATA", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
    if (hr == 0 && stm) {
        while (rem > 0) {
            UINT n = (rem > sizeof(g_chunk)) ? sizeof(g_chunk) : (UINT)rem;
            UINT i;
            for (i = 0; i < n; i++) g_chunk[i] = (BYTE)((pos + i) & 0xFF);
            hr = stm->lpVtbl->Write(stm, g_chunk, n, &cb);
            if (hr != 0) break;
            pos += n;
            rem -= n;
        }
        stm->lpVtbl->Release(stm);
    }
    stg->lpVtbl->Release(stg);
    return hr;
}

static HRESULT make_commit_kind(LPCSTR path, DWORD stgc)
{
    LPSTORAGE stg = NULL;
    LPSTREAM stm = NULL;
    HRESULT hr;
    ULONG cb = 0;
    hr = StgCreateDocfile(path, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_TRANSACTED, 0, &stg);
    if (hr != 0) return hr;
    hr = stg->lpVtbl->CreateStream(stg, "S1", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
    if (hr == 0 && stm) {
        stm->lpVtbl->Write(stm, "FIRST_COMMIT", 12, &cb);
        stm->lpVtbl->Release(stm);
    }
    hr = stg->lpVtbl->Commit(stg, STGC_DEFAULT);
    if (hr == 0) {
        hr = stg->lpVtbl->CreateStream(stg, "S2", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
        if (hr == 0 && stm) {
            stm->lpVtbl->Write(stm, "SECOND_COMMIT", 13, &cb);
            stm->lpVtbl->Release(stm);
        }
        hr = stg->lpVtbl->Commit(stg, stgc);
    }
    stg->lpVtbl->Release(stg);
    return hr;
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    HRESULT hr;
    LPSTORAGE stg = NULL, s1 = NULL, s2 = NULL, s3 = NULL;
    LPSTREAM stm = NULL;
    ULONG cb = 0;
    int i;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    g_hf = _lcreat("C:\\S5_GEN.LOG", 0);
    CoInitialize(NULL);

    /* 1. empty.stg */
    hr = StgCreateDocfile("C:\\EMPTY.STG", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_DIRECT, 0, &stg);
    if (stg) { stg->lpVtbl->Release(stg); stg = NULL; }
    check("EMPTY.STG", hr == 0);

    /* 2. small.stg */
    hr = make_sized("C:\\SMALL.STG", 16UL);
    check("SMALL.STG (16B)", hr == 0);

    /* 3. sz4095, sz4096, sz4097 */
    check("SZ4095.STG (4095B)", make_sized("C:\\SZ4095.STG", 4095UL) == 0);
    check("SZ4096.STG (4096B)", make_sized("C:\\SZ4096.STG", 4096UL) == 0);
    check("SZ4097.STG (4097B)", make_sized("C:\\SZ4097.STG", 4097UL) == 0);

    /* 4. ten_mix.stg: 10 elements in mixed order */
    hr = StgCreateDocfile("C:\\TEN_MIX.STG", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_DIRECT, 0, &stg);
    if (hr == 0 && stg) {
        static const char* names[10] = {
            "Delta", "Alpha", "Z", "bb", "AA", "Gamma", "Beta", "12345", "a", "Epsilon"
        };
        for (i = 0; i < 10; i++) {
            hr = stg->lpVtbl->CreateStream(stg, names[i], STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
            if (hr != 0) break;
            stm->lpVtbl->Write(stm, names[i], lstrlen(names[i]), &cb);
            stm->lpVtbl->Release(stm);
            stm = NULL;
        }
        stg->lpVtbl->Release(stg); stg = NULL;
    }
    check("TEN_MIX.STG (10 elements)", hr == 0);

    /* 5. nested.stg: 3 levels deep */
    hr = StgCreateDocfile("C:\\NESTED.STG", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_DIRECT, 0, &stg);
    if (hr == 0 && stg) {
        stg->lpVtbl->CreateStream(stg, "RootStm", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
        if (stm) { stm->lpVtbl->Write(stm, "R0", 2, &cb); stm->lpVtbl->Release(stm); stm = NULL; }
        stg->lpVtbl->CreateStorage(stg, "L1", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &s1);
        if (s1) {
            s1->lpVtbl->CreateStream(s1, "L1Stm", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
            if (stm) { stm->lpVtbl->Write(stm, "L1DATA", 6, &cb); stm->lpVtbl->Release(stm); stm = NULL; }
            s1->lpVtbl->CreateStorage(s1, "L2", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &s2);
            if (s2) {
                s2->lpVtbl->CreateStorage(s2, "L3", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &s3);
                if (s3) {
                    s3->lpVtbl->CreateStream(s3, "Leaf", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
                    if (stm) { stm->lpVtbl->Write(stm, "LEAF", 4, &cb); stm->lpVtbl->Release(stm); stm = NULL; }
                    s3->lpVtbl->Release(s3);
                }
                s2->lpVtbl->Release(s2);
            }
            s1->lpVtbl->Release(s1);
        }
        stg->lpVtbl->Release(stg); stg = NULL;
    }
    check("NESTED.STG (3 levels)", hr == 0);

    /* 6. del_add.stg: delete and re-add small and large streams */
    hr = StgCreateDocfile("C:\\DEL_ADD.STG", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_DIRECT, 0, &stg);
    if (hr == 0 && stg) {
        _fmemset(g_chunk, 0xAA, sizeof(g_chunk));
        stg->lpVtbl->CreateStream(stg, "S1", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
        if (stm) { stm->lpVtbl->Write(stm, "ONE", 3, &cb); stm->lpVtbl->Release(stm); }
        stg->lpVtbl->CreateStream(stg, "S2", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
        if (stm) { stm->lpVtbl->Write(stm, "TWO", 3, &cb); stm->lpVtbl->Release(stm); }
        stg->lpVtbl->CreateStream(stg, "S3", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
        if (stm) { stm->lpVtbl->Write(stm, "THREE", 5, &cb); stm->lpVtbl->Release(stm); }
        stg->lpVtbl->CreateStream(stg, "BigA", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
        if (stm) { stm->lpVtbl->Write(stm, g_chunk, 4096, &cb); stm->lpVtbl->Write(stm, g_chunk, 4096, &cb); stm->lpVtbl->Release(stm); }
        stg->lpVtbl->CreateStream(stg, "BigB", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
        if (stm) { _fmemset(g_chunk, 0xBB, sizeof(g_chunk)); stm->lpVtbl->Write(stm, g_chunk, 4096, &cb); stm->lpVtbl->Release(stm); }

        stg->lpVtbl->DestroyElement(stg, "S2");
        stg->lpVtbl->DestroyElement(stg, "BigA");

        stg->lpVtbl->CreateStream(stg, "S4", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
        if (stm) { stm->lpVtbl->Write(stm, "FOUR", 4, &cb); stm->lpVtbl->Release(stm); }
        stg->lpVtbl->CreateStream(stg, "BigC", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
        if (stm) { _fmemset(g_chunk, 0xCC, sizeof(g_chunk)); stm->lpVtbl->Write(stm, g_chunk, 4096, &cb); stm->lpVtbl->Release(stm); }
        stg->lpVtbl->Release(stg); stg = NULL;
    }
    check("DEL_ADD.STG", hr == 0);

    /* 7. Commit of each STGC kind: DEFAULT=0, OVERWRITE=1, ONLYIFCURRENT=2, DANGEROUSLY=4 */
    check("CMT_DEF.STG (STGC_DEFAULT)",   make_commit_kind("C:\\CMT_DEF.STG", STGC_DEFAULT) == 0);
    check("CMT_OVR.STG (STGC_OVERWRITE)", make_commit_kind("C:\\CMT_OVR.STG", STGC_OVERWRITE) == 0);
    check("CMT_CUR.STG (STGC_ONLYIFCUR)", make_commit_kind("C:\\CMT_CUR.STG", STGC_ONLYIFCURRENT) == 0);
    check("CMT_DNG.STG (STGC_DANGEROUS)", make_commit_kind("C:\\CMT_DNG.STG", STGC_DANGEROUSLYCOMMITMERELYTODISKCACHE) == 0);

    /* 8. big7mb.stg: 1 MB here (the DIFAT: make cfbtest) */
    check("BIG7MB.STG (1 MB)     ", make_sized("C:\\BIG7MB.STG", 1024UL * 1024UL) == 0);

    CoUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    if (g_hf != HFILE_ERROR) _lclose(g_hf);
    return 0;
}
