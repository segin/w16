/**
 * @file tk107.c
 * @brief TK107.EXE: OpenFile with OF_EXIST, OF_DELETE and OF_REOPEN against the access mode (GitHub issue 3: Microsoft's
 *        Setup Toolkit asks OF_EXIST | OF_WRITE whether a file is read-only). A read-only file, an ordinary one, one held
 *        open. In DOSBox-X: DOSBox does not set attributes. Boot-test case ofexist.
 */
#include <windows.h>

#define TK_REF "tk107ref.h"
#include "tklog.h"

static char *files[] = { "C:\\TK107RO.TMP", "C:\\TK107RW.TMP", "C:\\TK107NO.TMP" };

static WORD attributes(const char *f, WORD set, WORD v);
#pragma aux attributes = "push ds" "mov ax,ss" "mov ds,ax" "mov ax,4301h" "test bx,bx" "jnz go" "dec ax" "go: int 21h" "jnc ok" \
    "mov cx,0FFFFh" "ok: pop ds" parm [dx] [bx] [cx] value [cx] modify [ax]

static void show(const char *what, const char *f, WORD flags, HFILE h, WORD err, WORD path)
{
    static char line[120];
    wsprintf(line, "OBS %s %s %04X=%s err %u path %s\r\n", (LPSTR)what, (LPSTR)(f + 8), flags, (LPSTR)(h == HFILE_ERROR ? "-1" : h ? "handle" : "0"), err,
             (LPSTR)(path ? "set" : "empty"));
    out(line);
}

int __cdecl tmain(void)
{
    static const WORD kind[] = { 0, OF_EXIST, OF_EXIST | OF_VERIFY, OF_PARSE };
    static const WORD mode[] = { OF_READ, OF_WRITE, OF_READWRITE, OF_WRITE | OF_SHARE_EXCLUSIVE, OF_READWRITE | OF_SHARE_DENY_NONE, 3 };
    OFSTRUCT of;
    HFILE h, held;
    int i, k, m;
    out("TK107 start\r\n");
    for (i = 0; i < 2; i++) { h = _lcreat(files[i], 0); _lclose(h); }
    attributes(files[0], 1, 1);
    out("OBS attribute RO="); outhex(attributes(files[0], 0, 0) & 1); out("\r\n");
    for (i = 0; i < 3; i++)
        for (k = 0; k < 4; k++)
            for (m = 0; m < 6; m++) {
                of.szPathName[0] = 0;
                of.nErrCode = 0x55;
                h = OpenFile(files[i], &of, kind[k] | mode[m]);
                show("open", files[i], kind[k] | mode[m], h, of.nErrCode, of.szPathName[0]);
                if (h != HFILE_ERROR && !(kind[k] & (OF_EXIST | OF_PARSE))) _lclose(h);
            }
    /* found by its name alone: the current directory */
    for (m = 0; m < 6; m++) {
        of.nErrCode = 0x55;
        h = OpenFile("TK107RO.TMP", &of, OF_EXIST | mode[m]);
        show("name", files[0], OF_EXIST | mode[m], h, of.nErrCode, of.szPathName[0]);
    }
    OpenFile(files[0], &of, OF_READ | OF_EXIST);
    h = OpenFile("", &of, OF_REOPEN | OF_EXIST | OF_WRITE);
    show("reopen", files[0], OF_REOPEN | OF_EXIST | OF_WRITE, h, of.nErrCode, of.szPathName[0]);
    /* deleting: a read-only one, with the mode there; then ones that can go */
    for (m = 2; m >= 0; m--) {
        of.nErrCode = 0x55;
        h = OpenFile(files[0], &of, OF_DELETE | mode[m]);
        show("delete", files[0], OF_DELETE | mode[m], h, of.nErrCode, of.szPathName[0]);
    }
    held = _lopen(files[1], OF_READWRITE | OF_SHARE_EXCLUSIVE);
    h = OpenFile(files[1], &of, OF_EXIST | OF_READ);
    show("held", files[1], OF_EXIST, h, of.nErrCode, of.szPathName[0]);
    _lclose(held);
    h = OpenFile(files[1], &of, OF_DELETE | OF_WRITE);
    show("delete", files[1], OF_DELETE | OF_WRITE, h, of.nErrCode, of.szPathName[0]);
    attributes(files[0], 1, 0);
    h = OpenFile(files[0], &of, OF_DELETE);
    show("delete", files[0], OF_DELETE, h, of.nErrCode, of.szPathName[0]);
    out("TK107 end\r\n");
    return 0;
}
