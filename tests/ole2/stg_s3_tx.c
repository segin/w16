/* s3_tx.c - Transacted mode, Commit (all STGC flags), Revert, nested transacted
   storages, scratch file observation, and two-opener STG_E_NOTCURRENT (80030101h).
   Build: wcl -q -ml -zw -bt=windows -l=windows s3_tx.c compobj.lib storage.lib ole2.lib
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
    if (cond) { g_pass++; log_fmt("  CHECK %-44s PASS\r\n", name); }
    else      { g_fail++; log_fmt("  CHECK %-44s FAIL\r\n", name); }
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    LPSTORAGE stg1 = NULL, stg2 = NULL, sub = NULL;
    LPSTREAM stm = NULL;
    HRESULT hr;
    ULONG cb = 0;
    char buf[32];
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    g_hf = _lcreat("C:\\S3_TX.LOG", 0);
    CoInitialize(NULL);

    /* 1. Transacted root + transacted child: Revert vs Commit visibility */
    log_s("=== 1. TRANSACTED ROOT & CHILD COMMIT/REVERT ===\r\n");
    hr = StgCreateDocfile("C:\\S3_TX.STG", STGM_CREATE | STGM_READWRITE | STGM_SHARE_DENY_NONE | STGM_TRANSACTED, 0, &stg1);
    check("Create TX DENY_NONE docfile", hr == 0 && stg1 != NULL);
    if (!stg1) goto done;

    stg1->lpVtbl->CreateStream(stg1, "Base", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
    stm->lpVtbl->Write(stm, "V1", 2, &cb);
    stm->lpVtbl->Release(stm); stm = NULL;
    hr = stg1->lpVtbl->Commit(stg1, STGC_DEFAULT);
    check("Initial Commit(DEFAULT)", hr == 0);

    /* Nested transacted sub-storage: write, commit child, revert parent -> discarded */
    stg1->lpVtbl->CreateStorage(stg1, "SubTx", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_TRANSACTED, 0, 0, &sub);
    sub->lpVtbl->CreateStream(sub, "Inner", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
    stm->lpVtbl->Write(stm, "IN", 2, &cb);
    stm->lpVtbl->Release(stm); stm = NULL;
    hr = sub->lpVtbl->Commit(sub, STGC_DEFAULT);
    check("SubTx Commit(DEFAULT)", hr == 0);
    sub->lpVtbl->Release(sub); sub = NULL;

    hr = stg1->lpVtbl->Revert(stg1);
    check("Root Revert", hr == 0);
    hr = stg1->lpVtbl->OpenStorage(stg1, "SubTx", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, NULL, 0, &sub);
    check("SubTx gone after Root Revert -> 80030002", (DWORD)hr == (DWORD)STG_E_FILENOTFOUND);
    if (sub) { sub->lpVtbl->Release(sub); sub = NULL; }

    /* 2. Two transacted openers: STG_E_NOTCURRENT (80030101h) */
    log_s("=== 2. TWO TRANSACTED OPENERS & STG_E_NOTCURRENT ===\r\n");
    hr = StgOpenStorage("C:\\S3_TX.STG", NULL, STGM_READWRITE | STGM_SHARE_DENY_NONE | STGM_TRANSACTED, NULL, 0, &stg2);
    log_fmt("  Second opener hr=%08lX\r\n", (DWORD)hr);
    check("Second TX DENY_NONE opener succeeds", hr == 0 && stg2 != NULL);

    if (stg2) {
        /* Opener 1 modifies Base to "V2" and commits */
        stg1->lpVtbl->OpenStream(stg1, "Base", NULL, STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &stm);
        if (stm) { stm->lpVtbl->Write(stm, "V2", 2, &cb); stm->lpVtbl->Release(stm); stm = NULL; }
        hr = stg1->lpVtbl->Commit(stg1, STGC_DEFAULT);
        check("Opener 1 Commit(DEFAULT)", hr == 0);

        /* Opener 2 still sees snapshot "V1" before Revert */
        stg2->lpVtbl->OpenStream(stg2, "Base", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &stm);
        _fmemset(buf, 0, sizeof(buf));
        if (stm) { stm->lpVtbl->Read(stm, buf, 2, &cb); stm->lpVtbl->Release(stm); stm = NULL; }
        log_fmt("  Opener 2 snapshot read='%.2s'\r\n", (LPSTR)buf);
        check("Opener 2 sees old snapshot V1", cb == 2 && buf[0] == 'V' && buf[1] == '1');

        /* Opener 2 writes "V3" and tries Commit(STGC_ONLYIFCURRENT) -> STG_E_NOTCURRENT */
        stg2->lpVtbl->OpenStream(stg2, "Base", NULL, STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &stm);
        if (stm) { stm->lpVtbl->Write(stm, "V3", 2, &cb); stm->lpVtbl->Release(stm); stm = NULL; }
        hr = stg2->lpVtbl->Commit(stg2, STGC_ONLYIFCURRENT);
        log_fmt("  Opener 2 Commit(ONLYIFCURRENT) hr=%08lX\r\n", (DWORD)hr);
        check("Opener 2 ONLYIFCURRENT -> 80030101", (DWORD)hr == (DWORD)STG_E_NOTCURRENT);

        /* Opener 2 Commit(STGC_DEFAULT) succeeds (overwrites) */
        hr = stg2->lpVtbl->Commit(stg2, STGC_DEFAULT);
        log_fmt("  Opener 2 Commit(DEFAULT) hr=%08lX\r\n", (DWORD)hr);
        check("Opener 2 Commit(DEFAULT) succeeds", hr == 0);

        /* Opener 1 Revert refreshes snapshot to "V3" */
        stg1->lpVtbl->Revert(stg1);
        stg1->lpVtbl->OpenStream(stg1, "Base", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &stm);
        _fmemset(buf, 0, sizeof(buf));
        if (stm) { stm->lpVtbl->Read(stm, buf, 2, &cb); stm->lpVtbl->Release(stm); stm = NULL; }
        log_fmt("  Opener 1 after Revert read='%.2s'\r\n", (LPSTR)buf);
        check("Opener 1 after Revert sees V3", cb == 2 && buf[0] == 'V' && buf[1] == '3');

        /* Invalid STGC flags check */
        hr = stg2->lpVtbl->Commit(stg2, 0x10UL);
        log_fmt("  Commit(0x10 invalid flag) hr=%08lX\r\n", (DWORD)hr);
        check("Commit(0x10) -> 800300FF", (DWORD)hr == (DWORD)STG_E_INVALIDFLAG);

        stg2->lpVtbl->Release(stg2);
    }
    stg1->lpVtbl->Release(stg1);

done:
    CoUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    if (g_hf != HFILE_ERROR) _lclose(g_hf);
    return 0;
}
