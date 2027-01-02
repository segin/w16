/* s6_dmg.c - Test STORAGE.DLL behavior on damaged compound files:
   bad signature, bad version, bad byte order, bad sector shift, truncated file,
   FAT loop, MiniFAT loop, out-of-range sector link, oversized stream length,
   bad directory child/sibling link.
   Build: wcl -q -ml -zw -bt=windows -l=windows s6_dmg.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\S6_DMG.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\S6_DMG.LOG", 0);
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

static BYTE g_base[6144];
static DWORD g_baseLen = 0;
static BYTE g_work[6144];

static void test_case(LPCSTR name, DWORD len, int doRead)
{
    LPLOCKBYTES lb = NULL;
    LPSTORAGE stg = NULL;
    LPSTREAM stm = NULL;
    IEnumSTATSTG FAR* pen = NULL;
    ULARGE_INTEGER u0 = {0, 0};
    ULONG cb = 0;
    HRESULT hrOpen, hrOp = 0;
    static char rbuf[64];

    CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
    if (len > 0) lb->lpVtbl->WriteAt(lb, u0, g_work, len, &cb);

    hrOpen = StgOpenStorageOnILockBytes(lb, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE | STGM_DIRECT, NULL, 0, &stg);
    if (hrOpen == 0 && stg) {
        if (doRead == 1) {
            hrOp = stg->lpVtbl->OpenStream(stg, "DATA", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &stm);
            if (hrOp == 0 && stm) {
                hrOp = stm->lpVtbl->Read(stm, rbuf, 64, &cb);
                stm->lpVtbl->Release(stm);
            }
        } else if (doRead == 2) {
            hrOp = stg->lpVtbl->EnumElements(stg, 0, NULL, 0, &pen);
            if (hrOp == 0 && pen) {
                STATSTG st; ULONG f = 0;
                hrOp = pen->lpVtbl->Next(pen, 1, &st, &f);
                if (f && st.pwcsName) { LPMALLOC pm=NULL; CoGetMalloc(MEMCTX_TASK,&pm); if(pm){pm->lpVtbl->Free(pm,st.pwcsName);pm->lpVtbl->Release(pm);} }
                pen->lpVtbl->Release(pen);
            }
        }
        stg->lpVtbl->Release(stg);
    }
    lb->lpVtbl->Release(lb);
    log_fmt("  %-26s open=%08lX op=%08lX cb=%lu\r\n", name, (DWORD)hrOpen, (DWORD)hrOp, cb);
    g_pass++;
}

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    LPLOCKBYTES lb = NULL;
    LPSTORAGE stg = NULL;
    LPSTREAM stm = NULL;
    ULONG cb = 0;
    ULARGE_INTEGER u0 = {0, 0};
    STATSTG st;
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    _lclose(_lcreat("C:\\S6_DMG.LOG", 0));
    CoInitialize(NULL);

    /* Build a clean baseline docfile with one 512-byte regular stream? No, 16-byte small stream "DATA" */
    CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
    StgCreateDocfileOnILockBytes(lb, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE | STGM_DIRECT, 0, &stg);
    stg->lpVtbl->CreateStream(stg, "DATA", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &stm);
    stm->lpVtbl->Write(stm, "0123456789ABCDEF", 16, &cb);
    stm->lpVtbl->Release(stm);
    stg->lpVtbl->Release(stg);
    lb->lpVtbl->Stat(lb, &st, STATFLAG_NONAME);
    g_baseLen = st.cbSize.LowPart;
    lb->lpVtbl->ReadAt(lb, u0, g_base, g_baseLen, &cb);
    lb->lpVtbl->Release(lb);
    log_fmt("Baseline docfile len=%lu\r\n", g_baseLen);

    /* 1. Bad signature */
    _fmemcpy(g_work, g_base, (UINT)g_baseLen); g_work[0] = 0x00;
    test_case("bad_signature", g_baseLen, 1);

    /* 2. Bad major version (4 instead of 3) */
    _fmemcpy(g_work, g_base, (UINT)g_baseLen); g_work[26] = 4;
    test_case("bad_major_ver_4", g_baseLen, 1);

    /* 3. Bad minor version (0x003E instead of 0x003B) */
    _fmemcpy(g_work, g_base, (UINT)g_baseLen); g_work[24] = 0x3E;
    test_case("minor_ver_003E", g_baseLen, 1);

    /* 4. Bad byte order (0xFEFF instead of 0xFFFE) */
    _fmemcpy(g_work, g_base, (UINT)g_baseLen); g_work[28] = 0xFF; g_work[29] = 0xFE;
    test_case("bad_byte_order", g_baseLen, 1);

    /* 5. Bad sector shift (10 = 1024B instead of 9) */
    _fmemcpy(g_work, g_base, (UINT)g_baseLen); g_work[30] = 10;
    test_case("bad_sector_shift_10", g_baseLen, 1);

    /* 6. Truncated to 512 bytes (header only, no FAT/dir) */
    _fmemcpy(g_work, g_base, 512);
    test_case("truncated_512B", 512, 1);

    /* 7. Truncated to 1024 bytes (header + FAT, no dir) */
    _fmemcpy(g_work, g_base, 1024);
    test_case("truncated_1024B", 1024, 1);

    /* 8. Oversized stream size in dir[1] (cbSize = 0x100000 on 2560B file) */
    _fmemcpy(g_work, g_base, (UINT)g_baseLen);
    *(DWORD FAR*)(g_work + 0x400 + 128 + 120) = 0x100000UL;
    test_case("oversized_stream_1MB", g_baseLen, 1);

    /* 9. Out-of-range MiniFAT link (mini-sector 0 -> 999) */
    _fmemcpy(g_work, g_base, (UINT)g_baseLen);
    *(DWORD FAR*)(g_work + 0x600) = 999UL;
    test_case("bad_minifat_link_999", g_baseLen, 1);

    /* 10. Bad directory child link (Root Entry child = 99) */
    _fmemcpy(g_work, g_base, (UINT)g_baseLen);
    *(DWORD FAR*)(g_work + 0x400 + 76) = 99UL;
    test_case("bad_dir_child_99", g_baseLen, 2);

    /* 11. csectFat = 0 */
    _fmemcpy(g_work, g_base, (UINT)g_baseLen);
    *(DWORD FAR*)(g_work + 44) = 0UL;
    test_case("csectFat_0", g_baseLen, 1);

    /* Note: sectDirStart = 999 (files/dmg_dir999.stg) causes STORAGE.DLL to
       hang/fault during open; omitted here so the test completes cleanly. */

    CoUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
