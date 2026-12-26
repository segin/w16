/*
 * loader.c - PE32 image loader, module table, import/export resolution and
 * PE resource lookup for w16's W32SKRNL.DLL (win32s/w32skrnl/).
 *
 * Image loading follows the protocol observed with W32S.386 (ARCHITECTURE.md
 * 12.20, win386/vxd/w32s.c):
 *   1. Reserve SizeOfImage with W32S 06h, commit headers, read headers from file.
 *   2. Register the image with W32S 04h (ESI = image record [1] PE header,
 *      [3] DOS path, [5] Win32 base, [7] relocation delta).
 *   3. Load each non-discardable section with W32S 02h (the device commits
 *      PAGE_READWRITE, reads raw bytes from the file, and applies base
 *      relocations using the delta from 04h).
 *   4. Resolve PE imports (IAT writes while sections are still writable).
 *   5. Protect sections to their PE characteristics with W32S 08h (observed:
 *      4 then 2 for read-only sections).
 *   6. On unload: DllMain(DLL_PROCESS_DETACH) for each process, W32S 05h, then W32S 07h
 *      MEM_RELEASE.
 *
 * Loaded modules live in a linked list on the internal system heap (no fixed
 * limit: zero-one-infinity).
 */
#include "w32skrnl.h"

static struct w32_module *mod_head;
static struct w32_module *krnl_mod;
static u32 next_img_num = 1u;

/* ---- path and module lookup helpers ---- */

static char *path_basename(char *p)
{
    char *s = p;
    char *r = p;
    if (!p)
        return NULL;
    for (; *s; s++)
        if (*s == '\\' || *s == '/' || *s == ':')
            r = s + 1;
    return r;
}

static int path_has_dir(const char *s)
{
    for (; *s; s++)
        if (*s == '\\' || *s == '/' || *s == ':')
            return 1;
    return 0;
}

static int name_has_dot(const char *s)
{
    int dot = 0;
    for (; *s; s++) {
        if (*s == '.')
            dot = 1;
        else if (*s == '\\' || *s == '/' || *s == ':')
            dot = 0;
    }
    return dot;
}

/* Match a module name with or without a ".DLL" / ".EXE" suffix. */
static int mod_name_matches(const struct w32_module *m, const char *query)
{
    u32 qlen;
    if (!m || !query || !query[0])
        return 0;
    if (m->path && k_stricmp(m->path, query) == 0)
        return 1;
    if (!m->name)
        return 0;
    if (k_stricmp(m->name, query) == 0)
        return 1;
    /* "FOO" matches "FOO.DLL" */
    qlen = k_strlen(query);
    if (!name_has_dot(query) && k_strnicmp(m->name, query, qlen) == 0 &&
        k_stricmp(m->name + qlen, ".DLL") == 0)
        return 1;
    return 0;
}

static struct w32_module *find_mod_by_name(const char *name)
{
    struct w32_module *m;
    for (m = mod_head; m; m = m->next)
        if (mod_name_matches(m, name))
            return m;
    /* KERNEL32 is in here, and NTDLL's name leads to it too (Win32s keeps
     * both in one DLL). */
    if (krnl_mod &&
        (k_stricmp(name, "KERNEL32") == 0 || k_stricmp(name, "KERNEL32.DLL") == 0 ||
         k_stricmp(name, "NTDLL") == 0 || k_stricmp(name, "NTDLL.DLL") == 0))
        return krnl_mod;
    return NULL;
}

static struct w32_module *find_mod_by_base(u32 base)
{
    struct w32_module *m;
    for (m = mod_head; m; m = m->next)
        if (m->base == base)
            return m;
    return NULL;
}

static int join_path(char *out, u32 cap, const char *dir, const char *name, const char *ext)
{
    u32 n = 0;
    u32 i;
    if (dir && dir[0]) {
        for (i = 0; dir[i]; i++) {
            if (n + 1u >= cap)
                return 0;
            out[n++] = dir[i];
        }
        if (n && out[n - 1u] != '\\' && out[n - 1u] != '/' && out[n - 1u] != ':') {
            if (n + 1u >= cap)
                return 0;
            out[n++] = '\\';
        }
    }
    for (i = 0; name[i]; i++) {
        if (n + 1u >= cap)
            return 0;
        out[n++] = name[i];
    }
    if (ext) {
        for (i = 0; ext[i]; i++) {
            if (n + 1u >= cap)
                return 0;
            out[n++] = ext[i];
        }
    }
    out[n] = 0;
    return 1;
}

static int file_exists_open(const char *path, u32 *out_dos_h)
{
    u32 err = 0;
    u32 h;
    if (!w32s_boot.win16 || !w32s_boot.win16->file_open)
        return 0;
    h = w32s_boot.win16->file_open(path, 0u, &err);
    if (h == INVALID_HANDLE_VAL)
        return 0;
    *out_dos_h = h;
    return 1;
}

/* the program being loaded (its path), while its imports are resolved */
static const char *loading_exe;

/* DIR\NAME opened, for open_dll_search */
static int open_in(const char *dir, const char *name, const char *ext, char *found, u32 cap, u32 *out_dos_h)
{
    return join_path(found, cap, dir, name, ext) && file_exists_open(found, out_dos_h);
}

/**
 * @brief Finds and opens a DLL's file as Win32s 1.30c looks for it:
 *        SYSTEM\WIN32S first, then the program's directory, the current
 *        one, SYSTEM, the Windows directory and those of the PATH.
 * @param name the DLL's name, .DLL added without a dot; with a directory
 *        only that file
 * @param found the file's path
 * @param cap its room
 * @param out_dos_h the open DOS handle
 * @return 1, or 0 without the file
 */
static int open_dll_search(const char *name, char *found, u32 cap, u32 *out_dos_h)
{
    const char *ext = name_has_dot(name) ? NULL : ".DLL";
    char dir[260], sys[260], w32dir[260];
    const char *e;

    if (path_has_dir(name))
        return open_in(NULL, name, ext, found, cap, out_dos_h);

    sys[0] = 0;
    if (!w32s_boot.win16 || !w32s_boot.win16->get_sys_dir ||
        !w32s_boot.win16->get_sys_dir(sys, sizeof sys))
        sys[0] = 0;
    if (sys[0] && join_path(w32dir, sizeof w32dir, sys, "WIN32S", NULL) &&
        open_in(w32dir, name, ext, found, cap, out_dos_h))
        return 1;

    if (loading_exe ||
        (w32s_cur_proc && w32s_cur_proc->exe_mod && w32s_cur_proc->exe_mod->path)) {
        const char *ep = loading_exe ? loading_exe : w32s_cur_proc->exe_mod->path;
        u32 i, cut = 0;
        for (i = 0; ep[i] && i + 1u < sizeof dir; i++) {
            dir[i] = ep[i];
            if (ep[i] == '\\' || ep[i] == '/')
                cut = i;
        }
        if (cut == 2u && dir[1] == ':')
            cut = 3u;
        dir[cut] = 0;
        if (dir[0] && open_in(dir, name, ext, found, cap, out_dos_h))
            return 1;
    }
    if (open_in(NULL, name, ext, found, cap, out_dos_h))
        return 1;
    if (sys[0] && open_in(sys, name, ext, found, cap, out_dos_h))
        return 1;
    if (w32s_boot.win16 && w32s_boot.win16->get_win_dir &&
        w32s_boot.win16->get_win_dir(dir, sizeof dir) > 0 &&
        open_in(dir, name, ext, found, cap, out_dos_h))
        return 1;

    /* the PATH, in the process's environment */
    for (e = w32s_cur_proc ? w32s_cur_proc->env_block : NULL; e && *e; e += k_strlen(e) + 1u) {
        u32 n;
        if (k_strnicmp(e, "PATH=", 5u) != 0)
            continue;
        for (e += 5; *e; e += *e == ';') {
            for (n = 0; *e && *e != ';'; e++)
                if (n + 1u < sizeof dir)
                    dir[n++] = *e;
            dir[n] = 0;
            if (n && open_in(dir, name, ext, found, cap, out_dos_h))
                return 1;
        }
        break;
    }
    return 0;
}

static int dos_read_exact(u32 dos_h, void *buf, u32 len)
{
    u8 *p = (u8 *)buf;
    while (len) {
        u32 chunk = len > 0x8000u ? 0x8000u : len;
        u32 err = 0;
        u32 got = w32s_boot.win16->file_read(dos_h, p, chunk, &err);
        if (err || got != chunk)
            return 0;
        p += got;
        len -= got;
    }
    return 1;
}

static u32 pe_sec_to_protect(u32 ch)
{
    int x = (ch & PE_SCN_MEM_EXECUTE) != 0;
    int r = (ch & PE_SCN_MEM_READ) != 0;
    int w = (ch & PE_SCN_MEM_WRITE) != 0;

    if (x) {
        if (w) return PAGE_EXECUTE_READWRITE;
        if (r) return PAGE_EXECUTE_READ;
        return PAGE_EXECUTE;
    }
    if (w) return PAGE_READWRITE;
    if (r) return PAGE_READONLY;
    return PAGE_NOACCESS;
}

/* ---- Module list initialization ---- */

void loader_init(u32 krnl_base)
{
    struct w32_module *m;

    if (krnl_mod)
        return;
    m = (struct w32_module *)sys_zalloc(sizeof *m);
    if (!m)
        return;
    m->base = krnl_base;
    if (krnl_base) {
        const struct pe_dos_hdr *dos = (const struct pe_dos_hdr *)krnl_base;
        if (dos->e_magic == 0x5A4Du) {
            const struct pe_nt_hdrs *nt = (const struct pe_nt_hdrs *)(krnl_base + dos->e_lfanew);
            if (nt->Signature == 0x00004550u)
                m->size = nt->OptionalHeader.SizeOfImage;
        }
    }
    m->is_dll = 1u;
    m->path = sys_strdup("W32SKRNL.DLL");
    m->name = path_basename(m->path);
    m->next = mod_head;
    mod_head = m;
    krnl_mod = m;
}

/* ---- Import resolution ---- */

#ifdef W32SKRNL_APITRACE
/* the API trace: a stub for each of the program's imports */
u32 *w32s_api_targets;
static const char **api_names;
static u32 api_n, api_cap;
void __cdecl w32s_api_trace_common(void);

/* the last calls, kept in a ring and shown at an exception
   (w32s_api_dump): logging each one made long runs too slow */
#define API_RING 2048
static struct { u32 idx, val, ret, pid; } api_ring[API_RING];
static u32 api_rpos;

static void api_put(u32 idx, u32 val, u32 ret)
{
    u32 k = api_rpos++ % API_RING;
    api_ring[k].idx = idx;
    api_ring[k].val = val;
    api_ring[k].ret = ret;
    api_ring[k].pid = w32s_cur_proc ? w32s_cur_proc->pid : 0;
}

/* each process's shadow stack of the calls under way: the callers'
   return addresses and the imports' indexes */
#define API_SHADOW 128
struct api_shadow { u32 pid, sp, ret[API_SHADOW], idx[API_SHADOW]; };
static struct api_shadow api_sh[8];

static struct api_shadow *api_shadow_of(void)
{
    u32 pid = w32s_cur_proc ? w32s_cur_proc->pid : 0, i, freei = 8;
    for (i = 0; i < 8; i++) {
        if (api_sh[i].pid == pid)
            return &api_sh[i];
        if (!api_sh[i].pid && freei == 8)
            freei = i;
    }
    i = freei < 8 ? freei : pid % 8;
    api_sh[i].pid = pid;
    api_sh[i].sp = 0;
    return &api_sh[i];
}

void __cdecl w32s_api_enter(u32 idx, u32 ret)
{
    struct api_shadow *s = api_shadow_of();
    api_put(idx, ret, 0);
    s->ret[s->sp % API_SHADOW] = ret;
    s->idx[s->sp % API_SHADOW] = idx;
    s->sp++;
}

u32 __cdecl w32s_api_leave(u32 r)
{
    struct api_shadow *s = api_shadow_of();
    s->sp--;
    api_put(s->idx[s->sp % API_SHADOW], r, 1);
    return s->ret[s->sp % API_SHADOW];
}

/** @brief The last calls (API: called from, RET: the result), oldest
 *  first, to the debug output. */
void w32s_api_dump(void)
{
    u32 i, n = api_rpos < API_RING ? api_rpos : API_RING;
    for (i = 0; i < n; i++) {
        u32 k = (api_rpos - n + i) % API_RING, j, v = api_ring[k].val;
        char b[24];
        for (j = 0; j < 8; j++)
            b[j] = "0123456789ABCDEF"[(v >> (28 - 4 * j)) & 15];
        b[8] = ' ';
        b[9] = (char)('0' + api_ring[k].pid % 10);
        b[10] = ' ';
        b[11] = 0;
        OutputDebugStringA(api_ring[k].ret ? "RET " : "API ");
        OutputDebugStringA(b);
        OutputDebugStringA(api_ring[k].idx < api_n ? api_names[api_ring[k].idx] : "?");
        OutputDebugStringA("\r\n");
    }
}

static u32 api_trace_stub(u32 fn, const char *name)
{
    u8 *st;
    if (api_n == api_cap) {
        u32 *t = (u32 *)HeapAlloc(GetProcessHeap(), 0, (api_cap + 256) * 4);
        const char **n = (const char **)HeapAlloc(GetProcessHeap(), 0, (api_cap + 256) * 4);
        u32 i;
        if (!t || !n)
            return fn;
        for (i = 0; i < api_n; i++) {
            t[i] = w32s_api_targets[i];
            n[i] = api_names[i];
        }
        w32s_api_targets = t;
        api_names = n;
        api_cap += 256;
    }
    st = (u8 *)HeapAlloc(GetProcessHeap(), 0, 10);
    if (!st)
        return fn;
    w32s_api_targets[api_n] = fn;
    api_names[api_n] = name;
    st[0] = 0x68;                       /* push index */
    *(u32 *)(st + 1) = api_n;
    st[5] = 0xE9;                       /* jmp _w32s_api_trace_common */
    *(u32 *)(st + 6) = (u32)w32s_api_trace_common - (u32)(st + 10);
    api_n++;
    return (u32)st;
}
#endif

/* the last load_pe's DLL file was not found (not: something it needs) */
static int dll_file_missing;

/**
 * @brief KERNEL's "File Error" box for a DLL not found, as Win32s
 *        shows it: SysErrorBox, "Cannot find NAME" (the name in
 *        capitals), one Close button in the middle. Observed under Windows
 *        3.1 with Win32s 1.30c: Photoshop 4.0.1 without MSVCRT20.DLL ("Cannot
 *        find MSVCRT20.DLL"); w16's Win32s failed the load without a word.
 * @param name the DLL's name
 */
static void file_error_box(const char *name)
{
    static const char pre[] = "Cannot find ";
    char t[80];
    u32 n = 0, i, f, t16, c16;
    u16 w[7];
    for (i = 0; pre[i]; i++)
        t[n++] = pre[i];
    for (i = 0; name[i] && n < sizeof t - 1; i++)    /* (in capitals, as Win32s's) */
        t[n++] = name[i] >= 'a' && name[i] <= 'z' ? (char)(name[i] - 32) : name[i];
    t[n] = 0;
    f = W32S_GetProc16("USER", "SYSERRORBOX");
    if (!f)
        return;
    t16 = W32S_Ptr16(t, n + 1);
    c16 = W32S_Ptr16("File Error", 11);
    w[0] = (u16)(t16 >> 16); w[1] = (u16)t16;
    w[2] = (u16)(c16 >> 16); w[3] = (u16)c16;
    w[4] = 0;
    w[5] = 8;                           /* SEB_CLOSE, in the middle (centred, as Win32s's) */
    w[6] = 0;
    W32S_Call16(f, 7, w);
    W32S_FreePtr16(t16);
    W32S_FreePtr16(c16);
}

/* ---- What each process uses ----
 * A module is in memory once for all processes, its data too (Win32s has
 * no copies), but each process is told of on its own: its DLLs' DllMain
 * is called for it, a DLL's own imports first, as it starts to use them,
 * and in the opposite order as it stops or ends. A module goes when no
 * process uses it. (Before, a DLL was told once, of the first process
 * only, never of an end, and stayed until the last process ended.) */
struct w32_modref {
    struct w32_modref  *next;           /* the latest told first */
    u32                 pid;
    struct w32_module  *m;
    u32                 count;          /* LoadLibrary's, or the program itself: 0 as
                                           another's import only */
    int                 told;           /* DllMain has been called */
};
static struct w32_modref *modrefs;
static int loading;                     /* images being loaded: not used by anyone yet */

static struct w32_modref *modref_of(u32 pid, const struct w32_module *m)
{
    struct w32_modref *x;
    for (x = modrefs; x; x = x->next)
        if (x->pid == pid && x->m == m)
            return x;
    return NULL;
}

/**
 * @brief The modules a module imports from, one by one.
 * @param m the module
 * @param i which, from 0
 * @param got the module, NULL for one that is not there
 * @return 0 past the last
 */
static int import_of(const struct w32_module *m, u32 i, struct w32_module **got)
{
    const struct pe_nt_hdrs *nt = (const struct pe_nt_hdrs *)(m->base + *(const u32 *)(m->base + 0x3Cu));
    const struct pe_import_desc *d;
    u32 rva;
    if (m == krnl_mod || nt->OptionalHeader.NumberOfRvaAndSizes <= PE_DIR_IMPORT)
        return 0;
    rva = nt->OptionalHeader.DataDirectory[PE_DIR_IMPORT].VirtualAddress;
    if (!rva || !nt->OptionalHeader.DataDirectory[PE_DIR_IMPORT].Size)
        return 0;
    d = (const struct pe_import_desc *)(m->base + rva) + i;
    if (!d->Name && !d->FirstThunk)
        return 0;
    *got = d->Name ? find_mod_by_name((const char *)(m->base + d->Name)) : NULL;
    return 1;
}

/* m and all it imports used by process pid, the imports first in line: 0
 * without memory */
static int modref_tree(u32 pid, struct w32_module *m)
{
    struct w32_modref *x, **pp;
    struct w32_module *d;
    u32 i;
    if (m == krnl_mod || modref_of(pid, m))
        return 1;
    x = (struct w32_modref *)sys_zalloc(sizeof *x);
    if (!x)
        return 0;
    x->pid = pid;
    x->m = m;
    x->next = modrefs;
    modrefs = x;
    for (i = 0; import_of(m, i, &d); i++)
        if (d && !modref_tree(pid, d))
            return 0;
    /* (after its imports) */
    for (pp = &modrefs; *pp != x; pp = &(*pp)->next)
        ;
    *pp = x->next;
    x->next = modrefs;
    modrefs = x;
    return 1;
}

static void mark_tree(struct w32_module *m)
{
    struct w32_module *d;
    u32 i;
    if (m->mark)
        return;
    m->mark = 1;
    for (i = 0; import_of(m, i, &d); i++)
        if (d)
            mark_tree(d);
}

static void unload_module_obj(struct w32_module *m);

/* the modules nobody uses any more go */
static void purge_modules(void)
{
    struct w32_module *m, *nxt;
    struct w32_modref *x;
    if (loading)
        return;
    for (m = mod_head; m; m = nxt) {
        nxt = m->next;
        for (x = modrefs; x && x->m != m; x = x->next)
            ;
        if (!x && m != krnl_mod)
            unload_module_obj(m);
    }
}

/* one of pid's modules that it has stopped using is told, and forgotten;
 * all: whether used or not. 0: there is none */
static int drop_one(u32 pid, int all)
{
    struct w32_modref *x, **pp;
    struct w32_module *m;
    for (m = mod_head; m; m = m->next)
        m->mark = 0;
    for (x = modrefs; x && !all; x = x->next)
        if (x->pid == pid && x->count)
            mark_tree(x->m);
    for (pp = &modrefs; (x = *pp) != NULL; pp = &x->next)
        if (x->pid == pid && !x->m->mark)
            break;
    if (!x)
        return 0;
    *pp = x->next;
    if (x->told && x->m->is_dll && x->m->entry)
        w32s_call_dllmain(x->m->entry, x->m->base, DLL_PROCESS_DETACH, 0u);     /* (0 at an end too: W32DL) */
    sys_free(x);
    return 1;
}

/**
 * @brief The current process starts to use a module: DllMain for each DLL
 *        that comes to it with it.
 * @return 1, or 0: a DllMain refused, or no memory (nothing is left used)
 */
static int use_module(struct w32_module *m)
{
    u32 pid = w32s_cur_proc ? w32s_cur_proc->pid : 0u;
    struct w32_modref *x, *y;
    int ok = 1;
    if (m == krnl_mod)
        return 1;
    if (!modref_tree(pid, m)) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        ok = 0;
    }
    x = modref_of(pid, m);
    if (x)
        x->count++;
    while (ok) {
        /* the first in line not told yet (a DllMain may load more) */
        for (x = NULL, y = modrefs; y; y = y->next)
            if (y->pid == pid && !y->told)
                x = y;
        if (!x)
            break;
        x->told = 1;
        if (x->m->is_dll && x->m->entry &&
            !w32s_call_dllmain(x->m->entry, x->m->base, DLL_PROCESS_ATTACH, 0u)) {
#ifdef W32SKRNL_TRACE
            OutputDebugStringA("W32SKRNL DllMain failed: ");
            OutputDebugStringA(x->m->name);
            OutputDebugStringA("\r\n");
#endif
            SetLastError(ERROR_INVALID_FUNCTION);
            x->told = 0;                /* (it refused: no end to tell it of) */
            ok = 0;
        }
    }
    if (!ok) {
        u32 err = GetLastError();
        x = modref_of(pid, m);
        if (x && x->count)
            x->count--;
        while (drop_one(pid, 0))
            ;
        purge_modules();
        SetLastError(err);
    }
    return ok;
}

/**
 * @brief A process ends: its DLLs are told, the latest first. Run as the
 *        process, on its stack.
 */
void loader_detach_process(u32 pid)
{
    while (drop_one(pid, 1))
        ;
}

static u32 load_import(const char *name);

static int resolve_imports(struct w32_module *m, const struct pe_nt_hdrs *nt)
{
    u32 imp_rva, imp_sz;
    const struct pe_import_desc *desc;
#ifdef W32SKRNL_TRACE
    int missing = 0;
#endif

    if (nt->OptionalHeader.NumberOfRvaAndSizes <= PE_DIR_IMPORT)
        return 1;
    imp_rva = nt->OptionalHeader.DataDirectory[PE_DIR_IMPORT].VirtualAddress;
    imp_sz  = nt->OptionalHeader.DataDirectory[PE_DIR_IMPORT].Size;
    if (!imp_rva || !imp_sz)
        return 1;

    desc = (const struct pe_import_desc *)(m->base + imp_rva);
    while (desc->Name || desc->FirstThunk) {
        const char *dll_name;
        u32 hdep;
        const u32 *lookup;
        u32 *iat;

        if (!desc->Name || !desc->FirstThunk) {
            desc++;
            continue;
        }
        dll_name = (const char *)(m->base + desc->Name);
        hdep = load_import(dll_name);
        if (!hdep) {
#ifdef W32SKRNL_TRACE
            OutputDebugStringA("W32SKRNL no DLL ");
            OutputDebugStringA(dll_name);
            OutputDebugStringA("\r\n");
#endif
            SetLastError(ERROR_MOD_NOT_FOUND);
            return 0;
        }
        lookup = (const u32 *)(m->base + (desc->OriginalFirstThunk ? desc->OriginalFirstThunk
                                                                   : desc->FirstThunk));
        iat = (u32 *)(m->base + desc->FirstThunk);
        while (*lookup) {
            u32 entry = *lookup;
            void *fn;
            if (entry & 0x80000000u)
                fn = GetProcAddress(hdep, (const char *)(entry & 0xFFFFu));
            else
                fn = GetProcAddress(hdep, (const char *)(m->base + entry + 2u));
            if (!fn) {
#ifdef W32SKRNL_TRACE
                /* every missing import named, then the load fails */
                OutputDebugStringA("W32SKRNL no import ");
                OutputDebugStringA(dll_name);
                OutputDebugStringA(".");
                if (entry & 0x80000000u) {
                    char b[8];
                    u32 o = entry & 0xFFFFu, i;
                    for (i = 0; i < 4; i++)
                        b[i] = "0123456789ABCDEF"[(o >> (12 - 4 * i)) & 15];
                    b[4] = 0;
                    OutputDebugStringA(b);
                } else {
                    OutputDebugStringA((const char *)(m->base + entry + 2u));
                }
                OutputDebugStringA("\r\n");
                missing = 1;
                lookup++;
                iat++;
                continue;
#else
                SetLastError(ERROR_PROC_NOT_FOUND);
                return 0;
#endif
            }
            *iat = (u32)fn;
#ifdef W32SKRNL_APITRACE
            if (loading_exe)
                *iat = api_trace_stub((u32)fn, (entry & 0x80000000u) ? "(ordinal)"
                                      : (const char *)(m->base + entry + 2u));
#endif
#ifdef W32SKRNL_TRACE
            if (loading_exe) {
                char b[12];
                u32 i, v = (u32)fn;
                for (i = 0; i < 8; i++)
                    b[i] = "0123456789ABCDEF"[(v >> (28 - 4 * i)) & 15];
                b[8] = ' ';
                b[9] = 0;
                OutputDebugStringA("IMP ");
                OutputDebugStringA(b);
                if (!(entry & 0x80000000u))
                    OutputDebugStringA((const char *)(m->base + entry + 2u));
                OutputDebugStringA("\r\n");
            }
#endif
            lookup++;
            iat++;
        }
        desc++;
    }
#ifdef W32SKRNL_TRACE
    if (missing) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return 0;
    }
#endif
    return 1;
}

/* ---- Unloading a module ---- */

static void unload_module_obj(struct w32_module *m)
{
    struct w32_module **pp;
    u32 ok = 0;

    if (!m || m == krnl_mod)
        return;
    /* (16-bit code may still call its procedures: such a call gives 0) */
    if (m->base && m->size) {
        win16_call(W16OP_CBDEAD, 2, m->base, m->base + m->size, 0, 0);
        tls_module_gone(m->base, m->base + m->size);
    }
    if (m->hinst16 && w32s_boot.win16 && w32s_boot.win16->unregister_dll16)
        w32s_boot.win16->unregister_dll16(m->hinst16);
    for (pp = &mod_head; *pp; pp = &(*pp)->next) {
        if (*pp == m) {
            *pp = m->next;
            break;
        }
    }
    if (m->vxd_handle)
        vxd_unload_image(W32_TO_LIN(m->base), m->base, m->img_num);
    if (m->base)
        vxd_virtual_free(W32_TO_LIN(m->base), 0u, MEM_RELEASE, &ok);
    if (m->path)
        sys_free(m->path);
    sys_free(m);
}

/* ---- Loading a PE32 image ---- */

/* the image and those it imports in memory, used by nobody yet */
static struct w32_module *load_image(const char *path, int is_exe)
{
    char full[260];
    u32 dos_h = INVALID_HANDLE_VAL;
    u32 err = 0;
    struct pe_dos_hdr dos;
    struct pe_nt_hdrs nt;
    u32 lin_base = 0;
    u32 w32_base = 0;
    u32 hdr_lin = 0;
    u32 st;
    struct w32_module *m = NULL;
    const struct pe_nt_hdrs *loaded_nt;
    const struct pe_sec_hdr *sec;
    u16 i, nsec;

    if (!path || !path[0]) {
        SetLastError(path ? ERROR_FILE_NOT_FOUND : ERROR_INVALID_PARAMETER);   /* ("": 3.1's) */
        return NULL;
    }
    if (!is_exe) {
        struct w32_module *existing = find_mod_by_name(path);
        if (existing) {
            return existing;
        }
        dll_file_missing = 0;
        if (!open_dll_search(path, full, sizeof full, &dos_h)) {
            dll_file_missing = 1;
            SetLastError(ERROR_MOD_NOT_FOUND);
            return NULL;
        }
    } else {
        if (!join_path(full, sizeof full, NULL, path, NULL) ||
            !file_exists_open(full, &dos_h)) {
            SetLastError(ERROR_FILE_NOT_FOUND);
            return NULL;
        }
    }

    if (!dos_read_exact(dos_h, &dos, sizeof dos) || dos.e_magic != 0x5A4Du) {
        w32s_boot.win16->file_close(dos_h, &err);
        SetLastError(ERROR_BAD_FORMAT);
        return NULL;
    }
    w32s_boot.win16->file_seek(dos_h, (s32)dos.e_lfanew, FILE_BEGIN, &err);
    if (err || !dos_read_exact(dos_h, &nt, sizeof nt) ||
        nt.Signature != 0x00004550u ||
        nt.FileHeader.Machine != 0x014Cu ||
        nt.OptionalHeader.Magic != 0x010Bu ||
        nt.OptionalHeader.SizeOfImage == 0 ||
        nt.OptionalHeader.SizeOfHeaders == 0 ||
        nt.OptionalHeader.SizeOfHeaders > nt.OptionalHeader.SizeOfImage) {
        w32s_boot.win16->file_close(dos_h, &err);
        SetLastError(ERROR_BAD_FORMAT);
        return NULL;
    }

    /* Reserve SizeOfImage: try preferred ImageBase if inside Win32 arena,
     * else let W32S.386 choose an address (06h). */
    if (nt.OptionalHeader.ImageBase >= LIN_TO_W32(w32s_boot.arena_base) &&
        nt.OptionalHeader.ImageBase + nt.OptionalHeader.SizeOfImage > nt.OptionalHeader.ImageBase &&
        nt.OptionalHeader.ImageBase + nt.OptionalHeader.SizeOfImage <= 0xC0000000u) {
        st = vxd_virtual_alloc(W32_TO_LIN(nt.OptionalHeader.ImageBase),
                               nt.OptionalHeader.SizeOfImage,
                               MEM_RESERVE, PAGE_NOACCESS, &lin_base);
        if (st != STATUS_SUCCESS)
            lin_base = 0;
    }
    if (!lin_base) {
        st = vxd_virtual_alloc(0u, nt.OptionalHeader.SizeOfImage,
                               MEM_RESERVE, PAGE_NOACCESS, &lin_base);
        if (st != STATUS_SUCCESS || !lin_base) {
            w32s_boot.win16->file_close(dos_h, &err);
            SetLastError(ntstatus_to_win32(st ? st : STATUS_NO_MEMORY));
            return NULL;
        }
    }
    w32_base = LIN_TO_W32(lin_base);

    /* Commit and read the PE headers into the image base. */
    st = vxd_virtual_alloc(lin_base, nt.OptionalHeader.SizeOfHeaders,
                           MEM_COMMIT, PAGE_READWRITE, &hdr_lin);
    if (st != STATUS_SUCCESS) {
        u32 ok = 0;
        vxd_virtual_free(lin_base, 0u, MEM_RELEASE, &ok);
        w32s_boot.win16->file_close(dos_h, &err);
        SetLastError(ntstatus_to_win32(st));
        return NULL;
    }
    w32s_boot.win16->file_seek(dos_h, 0, FILE_BEGIN, &err);
    if (err || !dos_read_exact(dos_h, (void *)w32_base, nt.OptionalHeader.SizeOfHeaders)) {
        u32 ok = 0;
        vxd_virtual_free(lin_base, 0u, MEM_RELEASE, &ok);
        w32s_boot.win16->file_close(dos_h, &err);
        SetLastError(ERROR_BAD_FORMAT);
        return NULL;
    }
    w32s_boot.win16->file_close(dos_h, &err);
    dos_h = INVALID_HANDLE_VAL;

    m = (struct w32_module *)sys_zalloc(sizeof *m);
    if (!m) {
        u32 ok = 0;
        vxd_virtual_free(lin_base, 0u, MEM_RELEASE, &ok);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    m->base = w32_base;
    m->size = nt.OptionalHeader.SizeOfImage;
    m->entry = nt.OptionalHeader.AddressOfEntryPoint
               ? (w32_base + nt.OptionalHeader.AddressOfEntryPoint) : 0u;
    m->img_num = next_img_num++;
#ifdef W32SKRNL_TRACE
    {
        char b[12];
        u32 i;
        for (i = 0; i < 8; i++)
            b[i] = "0123456789ABCDEF"[(w32_base >> (28 - 4 * i)) & 15];
        b[8] = ' ';
        b[9] = 0;
        OutputDebugStringA("W32SKRNL module ");
        OutputDebugStringA(b);
        OutputDebugStringA(full);
        OutputDebugStringA("\r\n");
    }
#endif
    m->is_dll = !is_exe;
    m->owner_pid = (is_exe && w32s_cur_proc) ? w32s_cur_proc->pid : 0u;
    m->path = sys_strdup(full);
    if (!m->path) {
        u32 ok = 0;
        vxd_virtual_free(lin_base, 0u, MEM_RELEASE, &ok);
        sys_free(m);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    m->name = path_basename(m->path);

    /* Register image with W32S.386 function 04h (12.20, win386/vxd/w32s.c):
     *   rec[1] = Win32 ptr to "PE\0\0" header
     *   rec[3] = Win32 ptr to DOS file path
     *   rec[5] = Win32 load base
     *   rec[7] = delta (load base - preferred ImageBase) */
    m->rec[1] = w32_base + dos.e_lfanew;
    m->rec[3] = (u32)m->path;
    m->rec[5] = w32_base;
    m->rec[7] = w32_base - nt.OptionalHeader.ImageBase;
    m->vxd_handle = vxd_register_image(m->rec, m->rec[1], m->img_num,
                                       w32s_cur_proc ? (u32)w32s_cur_proc : 0u);
    if (!m->vxd_handle) {
        unload_module_obj(m);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }

    /* Link before loading dependencies so circular imports find this module. */
    m->next = mod_head;
    mod_head = m;

    /* Load and relocate each non-discardable section via W32S.386 function 02h. */
    loaded_nt = (const struct pe_nt_hdrs *)(w32_base + dos.e_lfanew);
    nsec = loaded_nt->FileHeader.NumberOfSections;
    sec = (const struct pe_sec_hdr *)((u32)loaded_nt + 0x18u +
                                      loaded_nt->FileHeader.SizeOfOptionalHeader);
    for (i = 0; i < nsec; i++) {
        u32 vsz;
        if (sec[i].Characteristics & PE_SCN_DISCARDABLE)
            continue;
        vsz = sec[i].VirtualSize ? sec[i].VirtualSize : sec[i].SizeOfRawData;
#ifdef W32SKRNL_TRACE
        if (is_exe) {
            char b[48];
            u32 v[4], k, j, o = 0;
            v[0] = sec[i].VirtualAddress; v[1] = sec[i].VirtualSize;
            v[2] = sec[i].SizeOfRawData; v[3] = sec[i].Characteristics;
            for (k = 0; k < 4; k++) {
                for (j = 0; j < 8; j++)
                    b[o++] = "0123456789ABCDEF"[(v[k] >> (28 - 4 * j)) & 15];
                b[o++] = ' ';
            }
            b[o] = 0;
            OutputDebugStringA("SEC ");
            OutputDebugStringA(b);
            OutputDebugStringA("\r\n");
        }
#endif
        if (!vsz && !sec[i].SizeOfRawData)
            continue;
        /* uninitialized data (80h, without 40h) and a section with no data in
           the file are only zero-filled: FreeCell's .bss has a raw size and no
           file offset (its VirtualSize 0, as its linker left all of them),
           and got the file's first page, then called through a pointer in it */
        if (!vxd_load_section(W32_TO_LIN(w32_base + sec[i].VirtualAddress), vsz,
                              ((sec[i].Characteristics & 0xC0u) == 0x80u ||
                               !sec[i].PointerToRawData) ? 0 : sec[i].SizeOfRawData,
                              (u32)&sec[i])) {
            unload_module_obj(m);
            SetLastError(ERROR_BAD_FORMAT);
            return NULL;
        }
    }

    /* Resolve PE imports while sections are still writable (02h committed 04h).
       A program's DLLs are looked for in its own directory first, before
       its module is the process's (FreeCell's CARDS.DLL beside it). */
    {
        int ok;
        const char *prev = loading_exe;
        if (is_exe)
            loading_exe = full;
        ok = resolve_imports(m, loaded_nt);
        loading_exe = prev;
        if (!ok) {
            unload_module_obj(m);
            return NULL;
        }
    }

    /* Apply final PE section protections via W32S.386 function 08h
     * (observed in 12.20: VirtualProtect 4 then 2 for read-only sections). */
    for (i = 0; i < nsec; i++) {
        u32 vsz, old_p = 0, ok = 0;
        if (sec[i].Characteristics & PE_SCN_DISCARDABLE)
            continue;
        vsz = sec[i].VirtualSize ? sec[i].VirtualSize : sec[i].SizeOfRawData;
        if (!vsz)
            continue;
        vxd_virtual_protect(W32_TO_LIN(w32_base + sec[i].VirtualAddress),
                            vsz, pe_sec_to_protect(sec[i].Characteristics),
                            &old_p, &ok);
    }
    /* Protect PE headers read-only as well. */
    {
        u32 old_p = 0, ok = 0;
        vxd_virtual_protect(lin_base, loaded_nt->OptionalHeader.SizeOfHeaders,
                            PAGE_READONLY, &old_p, &ok);
    }

    /* For a Win32 DLL, notify WIN32S16 to build its synthetic 16-bit NE module
     * table (TK83 / 12.20). */
    if (!is_exe) {
        if (w32s_boot.win16 && w32s_boot.win16->register_dll16)
            m->hinst16 = w32s_boot.win16->register_dll16(m->name, m->base);
    }

    return m;
}

/**
 * @brief Loads a program or a DLL for the current process and tells the
 *        DLLs that come to it.
 * @param path the file (a DLL is looked for)
 * @param is_exe the process's program
 * @return the module, NULL with the last error set
 */
struct w32_module *loader_load_pe(const char *path, int is_exe)
{
    struct w32_module *m;
    loading++;
    m = load_image(path, is_exe);
    loading--;
    if (!m) {
        u32 err = GetLastError();
        purge_modules();                /* (imports it had brought) */
        SetLastError(err);
        return NULL;
    }
    if (is_exe && w32s_cur_proc)
        w32s_cur_proc->exe_mod = m;     /* (GetModuleHandle(NULL) in a DllMain) */
    if (!use_module(m)) {
        if (is_exe && w32s_cur_proc)
            w32s_cur_proc->exe_mod = NULL;
        return NULL;
    }
    return m;
}

/* a process is gone: what it used, its program too */
void loader_cleanup_process(u32 pid)
{
    struct w32_modref *x, **pp = &modrefs;
    while ((x = *pp) != NULL) {
        if (x->pid == pid) {
            *pp = x->next;
            sys_free(x);
        } else {
            pp = &x->next;
        }
    }
    purge_modules();
}

/* ---- Exported Win32 module APIs ---- */

u32 W32API GetModuleHandleA(const char *lpModuleName)
{
    struct w32_module *m;
    if (lpModuleName && !lpModuleName[0])
        return 0u;                      /* "": none, no error set (3.1's) */
    if (!lpModuleName)
        return (w32s_cur_proc && w32s_cur_proc->exe_mod)
               ? w32s_cur_proc->exe_mod->base : 0u;
    m = find_mod_by_name(lpModuleName);
    if (!m) {
        SetLastError(ERROR_MOD_NOT_FOUND);
        return 0u;
    }
    return m->base;
}

u32 W32API GetModuleFileNameA(u32 hModule, char *lpFilename, u32 nSize)
{
    struct w32_module *m;
    u32 i;

    if (!lpFilename || !nSize)
        return 0u;                      /* (no error set: 3.1's) */
    if (!hModule)
        m = w32s_cur_proc ? w32s_cur_proc->exe_mod : NULL;
    else
        m = find_mod_by_base(hModule);
    if (!m || !m->path) {
        lpFilename[0] = 0;
        SetLastError(ERROR_MOD_NOT_FOUND);
        return 0u;
    }
    for (i = 0; i + 1u < nSize && m->path[i]; i++)
        lpFilename[i] = m->path[i];
    lpFilename[i] = 0;
    return i;
}

/* the box for a DLL that was not found, if that is why */
static void missing_box(const char *name)
{
    if (!dll_file_missing)
        return;
    dll_file_missing = 0;
    if (!(w32s_cur_proc && (w32s_cur_proc->error_mode & 0x8000u)))
        file_error_box(name);
    SetLastError(ERROR_MOD_NOT_FOUND);
}

/* an import's DLL in memory: its base, 0 without it (and the box) */
static u32 load_import(const char *name)
{
    struct w32_module *m = load_image(name, 0);
    if (!m)
        missing_box(name);
    return m ? m->base : 0u;
}

/* LoadLibraryA: a DLL whose file is not found gets KERNEL's "File Error /
   Cannot find NAME" box (Win32s 1.30c: tests/win32s/w32ut.c, [W32UT]
   ll=1; Photoshop 4.0.1's CTL3D32.DLL), unless SetErrorMode has
   SEM_NOOPENFILEERRORBOX; so does an import of a program or DLL, which
   comes through here. UNVERIFIED: the box under SEM_NOOPENFILEERRORBOX
   (none here, as the 16-bit LoadLibrary's). */
u32 W32API LoadLibraryA(const char *lpLibFileName)
{
    struct w32_module *m = loader_load_pe(lpLibFileName, 0);
    if (!m)
        missing_box(lpLibFileName);
    return m ? m->base : 0u;
}

u32 W32API LoadLibraryExA(const char *lpLibFileName, u32 hFile, u32 dwFlags)
{
    (void)hFile;
    (void)dwFlags;
    return LoadLibraryA(lpLibFileName);
}

u32 W32API FreeLibrary(u32 hLibModule)
{
    struct w32_module *m = find_mod_by_base(hLibModule);
    struct w32_modref *x;
    if (!m) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0u;
    }
    if (m == krnl_mod)
        return 1u;
    x = modref_of(w32s_cur_proc ? w32s_cur_proc->pid : 0u, m);
    if (!x || !x->count)
        return 1u;                      /* (an import stays with who imports it) */
    if (!--x->count) {
        u32 pid = x->pid;
        while (drop_one(pid, 0))
            ;
        purge_modules();
    }
    return 1u;
}

/* Parse a PE export forwarder string "DLL.Name" or "DLL.#Ordinal". */
static void *resolve_forwarder(const char *fwd)
{
    char dll[128];
    const char *dot = fwd;
    u32 n = 0;
    u32 hmod;

    while (*dot && *dot != '.') {
        if (n + 1u >= sizeof dll)
            return NULL;
        dll[n++] = *dot++;
    }
    if (*dot != '.' || !dot[1])
        return NULL;
    dll[n] = 0;
    dot++;

    hmod = LoadLibraryA(dll);
    if (!hmod)
        return NULL;
    if (*dot == '#') {
        u32 ord = 0;
        dot++;
        while (*dot >= '0' && *dot <= '9') {
            ord = ord * 10u + (u32)(*dot - '0');
            dot++;
        }
        return GetProcAddress(hmod, (const char *)(ord & 0xFFFFu));
    }
    return GetProcAddress(hmod, dot);
}

static void *gpa_core(u32 hModule, const char *lpProcName);

/**
 * @brief GetProcAddress. Win32s 1.30c's KERNEL32, USER32, GDI32 and
 *        ADVAPI32 are one module (W32SCOMB.DLL): a name any of them
 *        exports is found through the handle of each (W32UT, [W32UT]
 *        exp=1: USER32's handle gave KERNEL32's GetVersion and
 *        CreateThread); a name none of them has fails with
 *        ERROR_INVALID_PARAMETER (87, there: IsTNT), as in every module
 *        here. UNVERIFIED: an ordinal through another of the four, and
 *        a name missing from another module (87 here too).
 * @param hModule the module
 * @param lpProcName a name, or an ordinal below 10000h
 * @return the address, or NULL
 */
void *W32API GetProcAddress(u32 hModule, const char *lpProcName)
{
    u32 err = GetLastError();
    void *p = gpa_core(hModule, lpProcName);
    if (!p && hModule && lpProcName && (u32)lpProcName >= 0x10000u) {
        static const char *const comb[4] = { "KERNEL32.DLL", "USER32.DLL", "GDI32.DLL", "ADVAPI32.DLL" };
        u32 h[4], i, in = 0;
        for (i = 0; i < 4; i++) {
            h[i] = GetModuleHandleA(comb[i]);
            if (h[i] && h[i] == hModule)
                in = 1;
        }
        for (i = 0; in && !p && i < 4; i++)
            if (h[i] && h[i] != hModule)
                p = gpa_core(h[i], lpProcName);
        SetLastError(p ? err : ERROR_INVALID_PARAMETER);   /* (found: as it was) */
    }
#ifdef W32SKRNL_TRACE
    if (!p) {
        /* every lookup that finds nothing: the module and the name */
        struct w32_module *m;
        char b[12];
        u32 i;
        OutputDebugStringA("W32SKRNL no proc ");
        m = find_mod_by_base(hModule);
        OutputDebugStringA(m ? m->path : "?");
        OutputDebugStringA(" ");
        if (lpProcName && (u32)lpProcName >= 0x10000u)
            OutputDebugStringA(lpProcName);
        else {
            for (i = 0; i < 4; i++)
                b[i] = "0123456789ABCDEF"[((u32)lpProcName >> (12 - 4 * i)) & 15];
            b[4] = 0;
            OutputDebugStringA(b);
        }
        OutputDebugStringA("\r\n");
    }
#endif
    return p;
}

static void *gpa_core(u32 hModule, const char *lpProcName)
{
    const struct pe_dos_hdr *dos;
    const struct pe_nt_hdrs *nt;
    u32 exp_rva, exp_sz;
    const struct pe_export_dir *exp;
    const u32 *funcs;
    u32 func_rva = 0;

    if (!hModule || !lpProcName) {
        SetLastError(hModule ? ERROR_INVALID_PARAMETER : ERROR_INVALID_HANDLE);   /* (3.1's) */
        return NULL;
    }
    dos = (const struct pe_dos_hdr *)hModule;
    if (dos->e_magic != 0x5A4Du) {
        SetLastError(ERROR_BAD_FORMAT);
        return NULL;
    }
    nt = (const struct pe_nt_hdrs *)(hModule + dos->e_lfanew);
    if (nt->Signature != 0x00004550u ||
        nt->OptionalHeader.NumberOfRvaAndSizes < PE_DIR_EXPORT + 1) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return NULL;
    }
    exp_rva = nt->OptionalHeader.DataDirectory[PE_DIR_EXPORT].VirtualAddress;
    exp_sz  = nt->OptionalHeader.DataDirectory[PE_DIR_EXPORT].Size;
    if (!exp_rva || !exp_sz) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return NULL;
    }
    exp = (const struct pe_export_dir *)(hModule + exp_rva);
    funcs = (const u32 *)(hModule + exp->AddressOfFunctions);

    if ((u32)lpProcName < 0x10000u) {
        u32 ord = (u32)lpProcName;
        if (ord < exp->Base || ord - exp->Base >= exp->NumberOfFunctions) {
            SetLastError(ERROR_PROC_NOT_FOUND);
            return NULL;
        }
        func_rva = funcs[ord - exp->Base];
    } else {
        const u32 *names = (const u32 *)(hModule + exp->AddressOfNames);
        const u16 *ords  = (const u16 *)(hModule + exp->AddressOfNameOrdinals);
        u32 i;
        for (i = 0; i < exp->NumberOfNames; i++) {
            const char *en = (const char *)(hModule + names[i]);
            if (k_strcmp(en, lpProcName) == 0) {
                u16 idx = ords[i];
                if (idx < exp->NumberOfFunctions)
                    func_rva = funcs[idx];
                break;
            }
        }
    }

    if (!func_rva) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return NULL;
    }
    if (func_rva >= exp_rva && func_rva < exp_rva + exp_sz)
        return resolve_forwarder((const char *)(hModule + func_rva));
    return (void *)(hModule + func_rva);
}

/* ---- PE resource directory lookup (.rsrc, matching tools/mkpe.py) ---- */

static int rsrc_name_eq(const u8 *rsrc_base, u32 name_off, const char *ansi)
{
    const u16 *u = (const u16 *)(rsrc_base + (name_off & 0x7FFFFFFFu));
    u16 len = u[0];
    u16 i;
    for (i = 0; i < len; i++) {
        u8 c = (u8)ansi[i];
        u8 w = (u8)(u[1u + i] & 0xFFu);
        if (!c)
            return 0;
        if (c >= 'a' && c <= 'z') c = (u8)(c - 32u);
        if (w >= 'a' && w <= 'z') w = (u8)(w - 32u);
        if (c != w)
            return 0;
    }
    return ansi[len] == 0;
}

static const struct pe_rsrc_entry *rsrc_find_entry(const u8 *rsrc_base,
                                                   const struct pe_rsrc_dir *dir,
                                                   const char *id_or_name)
{
    const struct pe_rsrc_entry *ent = (const struct pe_rsrc_entry *)(dir + 1);
    u32 named = dir->NumberOfNamedEntries;
    u32 ids = dir->NumberOfIdEntries;
    u32 i;

    if ((u32)id_or_name < 0x10000u) {
        u32 id = (u32)id_or_name;
        for (i = 0; i < ids; i++)
            if (ent[named + i].Name == id)
                return &ent[named + i];
    } else if (id_or_name[0] == '#') {
        u32 id = 0;
        const char *p = id_or_name + 1;
        while (*p >= '0' && *p <= '9') {
            id = id * 10u + (u32)(*p - '0');
            p++;
        }
        if (*p == 0) {
            for (i = 0; i < ids; i++)
                if (ent[named + i].Name == id)
                    return &ent[named + i];
        }
    } else {
        for (i = 0; i < named; i++)
            if ((ent[i].Name & 0x80000000u) &&
                rsrc_name_eq(rsrc_base, ent[i].Name, id_or_name))
                return &ent[i];
    }
    return NULL;
}

u32 W32API FindResourceExA(u32 hModule, const char *lpType, const char *lpName, u16 wLanguage)
{
    u32 base = hModule ? hModule : GetModuleHandleA(NULL);
    const struct pe_dos_hdr *dos;
    const struct pe_nt_hdrs *nt;
    u32 rva;
    const u8 *rsrc;
    const struct pe_rsrc_entry *te, *ne, *le;
    const struct pe_rsrc_dir *ldir;

    if (((u32)lpType >> 16 && !lpType[0]) || ((u32)lpName >> 16 && !lpName[0]))
        return 0u;                      /* "": none, no error set (3.1's) */
    if (!base || !lpType || !lpName) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0u;
    }
    dos = (const struct pe_dos_hdr *)base;
    if (dos->e_magic != 0x5A4Du) {
        SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
        return 0u;
    }
    nt = (const struct pe_nt_hdrs *)(base + dos->e_lfanew);
    if (nt->Signature != 0x00004550u ||
        nt->OptionalHeader.NumberOfRvaAndSizes <= PE_DIR_RESOURCE) {
        SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
        return 0u;
    }
    rva = nt->OptionalHeader.DataDirectory[PE_DIR_RESOURCE].VirtualAddress;
    if (!rva) {
        SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
        return 0u;
    }
    rsrc = (const u8 *)(base + rva);
    te = rsrc_find_entry(rsrc, (const struct pe_rsrc_dir *)rsrc, lpType);
    if (!te || !(te->OffsetToData & 0x80000000u)) {
        SetLastError(ERROR_RESOURCE_TYPE_NOT_FOUND);
        return 0u;
    }
    ne = rsrc_find_entry(rsrc,
                         (const struct pe_rsrc_dir *)(rsrc + (te->OffsetToData & 0x7FFFFFFFu)),
                         lpName);
    if (!ne || !(ne->OffsetToData & 0x80000000u)) {
        SetLastError(ERROR_RESOURCE_NAME_NOT_FOUND);
        return 0u;
    }
    ldir = (const struct pe_rsrc_dir *)(rsrc + (ne->OffsetToData & 0x7FFFFFFFu));
    if (wLanguage != 0) {
        le = rsrc_find_entry(rsrc, ldir, (const char *)(u32)wLanguage);
    } else if (ldir->NumberOfNamedEntries + ldir->NumberOfIdEntries > 0) {
        le = (const struct pe_rsrc_entry *)(ldir + 1);
    } else {
        le = NULL;
    }
    if (!le || (le->OffsetToData & 0x80000000u)) {
        SetLastError(ERROR_RESOURCE_LANG_NOT_FOUND);
        return 0u;
    }
    return (u32)(rsrc + le->OffsetToData);
}

/* ---- the resource enumerations: names as ANSI copies, ids as they are ---- */

static const u8 *rsrc_root(u32 base)
{
    const struct pe_dos_hdr *dos;
    const struct pe_nt_hdrs *nt;
    u32 rva;
    if (!base)
        base = GetModuleHandleA(NULL);
    dos = (const struct pe_dos_hdr *)base;
    if (!base || dos->e_magic != 0x5A4Du)
        return NULL;
    nt = (const struct pe_nt_hdrs *)(base + dos->e_lfanew);
    if (nt->OptionalHeader.NumberOfRvaAndSizes <= PE_DIR_RESOURCE)
        return NULL;
    rva = nt->OptionalHeader.DataDirectory[PE_DIR_RESOURCE].VirtualAddress;
    return rva ? (const u8 *)(base + rva) : NULL;
}

/* an entry's name: its id, or its string copied into buf */
static const char *rsrc_entry_name(const u8 *rsrc, const struct pe_rsrc_entry *e, char *buf)
{
    if (e->Name & 0x80000000u) {
        const u16 *u = (const u16 *)(rsrc + (e->Name & 0x7FFFFFFFu));
        u16 i, n = u[0] < 255 ? u[0] : 255;
        for (i = 0; i < n; i++)
            buf[i] = (char)u[1 + i];
        buf[n] = 0;
        return buf;
    }
    return (const char *)(u32)(e->Name & 0xFFFFu);
}

typedef u32 (W32API *ENUMTYPEPROC)(u32, const char *, u32);
typedef u32 (W32API *ENUMNAMEPROC)(u32, const char *, const char *, u32);
typedef u32 (W32API *ENUMLANGPROC)(u32, const char *, const char *, u16, u32);

u32 W32API EnumResourceTypesA(u32 hModule, u32 proc, u32 lp)
{
    const u8 *rsrc = rsrc_root(hModule);
    const struct pe_rsrc_dir *d;
    const struct pe_rsrc_entry *e;
    u32 i, n;
    char name[256];
    if (!proc)
        return 0;                       /* (no error set: 3.1's) */
    if (!rsrc) {
        SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
        return 0;
    }
    d = (const struct pe_rsrc_dir *)rsrc;
    e = (const struct pe_rsrc_entry *)(d + 1);
    n = (u32)d->NumberOfNamedEntries + d->NumberOfIdEntries;
    for (i = 0; i < n; i++)
        if (!((ENUMTYPEPROC)proc)(hModule, rsrc_entry_name(rsrc, &e[i], name), lp))
            break;
    return 1;
}

u32 W32API EnumResourceNamesA(u32 hModule, const char *type, u32 proc, u32 lp)
{
    const u8 *rsrc = rsrc_root(hModule);
    const struct pe_rsrc_entry *te, *e;
    const struct pe_rsrc_dir *d;
    u32 i, n;
    char name[256];
    if (!proc)
        return 0;                       /* (no error set: 3.1's) */
    if (!rsrc) {
        SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
        return 0;
    }
    te = rsrc_find_entry(rsrc, (const struct pe_rsrc_dir *)rsrc, type);
    if (!te || !(te->OffsetToData & 0x80000000u)) {
        SetLastError(ERROR_RESOURCE_TYPE_NOT_FOUND);
        return 0;
    }
    d = (const struct pe_rsrc_dir *)(rsrc + (te->OffsetToData & 0x7FFFFFFFu));
    e = (const struct pe_rsrc_entry *)(d + 1);
    n = (u32)d->NumberOfNamedEntries + d->NumberOfIdEntries;
    for (i = 0; i < n; i++)
        if (!((ENUMNAMEPROC)proc)(hModule, type, rsrc_entry_name(rsrc, &e[i], name), lp))
            break;
    return 1;
}

u32 W32API EnumResourceLanguagesA(u32 hModule, const char *type, const char *name, u32 proc,
                                  u32 lp)
{
    const u8 *rsrc = rsrc_root(hModule);
    const struct pe_rsrc_entry *te, *ne, *e;
    const struct pe_rsrc_dir *d;
    u32 i, n;
    if (!proc)
        return 0;                       /* (no error set: 3.1's) */
    if (!rsrc) {
        SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
        return 0;
    }
    te = rsrc_find_entry(rsrc, (const struct pe_rsrc_dir *)rsrc, type);
    if (!te || !(te->OffsetToData & 0x80000000u)) {
        SetLastError(ERROR_RESOURCE_TYPE_NOT_FOUND);
        return 0;
    }
    ne = rsrc_find_entry(rsrc, (const struct pe_rsrc_dir *)(rsrc + (te->OffsetToData & 0x7FFFFFFFu)),
                         name);
    if (!ne || !(ne->OffsetToData & 0x80000000u)) {
        SetLastError(ERROR_RESOURCE_NAME_NOT_FOUND);
        return 0;
    }
    d = (const struct pe_rsrc_dir *)(rsrc + (ne->OffsetToData & 0x7FFFFFFFu));
    e = (const struct pe_rsrc_entry *)(d + 1);
    n = (u32)d->NumberOfNamedEntries + d->NumberOfIdEntries;
    for (i = 0; i < n; i++)
        if (!((ENUMLANGPROC)proc)(hModule, type, name, (u16)e[i].Name, lp))
            break;
    return 1;
}

u32 W32API FindResourceA(u32 hModule, const char *lpName, const char *lpType)
{
    if (((u32)lpType >> 16 && !lpType[0]) || ((u32)lpName >> 16 && !lpName[0])) {
        SetLastError(ERROR_INVALID_PARAMETER);  /* (3.1's) */
        return 0u;
    }
    return FindResourceExA(hModule, lpType, lpName, 0u);
}

u32 W32API LoadResource(u32 hModule, u32 hResInfo)
{
    u32 base = hModule ? hModule : GetModuleHandleA(NULL);
    const struct pe_rsrc_data *d = (const struct pe_rsrc_data *)hResInfo;
    if (!base || !d) {
        /* (no error set: 3.1's) */
        return 0u;
    }
    return base + d->OffsetToData;
}

void *W32API LockResource(u32 hResData)
{
    return (void *)hResData;
}

u32 W32API SizeofResource(u32 hModule, u32 hResInfo)
{
    const struct pe_rsrc_data *d = (const struct pe_rsrc_data *)hResInfo;
    (void)hModule;
    if (!d) {
        /* (no error set: 3.1's) */
        return 0u;
    }
    return d->Size;
}

u32 W32API FreeResource(u32 hResData)
{
    (void)hResData;
    return 0u; /* Win32 SDK: 0 indicates success */
}
