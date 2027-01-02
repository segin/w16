/* p2_blind.c - Executes the 5 blind predictions for OLE2.DLL Part 2
   recorded in /tmp/re/ole2/blind_predictions_p2.txt BEFORE compilation.
   Build: wcl -q -ml -zw -bt=windows -l=windows p2_blind.c compobj.lib storage.lib ole2.lib
*/
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>

static int g_pass = 0, g_fail = 0;

static void log_s(LPCSTR s)
{
    HFILE hf = _lopen("C:\\P2_BLIND.LOG", OF_READWRITE);
    if (hf == HFILE_ERROR) hf = _lcreat("C:\\P2_BLIND.LOG", 0);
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

static const GUID II_Persist = {0x010CL, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};

int PASCAL WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmd, int nShow)
{
    LPBC pbc = NULL;
    LPENUMSTRING pes = (LPENUMSTRING)1;
    LPMONIKER mF = NULL, mA1 = NULL, mA2 = NULL, mI1 = NULL, mI2 = NULL, mR = NULL;
    LPUNKNOWN punk = NULL;
    LPSTREAM pstm = NULL;
    BYTE boBuf[24], raw[32];
    static BYTE expA[4] = { 1, 0, 0, 0 };
    static BYTE expI[13] = { 2,0,0,0, '!',0, 3,0,0,0, 'X','Y',0 };
    HRESULT hr1, hr2;
    DWORD h1 = 0, h2 = 0, cb = 0;
    LARGE_INTEGER z = {0, 0};
    (void)hInst;(void)hPrev;(void)lpCmd;(void)nShow;

    _lclose(_lcreat("C:\\P2_BLIND.LOG", 0));
    OleInitialize(NULL);
    CreateBindCtx(0, &pbc);

    /* BP1: EnumObjectParam -> E_NOTIMPL & NULL; SetBindOptions(20) -> E_INVALIDARG */
    hr1 = pbc->lpVtbl->EnumObjectParam(pbc, &pes);
    _fmemset(boBuf, 0, sizeof(boBuf));
    *(DWORD FAR*)boBuf = 20;
    hr2 = pbc->lpVtbl->SetBindOptions(pbc, (BIND_OPTS FAR*)boBuf);
    log_fmt("  BP1 EnumObjParam=%08lX(ptr=%08lX) SetBO(20)=%08lX\r\n", (DWORD)hr1, (DWORD)pes, (DWORD)hr2);
    check("BP1 EnumObjParam=80000001 SetBO(20)=80000003", (DWORD)hr1 == 0x80000001UL && pes == NULL && (DWORD)hr2 == 0x80000003UL);

    /* BP2: QI(IID_IPersist) -> E_NOINTERFACE; Anti::Hash 0x80000001 & 0x80000002 */
    CreateFileMoniker("C:\\A\\B", &mF);
    CreateAntiMoniker(&mA1);
    mA1->lpVtbl->ComposeWith(mA1, mA1, FALSE, &mA2);
    hr1 = mF->lpVtbl->QueryInterface(mF, &II_Persist, (LPVOID FAR*)&punk);
    if (punk) { punk->lpVtbl->Release(punk); punk = NULL; }
    mA1->lpVtbl->Hash(mA1, &h1);
    mA2->lpVtbl->Hash(mA2, &h2);
    log_fmt("  BP2 QI(IPersist)=%08lX Anti1=%08lX Anti2=%08lX\r\n", (DWORD)hr1, h1, h2);
    check("BP2 QI=80000004 Anti1=80000001 Anti2=80000002", (DWORD)hr1 == 0x80000004UL && h1 == 0x80000001UL && h2 == 0x80000002UL);

    /* BP3: FileMoniker("..\\AB")::Hash == 0x00000084 */
    mF->lpVtbl->Release(mF); mF = NULL;
    CreateFileMoniker("..\\AB", &mF);
    h1 = 0;
    mF->lpVtbl->Hash(mF, &h1);
    log_fmt("  BP3 File('..\\AB') Hash=%08lX (predicted 00000084)\r\n", h1);
    check("BP3 File('..\\AB') Hash == 00000084", h1 == 0x00000084UL);

    /* BP4: Anti(1)::Save exact 4B, Item("!","XY")::Save exact 13B */
    CreateStreamOnHGlobal(NULL, TRUE, &pstm);
    mA1->lpVtbl->Save(mA1, pstm, FALSE);
    pstm->lpVtbl->Seek(pstm, z, STREAM_SEEK_SET, NULL);
    pstm->lpVtbl->Read(pstm, raw, 32, &cb);
    hr1 = (cb == 4 && _fmemcmp(raw, expA, 4) == 0) ? 0 : 1;
    pstm->lpVtbl->Release(pstm); pstm = NULL;

    CreateItemMoniker("!", "XY", &mI1);
    CreateStreamOnHGlobal(NULL, TRUE, &pstm);
    mI1->lpVtbl->Save(mI1, pstm, FALSE);
    pstm->lpVtbl->Seek(pstm, z, STREAM_SEEK_SET, NULL);
    pstm->lpVtbl->Read(pstm, raw, 32, &cb);
    hr2 = (cb == 13 && _fmemcmp(raw, expI, 13) == 0) ? 0 : 1;
    pstm->lpVtbl->Release(pstm); pstm = NULL;
    log_fmt("  BP4 AntiSaveMatch=%d ItemSaveMatch=%d(cb=%lu)\r\n", (hr1 == 0), (hr2 == 0), cb);
    check("BP4 Anti(4B) & Item(13B) Save exact bytes", hr1 == 0 && hr2 == 0);

    /* BP5: File("C:\\A\\B")+Anti(2) -> S_OK & NULL; Item::RelativePathTo -> MK_E_NOTBINDABLE */
    mF->lpVtbl->Release(mF); mF = NULL;
    CreateFileMoniker("C:\\A\\B", &mF);
    mR = (LPMONIKER)1;
    hr1 = mF->lpVtbl->ComposeWith(mF, mA2, FALSE, &mR);
    CreateItemMoniker("!", "ZZ", &mI2);
    hr2 = mI1->lpVtbl->RelativePathTo(mI1, mI2, &mF); /* note: use temp out */
    log_fmt("  BP5 File+Anti2=%08lX(res=%08lX) ItemRelPath=%08lX\r\n", (DWORD)hr1, (DWORD)mR, (DWORD)hr2);
    check("BP5 File+Anti2=S_OK/NULL ItemRelPath=800401E8", hr1 == 0 && mR == NULL && (DWORD)hr2 == 0x800401E8UL);

    if (mF) mF->lpVtbl->Release(mF);
    mA1->lpVtbl->Release(mA1); mA2->lpVtbl->Release(mA2);
    mI1->lpVtbl->Release(mI1); mI2->lpVtbl->Release(mI2);
    pbc->lpVtbl->Release(pbc);
    OleUninitialize();
    log_fmt("SUMMARY pass=%d fail=%d\r\nDONE\r\n", g_pass, g_fail);
    return 0;
}
