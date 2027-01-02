/**
 * @file o2_mk.h
 * @brief For the tests of OLE2.DLL's monikers: a log, monikers made from a
 *        short text, and any moniker told as such a text.
 */
#include <windows.h>
#include <compobj.h>
#include <storage.h>
#include <ole2.h>
#include <string.h>
#include <stdarg.h>

static char log_buf[8192];
static int log_n;
static const char FAR *log_name;

/** @brief Appends what has been logged to the log file, so that a crash behind this loses nothing. */
static void flush(void)
{
    HFILE f = _lopen(log_name, OF_READWRITE);
    if (f == HFILE_ERROR)
        f = _lcreat(log_name, 0);
    _llseek(f, 0, 2);
    _lwrite(f, log_buf, log_n);
    _lclose(f);
    log_n = 0;
}

/**
 * @brief Logs formatted text.
 * @param fmt as wvsprintf's, with far pointers; 400 characters at most
 */
static void out(LPCSTR fmt, ...)
{
    if (log_n > (int)sizeof log_buf - 600)
        flush();
    log_n += wvsprintf(log_buf + log_n, fmt, (LPCSTR)(&fmt + 1));
}

static const GUID I_unk = {0, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static const GUID I_moniker = {0xF, 0, 0, {0xC0,0,0,0,0,0,0,0x46}};
static IUnknown FAR *ptr_obj;           /* what pointer monikers are of */
static LPMALLOC task_mem;
static LPBC tell_bc;                    /* GetDisplayName wants one */

/**
 * @brief Makes a moniker from a text.
 * @param s parts with | between them, put together from left to right: Fpath,
 *          Iitem (behind !), An (n times ..), P (ptr_obj), or - for none
 * @return the moniker, or NULL
 */
static LPMONIKER make(LPCSTR s)
{
    LPMONIKER all = NULL, m, c;
    char t[160];
    int i;
    while (*s) {
        char kind = *s++;
        for (i = 0; *s && *s != '|'; )
            t[i++] = *s++;
        t[i] = 0;
        if (*s) s++;
        m = NULL;
        if (kind == 'F') CreateFileMoniker(t, &m);
        if (kind == 'I') CreateItemMoniker("!", t, &m);
        if (kind == 'P') CreatePointerMoniker(ptr_obj, &m);
        if (kind == 'A') {
            CreateAntiMoniker(&m);
            for (i = t[0] - '0'; m && i > 1; i--) {
                LPMONIKER a, b = NULL;
                CreateAntiMoniker(&a);
                m->lpVtbl->ComposeWith(m, a, FALSE, &b);
                a->lpVtbl->Release(a);
                m->lpVtbl->Release(m);
                m = b;
            }
        }
        if (!m) return all;
        if (!all) { all = m; continue; }
        c = NULL;
        CreateGenericComposite(all, m, &c);
        all->lpVtbl->Release(all);
        m->lpVtbl->Release(m);
        all = c;
        if (!all) return NULL;
    }
    return all;
}

/**
 * @brief Tells a moniker as a text like make's.
 * @param m the moniker, or NULL
 * @param t receives the text
 */
static void tell(LPMONIKER m, LPSTR t)
{
    CLSID c;
    LPSTR n = NULL;
    DWORD h = 0;
    if (!m) { lstrcpy(t, "-"); return; }
    m->lpVtbl->GetClassID(m, &c);
    if (c.Data1 == 0x309) {
        LPENUMMONIKER e = NULL;
        LPMONIKER k;
        *t++ = '[';
        *t = 0;
        m->lpVtbl->Enum(m, TRUE, &e);
        while (e && e->lpVtbl->Next(e, 1, &k, NULL) == NOERROR) {
            tell(k, t);
            t += lstrlen(t);
            *t++ = '|';
            k->lpVtbl->Release(k);
        }
        if (e) e->lpVtbl->Release(e);
        if (t[-1] == '|') t--;
        *t++ = ']';
        *t = 0;
        return;
    }
    if (c.Data1 == 0x305) { m->lpVtbl->Hash(m, &h); wsprintf(t, "A%d", LOWORD(h)); return; }
    if (c.Data1 == 0x306) { lstrcpy(t, "P"); return; }
    if (!tell_bc) CreateBindCtx(0, &tell_bc);
    m->lpVtbl->GetDisplayName(m, tell_bc, NULL, &n);
    wsprintf(t, "%c%s", c.Data1 == 0x303 ? 'F' : 'I', n ? n : (LPSTR)"?");
    if (n) task_mem->lpVtbl->Free(task_mem, n);
}

/** @brief Logs a code and a moniker, which is released. */
static void result(HRESULT hr, LPMONIKER m)
{
    static char t[400];
    tell(m, t);
    out("%lx %s", GetScode(hr), (LPSTR)t);
    if (m) m->lpVtbl->Release(m);
}
