/* s2_ops.c - Comprehensive test of top-level APIs and all methods of
   IStorage, IStream, IEnumSTATSTG, and IRootStorage on Microsoft's STORAGE.DLL.
   Build: wcl -q -ml -zw -bt=windows -l=windows s2_ops.c compobj.lib storage.lib ole2.lib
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
    HFILE hf = _lopen("C:\\S2_OPS.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\S2_OPS.LOG", 0);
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
    if (cond) { g_pass++; log_fmt("  CHECK %-42s PASS\r\n", name); }
    else      { g_fail++; log_fmt("  CHECK %-42s FAIL\r\n", name); }
}

static void free_ole(LPVOID pv)
{
    LPMALLOC pm = NULL;
    if (!pv) return;
    if (CoGetMalloc(MEMCTX_TASK, &pm) == 0 && pm) {
        pm->lpVtbl->Free(pm, pv);
        pm->lpVtbl->Release(pm);
    }
}

static const GUID TEST_CLSID = {0x12345678L, 0x9ABC, 0xDEF0, {0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88}};
static const GUID MY_IID_IRoot = {0x00000012L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID MY_IID_IMarsh = {0x00000003L, 0x0000, 0x0000, {0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

static void test_pre_coinit(void)
{
    LPLOCKBYTES lb = NULL;
    LPSTORAGE stg = NULL;
    HRESULT hr1, hr2, hr3;
    log_s("=== 1. BEFORE CoInitialize ===\r\n");
    hr1 = StgIsStorageFile("C:\\NO_SUCH.STG");
    hr2 = CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
    hr3 = (lb != NULL) ? StgCreateDocfileOnILockBytes(lb, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &stg) : E_FAIL;
    log_fmt("  pre-CoInit: IsStgFile=%08lX CreateILB=%08lX CreateDocOnILB=%08lX\r\n", (DWORD)hr1, (DWORD)hr2, (DWORD)hr3);
    if (stg) stg->lpVtbl->Release(stg);
    if (lb) lb->lpVtbl->Release(lb);
    check("pre-CoInit IsStgFile missing -> 80030002", hr1 == STG_E_FILENOTFOUND);
}

static void test_is_storage_and_settimes(void)
{
    HFILE hf;
    static const BYTE sig8[8] = { 0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1 };
    static BYTE z512[512];
    HRESULT hr;
    LPSTORAGE stg = NULL;
    FILETIME ft1, ft2, ft3;

    log_s("=== 2. StgIsStorageFile, StgIsStorageILockBytes, StgSetTimes ===\r\n");
    /* Empty file (0 bytes) */
    hf = _lcreat("C:\\S2_ZERO.BIN", 0); _lclose(hf);
    hr = StgIsStorageFile("C:\\S2_ZERO.BIN");
    log_fmt("  IsStgFile(0B)=%08lX\r\n", (DWORD)hr);
    check("IsStgFile 0B -> S_FALSE (1)", hr == ResultFromScode(S_FALSE));

    /* 7-byte partial signature */
    hf = _lcreat("C:\\S2_7B.BIN", 0); _lwrite(hf, (LPCSTR)sig8, 7); _lclose(hf);
    hr = StgIsStorageFile("C:\\S2_7B.BIN");
    log_fmt("  IsStgFile(7B)=%08lX\r\n", (DWORD)hr);
    check("IsStgFile 7B -> S_FALSE (1)", hr == ResultFromScode(S_FALSE));

    /* 8-byte signature only */
    hf = _lcreat("C:\\S2_8B.BIN", 0); _lwrite(hf, (LPCSTR)sig8, 8); _lclose(hf);
    hr = StgIsStorageFile("C:\\S2_8B.BIN");
    log_fmt("  IsStgFile(8B sig)=%08lX\r\n", (DWORD)hr);
    check("IsStgFile 8B sig -> S_OK (0)", hr == 0);

    /* Bad 8-byte header */
    _fmemset(z512, 0x41, sizeof(z512));
    hf = _lcreat("C:\\S2_BAD.BIN", 0); _lwrite(hf, (LPCSTR)z512, 512); _lclose(hf);
    hr = StgIsStorageFile("C:\\S2_BAD.BIN");
    log_fmt("  IsStgFile(bad 512B)=%08lX\r\n", (DWORD)hr);
    check("IsStgFile bad 512B -> S_FALSE (1)", hr == ResultFromScode(S_FALSE));

    /* Valid docfile + open exclusive test */
    hr = StgCreateDocfile("C:\\S2_VAL.STG", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &stg);
    if (hr == 0 && stg) {
        HRESULT hrOpen = StgIsStorageFile("C:\\S2_VAL.STG");
        log_fmt("  IsStgFile(while open SX)=%08lX\r\n", (DWORD)hrOpen);
        stg->lpVtbl->Release(stg);
        hr = StgIsStorageFile("C:\\S2_VAL.STG");
        log_fmt("  IsStgFile(valid closed)=%08lX\r\n", (DWORD)hr);
        check("IsStgFile valid closed -> S_OK", hr == 0);
    }

    /* StgIsStorageILockBytes */
    {
        LPLOCKBYTES lb = NULL;
        ULONG cb = 0;
        ULARGE_INTEGER u0 = {0, 0};
        CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
        hr = StgIsStorageILockBytes(lb);
        log_fmt("  IsStgILB(0B)=%08lX\r\n", (DWORD)hr);
        check("IsStgILB 0B -> S_FALSE", hr == ResultFromScode(S_FALSE));
        lb->lpVtbl->WriteAt(lb, u0, sig8, 8, &cb);
        hr = StgIsStorageILockBytes(lb);
        log_fmt("  IsStgILB(8B sig)=%08lX\r\n", (DWORD)hr);
        check("IsStgILB 8B sig -> S_OK", hr == 0);
        lb->lpVtbl->Release(lb);
    }

    /* StgSetTimes */
    ft1.dwLowDateTime = 0x10000000UL; ft1.dwHighDateTime = 0x01C00000UL;
    ft2.dwLowDateTime = 0x20000000UL; ft2.dwHighDateTime = 0x01C00000UL;
    ft3.dwLowDateTime = 0x30000000UL; ft3.dwHighDateTime = 0x01C00000UL;
    hr = StgSetTimes("C:\\S2_VAL.STG", &ft1, &ft2, &ft3);
    log_fmt("  StgSetTimes(valid)=%08lX\r\n", (DWORD)hr);
    hr = StgSetTimes("C:\\NO_SUCH.STG", &ft1, &ft2, &ft3);
    log_fmt("  StgSetTimes(missing)=%08lX\r\n", (DWORD)hr);
    check("StgSetTimes missing -> 80030002", hr == STG_E_FILENOTFOUND);
}

static void test_stream_methods(void)
{
    LPLOCKBYTES lb = NULL;
    LPSTORAGE stg = NULL;
    LPSTREAM stm = NULL, stm2 = NULL, stmClone = NULL;
    HRESULT hr;
    ULONG cb = 0;
    LARGE_INTEGER li;
    ULARGE_INTEGER uli, uli2;
    char buf[32];
    STATSTG st;

    log_s("=== 3. IStream METHODS ===\r\n");
    CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
    StgCreateDocfileOnILockBytes(lb, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &stg);
    stg->lpVtbl->CreateStream(stg, "S", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);

    /* Write "0123456789" */
    hr = stm->lpVtbl->Write(stm, "0123456789", 10, &cb);
    check("Write 10B", hr == 0 && cb == 10);

    /* Seek beyond end (pos=20), then Read (0 bytes), then Write "XY" (zero-fills 10..19) */
    li.LowPart = 20; li.HighPart = 0;
    hr = stm->lpVtbl->Seek(stm, li, STREAM_SEEK_SET, &uli);
    log_fmt("  Seek(20,SET) hr=%08lX pos=%lu\r\n", (DWORD)hr, uli.LowPart);
    check("Seek beyond end -> pos=20", hr == 0 && uli.LowPart == 20);
    cb = 99;
    hr = stm->lpVtbl->Read(stm, buf, 5, &cb);
    log_fmt("  Read past EOF hr=%08lX cb=%lu\r\n", (DWORD)hr, cb);
    check("Read past EOF -> S_OK cb=0", hr == 0 && cb == 0);
    hr = stm->lpVtbl->Write(stm, "XY", 2, &cb);
    check("Write at pos=20 -> 2B", hr == 0 && cb == 2);

    /* Verify zero fill at 10..19 and Read across EOF (from 18, ask 10 -> gets 4: 0,0,'X','Y') */
    li.LowPart = 18; li.HighPart = 0;
    stm->lpVtbl->Seek(stm, li, STREAM_SEEK_SET, NULL);
    _fmemset(buf, 0xCC, sizeof(buf));
    hr = stm->lpVtbl->Read(stm, buf, 10, &cb);
    log_fmt("  Read across EOF hr=%08lX cb=%lu bytes=%02X %02X %02X %02X\r\n",
            (DWORD)hr, cb, (BYTE)buf[0], (BYTE)buf[1], (BYTE)buf[2], (BYTE)buf[3]);
    check("Read across EOF -> 4B (00 00 58 59)", hr == 0 && cb == 4 && buf[0]==0 && buf[1]==0 && buf[2]=='X' && buf[3]=='Y');

    /* Negative seek before 0 */
    li.LowPart = (DWORD)(-5L); li.HighPart = (DWORD)(-1L);
    uli.LowPart = 0xDEADUL; uli.HighPart = 0;
    hr = stm->lpVtbl->Seek(stm, li, STREAM_SEEK_SET, &uli);
    log_fmt("  Seek(-5,SET) hr=%08lX outPos=0x%lX\r\n", (DWORD)hr, uli.LowPart);
    check("Seek(-5,SET) fails", hr != 0);

    /* SetSize up to 5000 (mini->regular promotion!) then down to 10 */
    uli.LowPart = 5000; uli.HighPart = 0;
    hr = stm->lpVtbl->SetSize(stm, uli);
    stm->lpVtbl->Stat(stm, &st, STATFLAG_NONAME);
    check("SetSize up 5000", hr == 0 && st.cbSize.LowPart == 5000);
    uli.LowPart = 10; uli.HighPart = 0;
    hr = stm->lpVtbl->SetSize(stm, uli);
    stm->lpVtbl->Stat(stm, &st, STATFLAG_NONAME);
    check("SetSize down 10", hr == 0 && st.cbSize.LowPart == 10);

    /* Clone: check independent seek position */
    li.LowPart = 3; li.HighPart = 0;
    stm->lpVtbl->Seek(stm, li, STREAM_SEEK_SET, NULL);
    hr = stm->lpVtbl->Clone(stm, &stmClone);
    check("Clone succeeds", hr == 0 && stmClone != NULL);
    if (stmClone) {
        li.LowPart = 0; li.HighPart = 0;
        stmClone->lpVtbl->Seek(stmClone, li, STREAM_SEEK_CUR, &uli);
        check("Clone inherits pos=3", uli.LowPart == 3);
        li.LowPart = 7; li.HighPart = 0;
        stmClone->lpVtbl->Seek(stmClone, li, STREAM_SEEK_SET, NULL);
        li.LowPart = 0; li.HighPart = 0;
        stm->lpVtbl->Seek(stm, li, STREAM_SEEK_CUR, &uli2);
        check("Clone pos independent (orig still 3)", uli2.LowPart == 3);
        stmClone->lpVtbl->Release(stmClone);
    }

    /* CopyTo within same stream (overlap!) */
    li.LowPart = 0; li.HighPart = 0;
    stm->lpVtbl->Seek(stm, li, STREAM_SEEK_SET, NULL);
    uli.LowPart = 5; uli.HighPart = 0;
    hr = stm->lpVtbl->CopyTo(stm, stm, uli, &uli2, &st.cbSize);
    log_fmt("  CopyTo(self, 5) hr=%08lX r=%lu w=%lu\r\n", (DWORD)hr, uli2.LowPart, st.cbSize.LowPart);

    /* CopyTo to another stream */
    stg->lpVtbl->CreateStream(stg, "S2", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm2);
    li.LowPart = 0; li.HighPart = 0;
    stm->lpVtbl->Seek(stm, li, STREAM_SEEK_SET, NULL);
    uli.LowPart = 10; uli.HighPart = 0;
    hr = stm->lpVtbl->CopyTo(stm, stm2, uli, &uli2, &st.cbSize);
    check("CopyTo(other, 10) r=10 w=10", hr == 0 && uli2.LowPart == 10 && st.cbSize.LowPart == 10);

    /* LockRegion / UnlockRegion on IStream */
    uli.LowPart = 0; uli.HighPart = 0; uli2.LowPart = 10; uli2.HighPart = 0;
    hr = stm->lpVtbl->LockRegion(stm, uli, uli2, LOCK_EXCLUSIVE);
    log_fmt("  IStream::LockRegion hr=%08lX\r\n", (DWORD)hr);
    check("IStream::LockRegion -> 80030001", hr == STG_E_INVALIDFUNCTION);

    /* Commit / Revert on direct IStream */
    log_fmt("  IStream::Commit=%08lX Revert=%08lX\r\n",
            (DWORD)stm->lpVtbl->Commit(stm, 0), (DWORD)stm->lpVtbl->Revert(stm));

    stm2->lpVtbl->Release(stm2);
    stm->lpVtbl->Release(stm);
    stg->lpVtbl->Release(stg);
    lb->lpVtbl->Release(lb);
}

static void test_storage_enum_reverted_snb(void)
{
    LPSTORAGE root = NULL, sub = NULL, dst = NULL;
    LPSTREAM stm = NULL;
    IEnumSTATSTG FAR* pen = NULL;
    IRootStorage FAR* proot = NULL;
    HRESULT hr;
    STATSTG st, arr[4];
    ULONG fetched = 0, cb = 0;
    FILETIME ft = { 0x12345678UL, 0x01C01234UL };

    log_s("=== 4. IStorage, IEnumSTATSTG, STG_E_REVERTED, SNB, IRootStorage ===\r\n");
    hr = StgCreateDocfile("C:\\S2_OPS.STG", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_TRANSACTED, 0, &root);
    check("Create transacted disk docfile", hr == 0 && root != NULL);
    if (!root) return;

    /* SetClass, SetStateBits, Stat */
    hr = root->lpVtbl->SetClass(root, &TEST_CLSID);
    check("SetClass", hr == 0);
    hr = root->lpVtbl->SetStateBits(root, 0x12345678UL, 0x0F0F0F0FUL);
    log_fmt("  SetStateBits hr=%08lX\r\n", (DWORD)hr);
    _fmemset(&st, 0, sizeof(st));
    hr = root->lpVtbl->Stat(root, &st, STATFLAG_DEFAULT);
    check("Stat clsid & stateBits", hr == 0 && _fmemcmp(&st.clsid, &TEST_CLSID, 16) == 0 && st.grfStateBits == 0x02040608UL);
    free_ole(st.pwcsName);

    /* Create sub-storage and stream, test Rename, SetElementTimes, EnumElements, MoveElementTo */
    root->lpVtbl->CreateStorage(root, "SubA", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &sub);
    sub->lpVtbl->CreateStream(sub, "Item1", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
    stm->lpVtbl->Write(stm, "HELLO", 5, &cb);
    stm->lpVtbl->Release(stm); stm = NULL;
    hr = sub->lpVtbl->RenameElement(sub, "Item1", "Item1R");
    check("RenameElement", hr == 0);
    hr = sub->lpVtbl->SetElementTimes(sub, "Item1R", &ft, &ft, &ft);
    log_fmt("  SetElementTimes(stream) hr=%08lX\r\n", (DWORD)hr);
    hr = root->lpVtbl->SetElementTimes(root, "SubA", &ft, &ft, &ft);
    log_fmt("  SetElementTimes(storage) hr=%08lX\r\n", (DWORD)hr);

    /* Child invalidation on parent Revert -> STG_E_REVERTED (80030102) */
    root->lpVtbl->Commit(root, 0);
    root->lpVtbl->CreateStream(root, "TempStm", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
    root->lpVtbl->Revert(root);
    hr = stm->lpVtbl->Write(stm, "X", 1, &cb);
    log_fmt("  Child after parent Revert hr=%08lX\r\n", (DWORD)hr);
    check("Child after parent Revert -> 80030102", hr == STG_E_REVERTED);
    stm->lpVtbl->Release(stm); stm = NULL;
    sub->lpVtbl->Release(sub); sub = NULL;

    /* EnumElements: Next, Skip, Reset, Clone */
    root->lpVtbl->CreateStream(root, "KeepMe", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
    stm->lpVtbl->Write(stm, "KEEP", 4, &cb); stm->lpVtbl->Release(stm);
    root->lpVtbl->CreateStream(root, "SkipMe", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
    stm->lpVtbl->Write(stm, "SKIP", 4, &cb); stm->lpVtbl->Release(stm);
    root->lpVtbl->Commit(root, 0);

    hr = root->lpVtbl->EnumElements(root, 0, NULL, 0, &pen);
    check("EnumElements", hr == 0 && pen != NULL);
    if (pen) {
        IEnumSTATSTG FAR* pen2 = NULL;
        hr = pen->lpVtbl->Next(pen, 4, arr, &fetched);
        log_fmt("  Enum Next(4) hr=%08lX fetched=%lu\r\n", (DWORD)hr, fetched);
        check("Enum Next(4) -> S_FALSE fetched=3", hr == ResultFromScode(S_FALSE) && fetched == 3);
        while (fetched > 0) { free_ole(arr[--fetched].pwcsName); }
        pen->lpVtbl->Reset(pen);
        hr = pen->lpVtbl->Skip(pen, 1);
        check("Enum Skip(1) -> S_OK", hr == 0);
        hr = pen->lpVtbl->Clone(pen, &pen2);
        check("Enum Clone -> S_OK", hr == 0 && pen2 != NULL);
        if (pen2) {
            hr = pen2->lpVtbl->Next(pen2, 1, arr, &fetched);
            check("Enum Clone Next(1) -> S_OK", hr == 0 && fetched == 1);
            if (fetched) free_ole(arr[0].pwcsName);
            pen2->lpVtbl->Release(pen2);
        }
        pen->lpVtbl->Release(pen);
    }

    /* MoveElementTo (MOVE & COPY) into another storage */
    StgCreateDocfile("C:\\S2_DST.STG", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &dst);
    if (dst) {
        hr = root->lpVtbl->MoveElementTo(root, "KeepMe", dst, "CopiedKeep", STGMOVE_COPY);
        check("MoveElementTo COPY", hr == 0);
        hr = dst->lpVtbl->OpenStream(dst, "CopiedKeep", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &stm);
        check("CopiedKeep exists in dst", hr == 0 && stm != NULL);
        if (stm) stm->lpVtbl->Release(stm);
        dst->lpVtbl->Release(dst);
    }

    /* IRootStorage::SwitchToFile */
    hr = root->lpVtbl->QueryInterface(root, &MY_IID_IRoot, (LPVOID FAR*)&proot);
    check("QI(IRootStorage)", hr == 0 && proot != NULL);
    if (proot) {
        hr = proot->lpVtbl->SwitchToFile(proot, "C:\\S2_SW.STG");
        log_fmt("  SwitchToFile hr=%08lX\r\n", (DWORD)hr);
        check("SwitchToFile -> S_OK", hr == 0);
        proot->lpVtbl->Release(proot);
    }
    root->lpVtbl->Release(root); root = NULL;

    /* SNB exclusion & pstgPriority in StgOpenStorage */
    {
        LPSTR snb[2] = { "SkipMe", NULL };
        LPSTORAGE pri = NULL;
        hr = StgOpenStorage("C:\\S2_SW.STG", NULL, STGM_READ | STGM_SHARE_DENY_WRITE | STGM_PRIORITY, NULL, 0, &pri);
        log_fmt("  StgOpenStorage(PRIORITY) hr=%08lX\r\n", (DWORD)hr);
        check("StgOpenStorage PRIORITY", hr == 0 && pri != NULL);
        hr = StgOpenStorage("C:\\S2_SW.STG", pri, STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_TRANSACTED, snb, 0, &root);
        log_fmt("  StgOpenStorage(pstgPriority+SNB) hr=%08lX\r\n", (DWORD)hr);
        check("StgOpenStorage pstgPriority+SNB", hr == 0 && root != NULL);
        if (root) {
            HRESULT h1, h2;
            h1 = root->lpVtbl->OpenStream(root, "KeepMe", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &stm);
            if (stm) {
                STATSTG st1; stm->lpVtbl->Stat(stm, &st1, STATFLAG_NONAME);
                check("SNB kept KeepMe (4B)", h1 == 0 && st1.cbSize.LowPart == 4);
                stm->lpVtbl->Release(stm); stm = NULL;
            }
            h2 = root->lpVtbl->OpenStream(root, "SkipMe", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &stm);
            if (stm) {
                STATSTG st2; stm->lpVtbl->Stat(stm, &st2, STATFLAG_NONAME);
                log_fmt("  After SNB: KeepMe=%08lX SkipMe=%08lX SkipMe.sz=%lu\r\n", (DWORD)h1, (DWORD)h2, st2.cbSize.LowPart);
                check("SNB emptied SkipMe to 0B", h2 == 0 && st2.cbSize.LowPart == 0);
                stm->lpVtbl->Release(stm); stm = NULL;
            }
            root->lpVtbl->Release(root);
        }
        /* NOTE: StgOpenStorage with pstgPriority != NULL already releases pri! */
    }
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;
    _lclose(_lcreat("C:\\S2_OPS.LOG", 0));

    test_pre_coinit();
    CoInitialize(NULL);
    test_is_storage_and_settimes();
    test_stream_methods();
    test_storage_enum_reverted_snb();
    CoUninitialize();

    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
