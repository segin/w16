/* s1_stgm.c - Exhaustive STGM flag combination matrix and element name tests
   for Microsoft 16-bit STORAGE.DLL (OLE 2.03).
   Build: wcl -ml -zw -bt=windows -l=windows s1_stgm.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

static HFILE g_hf = HFILE_ERROR;
static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    if (g_hf != HFILE_ERROR) _lwrite(g_hf, s, lstrlen(s));
}
static void log_fmt(LPCSTR fmt, ...)
{
    static char buf[256];
    wvsprintf(buf, fmt, (LPCSTR)(&fmt + 1));
    log_s(buf);
}
static void check(LPCSTR name, int cond)
{
    if (cond) { g_pass++; log_fmt("  CHECK %-36s PASS\r\n", name); }
    else      { g_fail++; log_fmt("  CHECK %-36s FAIL\r\n", name); }
}

static const DWORD g_acc[4] = { STGM_READ, STGM_WRITE, STGM_READWRITE, 3UL };
static const char* g_accN[4] = { "R", "W", "RW", "3" };
static const DWORD g_shr[5] = { 0x00UL, STGM_SHARE_EXCLUSIVE, STGM_SHARE_DENY_WRITE, STGM_SHARE_DENY_READ, STGM_SHARE_DENY_NONE };
static const char* g_shrN[5] = { "S0", "SX", "SDW", "SDR", "SDN" };

static void test_create_ilb_matrix(void)
{
    int a, s, t, cf, pr, dr;
    static const DWORD tx[2] = { STGM_DIRECT, STGM_TRANSACTED };
    static const char* txN[2] = { "DIR", "TX" };
    static const DWORD cfl[4] = { STGM_FAILIFTHERE, STGM_CREATE, STGM_CONVERT, STGM_CREATE | STGM_CONVERT };
    static const char* cflN[4] = { "FAIL", "CRE", "CNV", "CRE+CNV" };

    log_s("=== MATRIX: StgCreateDocfileOnILockBytes (access x share x tx x create) ===\r\n");
    for (t = 0; t < 2; t++) {
        for (cf = 0; cf < 4; cf++) {
            for (a = 0; a < 4; a++) {
                log_fmt("  %-3s %-7s %-2s:", (LPSTR)txN[t], (LPSTR)cflN[cf], (LPSTR)g_accN[a]);
                for (s = 0; s < 5; s++) {
                    LPLOCKBYTES lb = NULL;
                    LPSTORAGE stg = NULL;
                    DWORD m = g_acc[a] | g_shr[s] | tx[t] | cfl[cf];
                    HRESULT hr;
                    CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
                    hr = StgCreateDocfileOnILockBytes(lb, m, 0, &stg);
                    if (stg) stg->lpVtbl->Release(stg);
                    if (lb) lb->lpVtbl->Release(lb);
                    log_fmt(" %s=%08lX", (LPSTR)g_shrN[s], (DWORD)hr);
                }
                log_s("\r\n");
            }
        }
    }
    log_s("=== MATRIX: StgCreateDocfileOnILockBytes PRIORITY & DELETEONRELEASE ===\r\n");
    for (pr = 0; pr < 2; pr++) {
        for (dr = 0; dr < 2; dr++) {
            LPLOCKBYTES lb = NULL;
            LPSTORAGE stg = NULL;
            DWORD m = STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_CREATE |
                      (pr ? STGM_PRIORITY : 0UL) | (dr ? STGM_DELETEONRELEASE : 0UL);
            HRESULT hr;
            CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
            hr = StgCreateDocfileOnILockBytes(lb, m, 0, &stg);
            if (stg) stg->lpVtbl->Release(stg);
            if (lb) lb->lpVtbl->Release(lb);
            log_fmt("  PRI=%d DEL=%d -> %08lX\r\n", pr, dr, (DWORD)hr);
        }
    }
}

static void test_open_ilb_matrix(void)
{
    LPLOCKBYTES lb = NULL;
    LPSTORAGE stg0 = NULL;
    int a, s, t;
    static const DWORD tx[2] = { STGM_DIRECT, STGM_TRANSACTED };
    static const char* txN[2] = { "DIR", "TX" };

    CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
    StgCreateDocfileOnILockBytes(lb, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &stg0);
    if (stg0) stg0->lpVtbl->Release(stg0);

    log_s("=== MATRIX: StgOpenStorageOnILockBytes (access x share x tx) ===\r\n");
    for (t = 0; t < 2; t++) {
        for (a = 0; a < 4; a++) {
            log_fmt("  %-3s %-2s:", (LPSTR)txN[t], (LPSTR)g_accN[a]);
            for (s = 0; s < 5; s++) {
                LPSTORAGE stg = NULL;
                DWORD m = g_acc[a] | g_shr[s] | tx[t];
                HRESULT hr = StgOpenStorageOnILockBytes(lb, NULL, m, NULL, 0, &stg);
                if (stg) stg->lpVtbl->Release(stg);
                log_fmt(" %s=%08lX", (LPSTR)g_shrN[s], (DWORD)hr);
            }
            log_s("\r\n");
        }
    }
    log_s("=== MATRIX: StgOpenStorageOnILockBytes extra flags ===\r\n");
    {
        static const DWORD extras[6] = {
            STGM_READ | STGM_SHARE_DENY_WRITE | STGM_PRIORITY,
            STGM_READ | STGM_SHARE_EXCLUSIVE | STGM_PRIORITY,
            STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_PRIORITY,
            STGM_READ | STGM_SHARE_EXCLUSIVE | STGM_CREATE,
            STGM_READ | STGM_SHARE_EXCLUSIVE | STGM_CONVERT,
            STGM_READ | STGM_SHARE_EXCLUSIVE | STGM_DELETEONRELEASE
        };
        static const char* exN[6] = {
            "R|SDW|PRI", "R|SX|PRI", "RW|SX|PRI", "R|SX|CRE", "R|SX|CNV", "R|SX|DEL"
        };
        int i;
        for (i = 0; i < 6; i++) {
            LPSTORAGE stg = NULL;
            HRESULT hr = StgOpenStorageOnILockBytes(lb, NULL, extras[i], NULL, 0, &stg);
            if (stg) stg->lpVtbl->Release(stg);
            log_fmt("  %-12s -> %08lX\r\n", (LPSTR)exN[i], (DWORD)hr);
        }
    }
    if (lb) lb->lpVtbl->Release(lb);
}

static void test_disk_matrix(void)
{
    int a, s, t;
    static const DWORD tx[2] = { STGM_DIRECT, STGM_TRANSACTED };
    static const char* txN[2] = { "DIR", "TX" };
    LPSTORAGE stg0 = NULL;
    HRESULT hr0;

    log_s("=== MATRIX: StgCreateDocfile on disk (C:\\S1_CRE.STG) ===\r\n");
    for (t = 0; t < 2; t++) {
        for (a = 0; a < 3; a++) {
            log_fmt("  %-3s %-2s:", (LPSTR)txN[t], (LPSTR)g_accN[a]);
            for (s = 0; s < 5; s++) {
                LPSTORAGE stg = NULL;
                DWORD m = g_acc[a] | g_shr[s] | tx[t] | STGM_CREATE;
                HRESULT hr = StgCreateDocfile("C:\\S1_CRE.STG", m, 0, &stg);
                if (stg) stg->lpVtbl->Release(stg);
                log_fmt(" %s=%08lX", (LPSTR)g_shrN[s], (DWORD)hr);
            }
            log_s("\r\n");
        }
    }

    /* Create a clean file for StgOpenStorage matrix */
    hr0 = StgCreateDocfile("C:\\S1_OPN.STG", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &stg0);
    if (stg0) stg0->lpVtbl->Release(stg0);
    log_fmt("=== MATRIX: StgOpenStorage on disk (setup=%08lX) ===\r\n", (DWORD)hr0);
    if (hr0 == 0) {
        for (t = 0; t < 2; t++) {
            for (a = 0; a < 3; a++) {
                log_fmt("  %-3s %-2s:", (LPSTR)txN[t], (LPSTR)g_accN[a]);
                for (s = 0; s < 5; s++) {
                    LPSTORAGE stg = NULL;
                    DWORD m = g_acc[a] | g_shr[s] | tx[t];
                    HRESULT hr = StgOpenStorage("C:\\S1_OPN.STG", NULL, m, NULL, 0, &stg);
                    if (stg) stg->lpVtbl->Release(stg);
                    log_fmt(" %s=%08lX", (LPSTR)g_shrN[s], (DWORD)hr);
                }
                log_s("\r\n");
            }
        }
    }
}

static void test_child_matrix_and_names(void)
{
    LPLOCKBYTES lb = NULL;
    LPSTORAGE root = NULL;
    int a, s, t;
    static const DWORD tx[2] = { STGM_DIRECT, STGM_TRANSACTED };
    static const char* txN[2] = { "DIR", "TX" };

    CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
    StgCreateDocfileOnILockBytes(lb, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_TRANSACTED, 0, &root);

    log_s("=== MATRIX: IStorage::CreateStorage (tx parent) ===\r\n");
    for (t = 0; t < 2; t++) {
        for (a = 0; a < 3; a++) {
            log_fmt("  %-3s %-2s:", (LPSTR)txN[t], (LPSTR)g_accN[a]);
            for (s = 0; s < 5; s++) {
                LPSTORAGE sub = NULL;
                DWORD m = g_acc[a] | g_shr[s] | tx[t] | STGM_CREATE;
                HRESULT hr = root->lpVtbl->CreateStorage(root, "SUB", m, 0, 0, &sub);
                if (sub) sub->lpVtbl->Release(sub);
                log_fmt(" %s=%08lX", (LPSTR)g_shrN[s], (DWORD)hr);
            }
            log_s("\r\n");
        }
    }

    log_s("=== MATRIX: IStorage::CreateStream (tx parent) ===\r\n");
    for (t = 0; t < 2; t++) {
        for (a = 0; a < 3; a++) {
            log_fmt("  %-3s %-2s:", (LPSTR)txN[t], (LPSTR)g_accN[a]);
            for (s = 0; s < 5; s++) {
                LPSTREAM stm = NULL;
                DWORD m = g_acc[a] | g_shr[s] | tx[t] | STGM_CREATE;
                HRESULT hr = root->lpVtbl->CreateStream(root, "STM", m, 0, 0, &stm);
                if (stm) stm->lpVtbl->Release(stm);
                log_fmt(" %s=%08lX", (LPSTR)g_shrN[s], (DWORD)hr);
            }
            log_s("\r\n");
        }
    }

    log_s("=== MATRIX: IStorage::OpenStream (existing STM) ===\r\n");
    for (t = 0; t < 2; t++) {
        for (a = 0; a < 3; a++) {
            log_fmt("  %-3s %-2s:", (LPSTR)txN[t], (LPSTR)g_accN[a]);
            for (s = 0; s < 5; s++) {
                LPSTREAM stm = NULL;
                DWORD m = g_acc[a] | g_shr[s] | tx[t];
                HRESULT hr = root->lpVtbl->OpenStream(root, "STM", NULL, m, 0, &stm);
                if (stm) stm->lpVtbl->Release(stm);
                log_fmt(" %s=%08lX", (LPSTR)g_shrN[s], (DWORD)hr);
            }
            log_s("\r\n");
        }
    }

    log_s("=== MATRIX: IStorage::OpenStorage (existing SUB) ===\r\n");
    for (t = 0; t < 2; t++) {
        for (a = 0; a < 3; a++) {
            log_fmt("  %-3s %-2s:", (LPSTR)txN[t], (LPSTR)g_accN[a]);
            for (s = 0; s < 5; s++) {
                LPSTORAGE sub = NULL;
                DWORD m = g_acc[a] | g_shr[s] | tx[t];
                HRESULT hr = root->lpVtbl->OpenStorage(root, "SUB", NULL, m, NULL, 0, &sub);
                if (sub) sub->lpVtbl->Release(sub);
                log_fmt(" %s=%08lX", (LPSTR)g_shrN[s], (DWORD)hr);
            }
            log_s("\r\n");
        }
    }

    /* Element name rules */
    log_s("=== ELEMENT NAMES ===\r\n");
    {
        static const char* names[14] = {
            "", "A",
            "1234567890123456789012345678901",   /* 31 chars */
            "12345678901234567890123456789012",  /* 32 chars */
            "bad/slash", "bad\\back", "bad:colon", "bad!bang",
            "\x01""Ole", "\x05""SummaryInfo", "\x1F""ctrl",
            "CaseTest", "casetest", "\xC4\xD6\xDC"
        };
        static const char* nlbl[14] = {
            "empty", "len1", "len31", "len32",
            "slash", "backslash", "colon", "bang",
            "ctrl01", "ctrl05", "ctrl1F",
            "CaseTest", "casetest_dup", "ansi_C4D6DC"
        };
        int i;
        for (i = 0; i < 14; i++) {
            LPSTREAM stm = NULL;
            HRESULT hr = root->lpVtbl->CreateStream(root, names[i], STGM_FAILIFTHERE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
            if (stm) stm->lpVtbl->Release(stm);
            log_fmt("  name %-14s -> %08lX\r\n", (LPSTR)nlbl[i], (DWORD)hr);
        }
        /* Check case-insensitive open of CaseTest via CASETEST */
        {
            LPSTREAM stm = NULL;
            HRESULT hr = root->lpVtbl->OpenStream(root, "CASETEST", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &stm);
            check("OpenStream case-insensitive", hr == 0 && stm != NULL);
            if (stm) stm->lpVtbl->Release(stm);
        }
        /* Check NULL name in CreateStream */
        {
            LPSTREAM stm = NULL;
            HRESULT hr = root->lpVtbl->CreateStream(root, NULL, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
            log_fmt("  name NULL           -> %08lX\r\n", (DWORD)hr);
            check("CreateStream NULL fails", hr != 0);
        }
    }

    /* NULL filename in StgCreateDocfile (temp file) */
    {
        LPSTORAGE tmp = NULL;
        STATSTG st;
        HRESULT hr = StgCreateDocfile(NULL, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_DELETEONRELEASE, 0, &tmp);
        log_fmt("=== StgCreateDocfile(NULL, DEL) hr=%08lX ===\r\n", (DWORD)hr);
        if (hr == 0 && tmp) {
            _fmemset(&st, 0, sizeof(st));
            tmp->lpVtbl->Stat(tmp, &st, STATFLAG_DEFAULT);
            log_fmt("  temp pwcsName=(VAR) '%s'\r\n", st.pwcsName ? st.pwcsName : (LPSTR)"(null)");
            check("NULL docfile has temp name", st.pwcsName != NULL && st.pwcsName[0] != 0);
            if (st.pwcsName) { LPMALLOC pm=NULL; CoGetMalloc(MEMCTX_TASK,&pm); if(pm){pm->lpVtbl->Free(pm,st.pwcsName);pm->lpVtbl->Release(pm);} }
            tmp->lpVtbl->Release(tmp);
        }
    }

    root->lpVtbl->Release(root);
    lb->lpVtbl->Release(lb);
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;
    g_hf = _lcreat("C:\\S1_STGM.LOG", 0);
    CoInitialize(NULL);

    test_create_ilb_matrix();
    test_open_ilb_matrix();
    test_disk_matrix();
    test_child_matrix_and_names();

    CoUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    if (g_hf != HFILE_ERROR) _lclose(g_hf);
    return 0;
}
