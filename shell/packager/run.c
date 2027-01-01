/**
 * @file run.c
 * @brief w16 Object Packager: the content put to use (Activate Contents, a
 *        double click).
 *
 * A command or a linked file is run as it is. A file in the package is
 * written to the temporary directory under its own extension. If that
 * extension's class has an OLE server the server is asked for the verb (so
 * that a packaged sound plays), else the file's program is started. When
 * the program is done with it, the file is read back into the package and
 * deleted. 3.1 is told of the program's end by TOOLHELP; here a timer
 * looks. 3.1 let go of the bytes meanwhile; here they stay until the file
 * has been read.
 */
#include "packager.h"
#include <toolhelp.h>

static void failed(UINT code)
{
    say(code == 31 ? IDS_NOASSOC : IDS_COMMANDBAD, NULL, MB_OK | MB_ICONEXCLAMATION);
}

static HINSTANCE start(LPCSTR file, LPCSTR args)
{
    HCURSOR was = SetCursor(LoadCursor(NULL, IDC_WAIT));
    HINSTANCE h = ShellExecute(NULL, NULL, file, args, NULL, SW_SHOWNORMAL);
    SetCursor(was);
    return h;
}

/** @brief The task of an instance, or of the window that is active now (a
 *  program that was running already took the file by DDE). */
static HTASK task_of(HINSTANCE h)
{
    TASKENTRY e;
    HWND w;
    BOOL ok;
    e.dwSize = sizeof e;
    for (ok = TaskFirst(&e); ok; ok = TaskNext(&e))
        if (e.hInst == h)
            return e.hTask;
    w = GetActiveWindow();
    return w && GetWindowTask(w) != GetCurrentTask() ? GetWindowTask(w) : 0;
}

static void remove_file(LPSTR path)
{
    OFSTRUCT of;
    OpenFile(path, &of, OF_DELETE);
}

/** @brief A name in the temporary directory with the extension of path. */
static BOOL temp_name(LPCSTR path, LPSTR out)
{
    char oem[144];
    LPCSTR ext = NULL, p;
    LPSTR dot = NULL, q;
    for (p = basename(path); *p; p = AnsiNext(p))
        if (*p == '.')
            ext = p;
    if (!GetTempFileName(0, "PKG", 0, oem))
        return FALSE;
    OemToAnsi(oem, oem);
    remove_file(oem);
    for (q = oem; *q; q++)
        if (*q == '.')
            dot = q;
    if (!dot || lstrlen(oem) > 120)
        return FALSE;
    lstrcpyn(dot, ext ? ext : ".", 5);
    lstrcpy(out, oem);
    return TRUE;
}

/** @brief The class of a file's extension when it has an OLE server. */
static BOOL server_class(LPCSTR path, LPSTR cls)
{
    char key[110], exe[128];
    LONG n = 64;
    LPCSTR p, ext = NULL;
    for (p = path; *p; p = AnsiNext(p))
        if (*p == '.')
            ext = p;
        else if (*p == '\\')
            ext = NULL;
    if (!ext || RegQueryValue(HKEY_CLASSES_ROOT, ext, cls, &n) != ERROR_SUCCESS || !*cls)
        return FALSE;
    wsprintf(key, "%s\\protocol\\StdFileEditing\\server", cls);
    n = sizeof exe;
    return RegQueryValue(HKEY_CLASSES_ROOT, key, exe, &n) == ERROR_SUCCESS && exe[0];
}

BOOL CALLBACK _export FirstVisible(HWND w, LPARAM lp)
{
    if (!IsWindowVisible(w))
        return TRUE;
    *(HWND FAR *)lp = w;
    return FALSE;
}

/** @brief The program that has the file already comes to the front. */
static void to_front(THING *t)
{
    HWND w = 0;
    FARPROC f;
    if (t->player) {
        OleActivate(t->player, OLEVERB_PRIMARY, TRUE, TRUE, frame, NULL);
        return;
    }
    f = MakeProcInstance((FARPROC)FirstVisible, inst);
    EnumTaskWindows(t->task, (WNDENUMPROC)f, (LPARAM)(HWND FAR *)&w);
    FreeProcInstance(f);
    if (!w)
        return;
    if (IsIconic(w))
        ShowWindow(w, SW_RESTORE);
    BringWindowToTop(w);
}

/** @brief The file's server asked to play or show it. */
static BOOL play(THING *t, LPCSTR cls, int verb)
{
    OLESTATUS st;
    LPOLEOBJECT o = ole_link_file(t->temp, cls);
    if (!o)
        return FALSE;
    st = ole_wait(o, OleActivate(o, verb, TRUE, TRUE, frame, NULL));
    if (st != OLE_OK) {
        ole_release(o);
        return FALSE;
    }
    t->player = o;
    return TRUE;
}

static void run_file(THING *t, int verb)
{
    char cls[64], name[128];
    HINSTANCE h;
    if (t->task || t->player) {
        to_front(t);
        return;
    }
    if (!temp_name(t->text, name) || !write_file(name, t->data, t->size, TRUE)) {
        say(IDS_SAVEFILE, NULL, MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    lstrcpy(t->temp, name);
    if (!server_class(name, cls) || !play(t, cls, verb)) {
        h = start(name, NULL);
        if ((UINT)h <= 32) {
            remove_file(name);
            t->temp[0] = 0;
            failed((UINT)h);
            return;
        }
        t->task = task_of(h);
    }
    SetTimer(frame, TIMER_RUN, 300, NULL);
}

static void run_command(THING *t)
{
    static char file[TEXTMAX];
    LPSTR p;
    HINSTANCE h;
    lstrcpy(file, t->text);
    for (p = file; *p && *p != ' '; p = AnsiNext(p))
        ;
    if (*p)
        *p++ = 0;
    h = start(file, p);
    if ((UINT)h <= 32)
        failed((UINT)h);
}

/** @brief The content put to use. @param verb its server's, for an object */
void run_content(int verb)
{
    THING *t = &panes[CONTENT].now;
    BOOL hidden = !IsWindowVisible(frame);
    switch (t->kind) {
    case OLEOBJ:
        ole_act(t, verb, CONTENT);
        if (hidden && OleQueryOpen(t->ole) != OLE_OK)
            PostMessage(frame, WM_CLOSE, 0, 0);
        return;
    case EMBFILE:
        run_file(t, verb);
        if (hidden && !t->temp[0])
            PostMessage(frame, WM_CLOSE, 0, 0);
        return;
    case LINKFILE:
    case CMDLINE:
        run_command(t);
        if (hidden)
            PostMessage(frame, WM_CLOSE, 0, 0);
        return;
    }
}

/** @brief The file as its program left it, into the package again. */
static void take_back(THING *t)
{
    HGLOBAL h;
    DWORD n;
    LPOLEOBJECT o = t->player;
    if (read_file(t->temp, &h, &n)) {
        if (t->data)
            GlobalFree(t->data);
        t->data = h;
        t->size = n;
        dirty = TRUE;
    }
    remove_file(t->temp);
    t->temp[0] = 0;
    t->task = 0;
    t->player = NULL;
    if (o)
        ole_release(o);
}

static THING *nth(int i)
{
    return i & 1 ? &panes[i >> 1].undo : &panes[i >> 1].now;
}

/** @brief The timer: files whose program has ended are taken back.
 *  @return FALSE when none is out any more */
BOOL poll_running(void)
{
    int i;
    BOOL out = FALSE;
    static BOOL busy;
    if (busy)
        return TRUE;
    busy = TRUE;
    for (i = 0; i < 4; i++) {
        THING *t = nth(i);
        if (!t->temp[0])
            continue;
        if (t->player ? OleQueryReleaseStatus(t->player) == OLE_BUSY || OleQueryOpen(t->player) == OLE_OK
                      : t->task && IsTask(t->task)) {
            out = TRUE;
            continue;
        }
        take_back(t);
        if (t == &panes[CONTENT].now && !IsWindowVisible(frame))
            PostMessage(frame, WM_CLOSE, 0, 0);
    }
    busy = FALSE;
    return out;
}

/** @brief A file given up while its program may still have it. */
void end_running(THING *t)
{
    LPOLEOBJECT o = t->player;
    t->player = NULL;
    t->task = 0;
    if (t->temp[0]) {
        remove_file(t->temp);
        t->temp[0] = 0;
    }
    if (o)
        ole_release(o);
}
