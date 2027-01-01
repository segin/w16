/**
 * @file thing.c
 * @brief w16 Object Packager: what a pane holds, its one step of undo, and
 *        the files a package is made from.
 */
#include "packager.h"

/** @brief Lets go of what t has; it is nothing then. */
void thing_free(THING *t)
{
    LPOLEOBJECT o = t->ole;
    end_running(t);
    if (t->data)
        GlobalFree(t->data);
    if (t->icon)
        DestroyIcon(t->icon);
    _fmemset(t, 0, sizeof *t);
    if (o)
        ole_release(o);                 /* (may yield: t is empty already) */
}

static void changed(int which)
{
    PANE *p = &panes[which];
    dirty = TRUE;
    p->sx = p->sy = 0;
    if (which == CONTENT && p->now.kind != OLEOBJ)
        aspicture = FALSE;
    update_all();
}

/** @brief The pane gets *t (which is empty then); what it had is its undo. */
void set_thing(int which, THING *t)
{
    PANE *p = &panes[which];
    static THING old;
    old = p->undo;
    p->undo = p->now;
    p->now = *t;
    _fmemset(t, 0, sizeof *t);
    thing_free(&old);
    changed(which);
}

/** @brief Edit, Delete: what the pane has goes to its undo. */
void drop_thing(int which)
{
    static THING none;
    set_thing(which, &none);
}

/** @brief Edit, Undo: what the pane has and its undo change places; after
 *  an undone Delete there is nothing to undo. */
void undo_thing(int which)
{
    PANE *p = &panes[which];
    static THING t;
    t = p->now;
    p->now = p->undo;
    p->undo = t;
    changed(which);
}

/** @brief File, New. */
void new_package(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        thing_free(&panes[i].now);
        thing_free(&panes[i].undo);
        changed(i);
    }
    dirty = FALSE;
}

LPCSTR basename(LPCSTR path)
{
    LPCSTR p, b = path;
    for (p = path; *p; p = AnsiNext(p))
        if (*p == '\\' || *p == '/' || *p == ':')
            b = p + 1;
    return b;
}

/**
 * @brief An icon made: the file's own, or its program's, or ours.
 * @param t     gets it
 * @param path  the file
 * @param index which of its icons
 * @param label the text under it
 */
BOOL icon_of(THING *t, LPCSTR path, WORD index, LPCSTR label)
{
    static char file[TEXTMAX];
    _fmemset(t, 0, sizeof *t);
    lstrcpyn(file, path, sizeof file);
    t->index = index;
    t->icon = ExtractAssociatedIcon(inst, file, &t->index);
    if (!t->icon) {
        GetModuleFileName(inst, file, sizeof file);
        t->index = 0;
        t->icon = ExtractIcon(inst, file, 0);
    }
    t->kind = ICONPIC;
    lstrcpy(t->text, file);
    lstrcpyn(t->label, label, sizeof t->label);
    return TRUE;
}

/** @brief The appearance, while there is none, is the file's icon and name. */
void icon_if_none(LPCSTR path)
{
    static THING t;
    if (panes[APPEAR].now.kind)
        return;
    icon_of(&t, path, 0, basename(path));
    set_thing(APPEAR, &t);
    thing_free(&panes[APPEAR].undo);
}

/** @brief A file's bytes; an empty file gives no block and size 0. */
BOOL read_file(LPCSTR path, HGLOBAL *data, DWORD *size)
{
    HFILE f = _lopen(path, OF_READ | OF_SHARE_DENY_WRITE);
    LONG n;
    BOOL ok = TRUE;
    *data = 0;
    *size = 0;
    if (f == HFILE_ERROR)
        return FALSE;
    n = _llseek(f, 0, 2);
    _llseek(f, 0, 0);
    if (n > 0) {
        *data = GlobalAlloc(GMEM_MOVEABLE, n);
        ok = *data && _hread(f, GlobalLock(*data), n) == n;
        if (*data)
            GlobalUnlock(*data);
    }
    _lclose(f);
    if (!ok || n < 0) {
        if (*data)
            GlobalFree(*data);
        *data = 0;
        return FALSE;
    }
    *size = n;
    return TRUE;
}

/** @brief Bytes written to a file, made anew. @param ansi the name is in
 *  the ANSI set (always, here: KERNEL's functions take it) */
BOOL write_file(LPCSTR path, HGLOBAL data, DWORD size, BOOL ansi)
{
    HFILE f = _lcreat(path, 0);
    BOOL ok = TRUE;
    (void)ansi;
    if (f == HFILE_ERROR)
        return FALSE;
    if (size) {
        ok = _hwrite(f, GlobalLock(data), size) == (LONG)size;
        GlobalUnlock(data);
    }
    return _lclose(f) == 0 && ok;
}

/**
 * @brief A file made the content, and its icon the appearance when there
 *        is none.
 * @param path its name
 * @param link only its name is kept
 */
BOOL take_file(LPCSTR path, BOOL link)
{
    static THING t;
    OFSTRUCT of;
    HCURSOR was = SetCursor(LoadCursor(NULL, IDC_WAIT));
    BOOL ok = TRUE;
    _fmemset(&t, 0, sizeof t);
    lstrcpyn(t.text, path, sizeof t.text);
    /* (the whole name: the package is opened from elsewhere) */
    if (OpenFile(path, &of, OF_EXIST) != HFILE_ERROR) {
        OemToAnsi(of.szPathName, t.text);
        if (!link)
            ok = read_file(t.text, &t.data, &t.size);
    } else
        ok = link;
    SetCursor(was);
    if (!ok)
        return FALSE;
    t.kind = link ? LINKFILE : EMBFILE;
    set_thing(CONTENT, &t);
    icon_if_none(panes[CONTENT].now.text);
    return TRUE;
}
