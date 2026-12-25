/**
 * @file file.c
 * @brief w16 Recorder: .REC files, read and written whole (rec.h).
 */
#include "recorder.h"

/** @brief INT 21h AH=56h. @return 0: done */
static int dos_rename(LPCSTR from, LPCSTR to);
#pragma aux dos_rename = "push ds" "mov ds,cx" "mov ah,56h" "int 21h" "pop ds" "sbb ax,ax" \
    parm [cx dx] [es di] value [ax] modify exact [ax cx dx di es];

void clear_all(void)
{
    while (nmacros)
        free_macro(&macros[--nmacros]);
    DelHotKey(0, 0);
}
/** @brief A block of the file: its mark, then n bytes. @return NULL: it is not there */
static HGLOBAL block(HFILE f, DWORD at, WORD n, WORD magic, BOOL *memory)
{
    WORD m = 0;
    HGLOBAL h;
    LPSTR p;
    BOOL ok;
    if (_llseek(f, at, 0) != (LONG)at || _lread(f, &m, 2) != 2 || m != magic)
        return NULL;
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, n);
    if (!h) {
        *memory = FALSE;
        return NULL;
    }
    p = GlobalLock(h);
    ok = _lread(f, p, n) == n;
    GlobalUnlock(h);
    if (!ok) {
        GlobalFree(h);
        return NULL;
    }
    return h;
}
/** @brief Are a macro's events sound? Every one's window name must end in
 *         the block. */
static BOOL sound(HGLOBAL h, WORD cb)
{
    RECEVENT FAR *e = (RECEVENT FAR *)GlobalLock(h);
    LPSTR p = (LPSTR)e;
    WORD i, n;
    BOOL ok = cb > sizeof *e && (n = e[0].lo) > 1 && (DWORD)n * sizeof *e < cb && !p[cb - 1];
    if (ok)
        for (i = 1; i < n; i++)
            if (e[i].win < n * sizeof *e || e[i].win >= cb)
                ok = FALSE;
    GlobalUnlock(h);
    return ok;
}
BOOL file_load(LPCSTR name, BOOL merge)
{
    OFSTRUCT of;
    HFILE f = OpenFile(name, &of, OF_READ | OF_SHARE_DENY_WRITE);
    FILEHEAD head;
    FILEMACRO d;
    MACRO m;
    WORD i, magic = 0;
    int error = 0, was = nmacros;
    BOOL memory = TRUE, dupkeys = FALSE;
    char full[144];
    if (f == HFILE_ERROR) {
        say(hmain, S_NOOPEN, name, MB_OK);
        return FALSE;
    }
    OemToAnsi((LPCSTR)of.szPathName, full);
    if (_lread(f, &head, sizeof head) != sizeof head || head.magic != MAGIC_FILE || head.version != REC_VERSION)
        error = S_NOTREC;
    else {
        if (!merge) {
            clear_all();
            was = 0;
        }
        if (_llseek(f, head.dir, 0) != (LONG)head.dir || _lread(f, &magic, 2) != 2 || magic != MAGIC_DIR)
            error = S_BADFILE;
        for (i = 0; !error && i < head.n; i++) {
            if (_llseek(f, head.dir + 2 + (DWORD)i * sizeof d, 0) < 0 || _lread(f, &d, sizeof d) != sizeof d) {
                error = S_BADFILE;
                break;
            }
            m.key = d.key; m.flags = d.flags; m.cx = d.cx; m.cy = d.cy;
            m.cb = d.cbcode; m.cbtext = d.cbtext;
            d.name[NAMEMAX] = 0;
            lstrcpy(m.name, d.name);
            m.text = NULL;
            m.code = block(f, d.code, d.cbcode, MAGIC_CODE, &memory);
            if (m.code && !sound(m.code, m.cb)) {
                GlobalFree(m.code);
                m.code = NULL;
            }
            if (m.code && m.cbtext) {
                m.text = block(f, d.text, d.cbtext, MAGIC_TEXT, &memory);
                if (m.text) {
                    LPSTR p = GlobalLock(m.text);
                    p[m.cbtext - 1] = 0;
                    GlobalUnlock(m.text);
                } else
                    m.cbtext = 0;
            }
            if (!m.code)
                error = memory ? S_BADFILE : E_NOMEMORY;
            else {
                if (m.key && by_key(m.key, m.flags, -1) >= 0) {
                    m.key = 0;
                    m.flags &= ~MF_KEYS_;
                    dupkeys = TRUE;
                    if (!m.name[0])
                        wsprintf(m.name, "Macro %d", nmacros + 1);
                }
                if (!add_macro(&m)) {
                    free_macro(&m);
                    error = S_TOOMANY;
                }
            }
        }
    }
    _lclose(f);
    if (error) {
        while (nmacros > was)
            free_macro(&macros[--nmacros]);
        all_keys();
        show_list(0);
        say(hmain, error, full, MB_OK);
        if (!merge && error != S_NOTREC) {
            filename[0] = 0;
            dirty = FALSE;
        }
        set_title();
        return FALSE;
    }
    if (!merge) {
        lstrcpy(filename, full);
        dirty = FALSE;
    } else
        dirty = TRUE;
    set_title();
    show_list(merge ? was : 0);
    if (dupkeys)
        say(hmain, S_DUPKEYS, NULL, MB_OK | MB_ICONINFORMATION);
    return TRUE;
}

static BOOL put(HFILE f, const void FAR *p, WORD n) { return !n || _lwrite(f, p, n) == n; }
/** @brief A block with its mark. */
static BOOL putblock(HFILE f, WORD magic, HGLOBAL h, WORD n)
{
    BOOL ok = put(f, &magic, 2) && put(f, GlobalLock(h), n);
    GlobalUnlock(h);
    return ok;
}
/** @brief Written beside the old file, which goes only when all is well. */
BOOL file_save(LPCSTR name)
{
    char dir[144], tmp[160];
    OFSTRUCT of;
    FILEHEAD head;
    FILEMACRO d;
    WORD magic = MAGIC_DIR;
    DWORD at = sizeof head;
    HFILE f;
    BOOL ok;
    int i, k, cut = 0;
    char oem[144];
    if (!nmacros) {
        if (say(hmain, S_EMPTY, NULL, MB_OKCANCEL | MB_ICONEXCLAMATION) != IDOK)
            return FALSE;
        OpenFile(name, &of, OF_DELETE);
        filename[0] = 0;
        dirty = FALSE;
        set_title();
        return TRUE;
    }
    lstrcpy(dir, name);
    for (i = 0; dir[i]; i++)
        if (dir[i] == '\\' || dir[i] == ':')
            cut = i + 1;
    lstrcpy(dir + cut, "~RECTMP.$$$");
    lstrcpy(tmp, dir);
    f = _lcreat(tmp, 0);
    ok = f != HFILE_ERROR;
    if (ok) {
        head.magic = MAGIC_FILE; head.version = REC_VERSION; head.n = nmacros;
        for (i = 0; i < nmacros; i++) {
            at += 2 + macros[i].cb;
            if (macros[i].cbtext) at += 2 + macros[i].cbtext;
        }
        head.dir = at;
        ok = put(f, &head, sizeof head);
        for (i = 0; ok && i < nmacros; i++)
            ok = putblock(f, MAGIC_CODE, macros[i].code, macros[i].cb) &&
                (!macros[i].cbtext || putblock(f, MAGIC_TEXT, macros[i].text, macros[i].cbtext));
        ok = ok && put(f, &magic, 2);
        at = sizeof head;
        for (i = 0; ok && i < nmacros; i++) {
            MACRO FAR *m = &macros[i];
            for (k = 0; k < sizeof d; k++)
                ((char *)&d)[k] = 0;
            d.key = m->key; d.flags = m->flags; d.cbcode = m->cb; d.cx = m->cx; d.cy = m->cy;
            d.code = at;
            at += 2 + m->cb;
            if (m->cbtext) {
                d.cbtext = m->cbtext;
                d.text = at;
                at += 2 + m->cbtext;
            }
            lstrcpy(d.name, m->name);
            ok = put(f, &d, sizeof d);
        }
        if (_lclose(f))
            ok = FALSE;
    }
    if (ok) {
        AnsiToOem(name, oem);
        AnsiToOem(tmp, dir);
        OpenFile(name, &of, OF_DELETE);
        ok = !dos_rename(dir, oem);
    } else if (f != HFILE_ERROR)
        OpenFile(tmp, &of, OF_DELETE);
    if (!ok) {
        say(hmain, S_NOWRITE, name, MB_OK);
        return FALSE;
    }
    if (OpenFile(name, &of, OF_EXIST) != HFILE_ERROR)
        OemToAnsi((LPCSTR)of.szPathName, filename);
    dirty = FALSE;
    set_title();
    return TRUE;
}

BOOL ask_name(int kind, LPSTR name)
{
    static const char *const title[] = { "Open", "Save As", "Merge" };
    OPENFILENAME o;
    char filter[80];
    int i;
    LoadString(hinst, S_FILTER, filter, sizeof filter);
    for (i = 0; filter[i]; i++)
        if (filter[i] == '|')
            filter[i] = 0;
    for (i = 0; i < sizeof o; i++)
        ((char *)&o)[i] = 0;
    o.lStructSize = sizeof o;
    o.hwndOwner = hmain;
    o.lpstrFilter = filter;
    o.nFilterIndex = 1;
    lstrcpy(name, "*.rec");
    o.lpstrFile = name;
    o.nMaxFile = 144;
    o.lpstrTitle = title[kind];
    o.lpstrDefExt = "REC";
    o.Flags = OFN_HIDEREADONLY | OFN_PATHMUSTEXIST | (kind == 1 ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return kind == 1 ? GetSaveFileName(&o) : GetOpenFileName(&o);
}
