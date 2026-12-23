/**
 * @file clp.c
 * @brief w16 Clipboard Viewer: .CLP files read and written.
 *
 * Windows 3.1's layout: a header (C350h, the number of formats), one
 * 85-byte header a format (its number, its data's length and offset, a
 * registered format's name), then the data (clpdata.c).
 */
#include <windows.h>
#include "clipbrd.h"

#define MAXFMT 32

/**
 * @brief The clipboard written to a .CLP file.
 * @param h the viewer @param path the file
 * @return TRUE if written
 */
BOOL clp_save(HWND h, LPCSTR path)
{
    CLPHEADER fh;
    CLPFORMAT fm[MAXFMT];
    HGLOBAL data[MAXFMT];
    UINT f, n = 0, i;
    DWORD off;
    HFILE fd;
    BOOL ok = TRUE;
    HCURSOR oc = SetCursor(LoadCursor(NULL, IDC_WAIT));
    if (!OpenClipboard(h)) {
        SetCursor(oc);
        return FALSE;
    }
    for (f = EnumClipboardFormats(0); f && n < MAXFMT; f = EnumClipboardFormats(f)) {
        DWORD len;
        HGLOBAL g;
        if (!clp_savable(f))
            continue;
        g = clp_pack(f, GetClipboardData(f), &len);
        if (!g)
            continue;
        {
            BYTE *z = (BYTE *)&fm[n];
            for (i = 0; i < sizeof fm[n]; i++)
                z[i] = 0;
        }
        fm[n].format = f;
        fm[n].len = len;
        if (f >= 0xC000u)
            GetClipboardFormatName(f, fm[n].name, CLP_NAMELEN);
        data[n++] = g;
    }
    CloseClipboard();
    fh.id = CLP_ID;
    fh.count = n;
    off = sizeof fh + (DWORD)n * sizeof(CLPFORMAT);
    for (i = 0; i < n; i++) {
        fm[i].off = off;
        off += fm[i].len;
    }
    fd = _lcreat(path, 0);
    if (fd == HFILE_ERROR) {
        ok = FALSE;
    } else {
        if (_lwrite(fd, (LPCSTR)&fh, sizeof fh) != sizeof fh ||
            (n && _lwrite(fd, (LPCSTR)fm, n * sizeof(CLPFORMAT)) != n * sizeof(CLPFORMAT)))
            ok = FALSE;
        for (i = 0; ok && i < n; i++) {
            BYTE FAR *p = (BYTE FAR *)GlobalLock(data[i]);
            if (fm[i].len && _hwrite(fd, (LPCSTR)p, fm[i].len) != (long)fm[i].len)
                ok = FALSE;
            GlobalUnlock(data[i]);
        }
        _lclose(fd);
    }
    for (i = 0; i < n; i++)
        GlobalFree(data[i]);
    SetCursor(oc);
    if (!ok)
        msg_box(h, IDS_CANTSAVE, IDS_TITLE, MB_OK | MB_ICONEXCLAMATION);
    return ok;
}

/**
 * @brief A .CLP file's formats put on the clipboard (which is emptied
 *        first: the viewer its owner).
 * @param h the viewer @param path the file
 * @return TRUE if the file was read
 */
BOOL clp_open(HWND h, LPCSTR path)
{
    OFSTRUCT of;
    CLPHEADER fh;
    CLPFORMAT fm;
    HFILE fd = OpenFile(path, &of, OF_READ);
    UINT i;
    HCURSOR oc;
    if (fd == HFILE_ERROR) {
        msg_box(h, IDS_CANTOPEN, IDS_TITLE, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    if (_lread(fd, (LPSTR)&fh, sizeof fh) != sizeof fh || fh.id != CLP_ID) {
        _lclose(fd);
        msg_box(h, IDS_BADFILE, IDS_TITLE, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    if (!OpenClipboard(h)) {
        _lclose(fd);
        return FALSE;
    }
    oc = SetCursor(LoadCursor(NULL, IDC_WAIT));
    EmptyClipboard();
    for (i = 0; i < fh.count; i++) {
        HGLOBAL g;
        UINT f;
        _llseek(fd, sizeof fh + (long)i * sizeof fm, 0);
        if (_lread(fd, (LPSTR)&fm, sizeof fm) != sizeof fm)
            break;
        f = fm.format;
        if (f >= 0xC000u) {
            fm.name[CLP_NAMELEN - 1] = 0;
            f = RegisterClipboardFormat(fm.name);
        }
        if (!f || !clp_savable(f))
            continue;
        g = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, fm.len ? fm.len : 1);
        if (!g) {
            msg_box(h, IDS_NOMEMORY, IDS_TITLE, MB_OK | MB_ICONEXCLAMATION);
            break;
        }
        _llseek(fd, fm.off, 0);
        if (_hread(fd, GlobalLock(g), fm.len) != (long)fm.len) {
            GlobalUnlock(g);
            GlobalFree(g);
            continue;
        }
        GlobalUnlock(g);
        {
            HANDLE hd = clp_unpack(f, g, fm.len);
            if (hd)
                SetClipboardData(f, hd);
        }
    }
    CloseClipboard();
    _lclose(fd);
    SetCursor(oc);
    return TRUE;
}
