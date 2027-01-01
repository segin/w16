/* pair.h - what the OLE 2 test pair shares (tests/ole2/pair_srv.c, the server,
 * pair_cli.c, the container). Each writes what it is asked and told to a log of
 * its own. */
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <shellapi.h>

#define API_ STDMETHODCALLTYPE __loadds
static const GUID CLSID_PAIR = {0x16160001L, 0x1616, 0x1616, {0x80,0x00,0x16,0x16,0x16,0x16,0x16,0x16}};
#define STDID(name, n) static const GUID name = {n, 0, 0, {0xC0,0,0,0,0,0,0,0x46}}
STDID(I_Unknown, 0x000L); STDID(I_ClassFactory, 0x001L); STDID(I_PersistStorage, 0x10AL); STDID(I_Persist, 0x10CL);
STDID(I_DataObject, 0x10EL); STDID(I_AdviseSink, 0x10FL); STDID(I_OleObject, 0x112L); STDID(I_OleClientSite, 0x118L);

static BOOL is(REFIID a, const GUID FAR *b)
{
    const WORD FAR *p = (const WORD FAR *)a, FAR *q = (const WORD FAR *)b;
    int i;
    for (i = 0; i < 8; i++)
        if (p[i] != q[i])
            return FALSE;
    return TRUE;
}

static void say(LPCSTR f, ...)
{
    char t[200];
    HFILE h = _lopen(LOGNAME, OF_READWRITE | OF_SHARE_DENY_NONE);
    wvsprintf(t, f, (LPSTR)(&f + 1));
    lstrcat(t, "\r\n");
    if (h == HFILE_ERROR)
        h = _lcreat(LOGNAME, 0);
    _llseek(h, 0, 2);
    _lwrite(h, t, lstrlen(t));
    _lclose(h);
}
