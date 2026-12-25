/*
 * loader.c - the NE loader: finding a module's file, loading it and the
 * modules it imports from, relocating, initialising and freeing it;
 * LoadLibrary, FreeLibrary, LoadModule, FreeModule, GetWindowsDirectory,
 * GetSystemDirectory.
 *
 * Behaviour observed black-box on Windows 3.1 (Standard and 386 Enhanced
 * mode agree) with tests/apps/tk5.c and its DLLs; ARCHITECTURE.md 9.2
 * lists the findings. The module table (hModule) is built by mdb.c.
 * Starting programs (LoadModule, WinExec; tests/apps/tk15.c) makes tasks
 * through task.c. Self-loading programs: boot_app. Not yet: demand
 * loading and discarding.
 *
 * NE format source: see include/w16/ne.h.
 */
#include "kernel.h"

/* LoadLibrary / LoadModule results below 32 (observed on Windows 3.1) */
#define LE_FAILED       0       /* the DLL's initialisation returned 0 */
#define LE_NOTFOUND     2       /* also: a module it imports is missing */
#define LE_NOPATH       3
#define LE_BADFORMAT    20      /* not MZ, or MZ without an NE header */
#define LE_PROGRAM      5       /* LoadLibrary of a program (tk15.c) */
#define LE_BADEXE       11      /* LoadModule of a program that is not a
                                   Windows module: a document, a .COM, a
                                   .BAT, a DOS .EXE (SH14) */
#define LE_BIGENTRY     10      /* an entry table of 32K or more (TK66
                                   "entries"; the SDK's 10 is "incorrect
                                   Windows version") */
#define LE_OS2          12      /* an OS/2 NE file (NE target 1; TK69) */
#define LE_DOS4         13      /* NE target 3 (TK69) */
#define LE_UNKNOWNEXE   14      /* NE targets 4 and 5 (TK69) */
#define LE_WIN32        21      /* LoadModule of a 32-bit program (a PE
                                   file) without Win32s (SH14); the SDK:
                                   "requires 32-bit extensions" */

/* UNVERIFIED: these are w16's own choices or documented values not yet
   seen on Windows. */
#define LE_NOMEM        8       /* out of memory */
#define LE_MULTIDATA    16      /* a second instance of a program with
                                   more than one writable data segment
                                   (the SDK's value) */

/* While a program is loaded for a new task (not the first one), the DLLs
   loaded with it are not initialised then but listed here, for InitTask
   to initialise them on the task's stack: observed on Windows 3.1 (tk15.c,
   and TK5 started from WIN.INI's load=), as Pietrek describes. A block:
   a count word, then hModules. */
static u16 defer_sel;
static u16 last_libinit;        /* the list the last program load made */
static int last_not_ne;         /* the last load's file was no NE file */
static int last_pe;             /* ... but a PE file (a 32-bit program) */
static u16 load_base;           /* load_depth when LoadModule began: its
                                   own file is read one deeper (a
                                   LoadModule from a DLL's LibMain runs
                                   deeper than 1: the second KERNEL audit,
                                   medium 8) */

/* [w16] PEError (winboot.c; default 1): WinExec of a 32-bit program (a
   PE file) when Win32s is not installed gives 21 instead of running the
   program's MS-DOS stub through WINOLDAP, as Windows 3.1 does. 0: 3.1's
   behaviour. */
u16 pe_error = 1;

/* Windows' own modules that w16 does not provide yet. A program that
   imports from one of them still loads: the imports go to the
   "unimplemented" thunks (thunk.c). Any other missing module fails the
   load, as on Windows. */
static const char *const pending_modules[] = {
    "USER", "GDI", "KEYBOARD", "SOUND", "SYSTEM", "DISPLAY", "MOUSE",
    "COMM", NULL
};

static char win_dir[DOS_PATHMAX], sys_dir[DOS_PATHMAX];

/* ---- file access (INT 21h, translated by the DOS extender) ---- */

static int f_open(const char FAR *path, u16 *fh, u16 *err)
{
    regs16 r;
    r.ax = 0x3D00;
    r.dx = FP_OFF(path);
    r.ds = FP_SEG(path);
    r.es = 0;
    if (dos21(&r)) {
        *err = r.ax;
        return 0;
    }
    *fh = r.ax;
    return 1;
}

static int f_seek(u16 fh, u32 pos)
{
    regs16 r;
    r.ax = 0x4200;
    r.bx = fh;
    r.cx = (u16)(pos >> 16);
    r.dx = (u16)pos;
    r.ds = r.es = 0;
    return !dos21(&r);
}

static int f_read(u16 fh, void FAR *buf, u16 n)
{
    regs16 r;
    r.ax = 0x3F00;
    r.bx = fh;
    r.cx = n;
    r.dx = FP_OFF(buf);
    r.ds = FP_SEG(buf);
    r.es = 0;
    return !dos21(&r) && r.ax == n;
}

static int f_read_big(u16 fh, u16 sel, u32 len)
{
    if (len > 0x8000UL)
        return f_read(fh, MK_FP(sel, 0), 0x8000) &&
               f_read(fh, MK_FP(sel, 0x8000), (u16)(len - 0x8000UL));
    return len ? f_read(fh, MK_FP(sel, 0), (u16)len) : 1;
}

/* A segment's data from the file (at pos, flen bytes) into sel, which
   holds cap bytes. An iterated segment (NESEG_ITERATED; Microsoft's NE
   format: records of a repeat count, a byte count and that many bytes)
   is expanded. Observed (tests/apps/tk16.c "iter", TK16I made by
   tools/mkiterated.py): 3.1 runs a program whose data segment is so
   stored, its data as expanded; w16 loaded the records as they were
   (KERNEL audit #15). */
static int f_read_seg(u16 fh, u32 pos, u16 sel, u32 flen, u32 cap, int iter)
{
    u16 tmp;
    u32 in = 0, out = 0;
    int ok = 1;
    if (!f_seek(fh, pos))
        return 0;
    if (!iter)                  /* (not past the block: audit H7) */
        return flen <= cap && f_read_big(fh, sel, flen);
    if (!galloc(GMEM_FIXED, flen, 0, &tmp))
        return 0;
    if (!f_read_big(fh, tmp, flen)) {
        GlobalFree(tmp);
        return 0;
    }
    while (ok && in + 4 <= flen) {
        u16 cnt = *(u16 FAR *)MK_FP(tmp, (u16)in);
        u16 len = *(u16 FAR *)MK_FP(tmp, (u16)in + 2), c, k;
        in += 4;
        if (in + len > flen) {
            ok = 0;
            break;
        }
        for (c = 0; c < cnt && ok; c++) {
            if (out + len > cap) {
                ok = 0;
                break;
            }
            for (k = 0; k < len; k++)
                *(u8 FAR *)MK_FP(sel, (u16)(out + k)) = *(u8 FAR *)MK_FP(tmp, (u16)(in + k));
            out += len;
        }
        in += len;
    }
    GlobalFree(tmp);
    return ok;
}

static void f_close(u16 fh)
{
    regs16 r;
    r.ax = 0x3E00;
    r.bx = fh;
    r.ds = r.es = 0;
    dos21(&r);
}

/* A module's non-resident name table read from its file into a new
   fixed block (the caller frees it), ended by a zero byte; 0 if it has
   none or the file cannot be read. For KERNEL, whose module the
   bootstrap builds without it (module_register_kernel): mod_find_name
   reads it for each lookup, as Pietrek describes 3.1 doing for every
   module (Windows Internals ch. 8, GetProcAddress: the non-resident
   names are loaded from the file when the resident ones fail). */
u16 loader_read_nonres(module FAR *m)
{
    const ne_header FAR *h = NE_HDR(m);
    u16 fh, err, sel;
    int ok;

    if (!h->nonres_len || !h->nonres_off || !m->path[0])
        return 0;
    if (!f_open(m->path, &fh, &err))
        return 0;
    if (!galloc(GMEM_FIXED, h->nonres_len + 1UL, 0, &sel)) {
        f_close(fh);
        return 0;
    }
    ok = f_seek(fh, h->nonres_off) && f_read(fh, MK_FP(sel, 0), h->nonres_len);
    f_close(fh);
    if (!ok) {
        GlobalFree(sel);
        return 0;
    }
    *(u8 FAR *)MK_FP(sel, h->nonres_len) = 0;
    return sel;
}

/* ---- directories and the search ---- */

static void str_copy(char *d, const char FAR *s, u16 max)
{
    u16 i;
    for (i = 0; i + 1 < max && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
}

/* dir of a full path, without the trailing backslash except for a root */
static void dir_of(char *d, const char FAR *path)
{
    u16 i, cut = 0;
    str_copy(d, path, DOS_PATHMAX);
    for (i = 0; d[i]; i++)
        if (d[i] == '\\')
            cut = i;
    if (cut == 2 && d[1] == ':')
        cut = 3;                        /* "C:\" */
    d[cut] = 0;
}

/* The value of an environment variable of KERNEL's environment (the
   name in exact case), or NULL. */
static const char FAR *env_var(const char *name)
{
    u16 env = *(u16 FAR *)MK_FP(psp_sel, 0x2C);
    const char FAR *e;
    if (!env)
        return NULL;
    for (e = MK_FP(env, 0); *e; ) {
        const char *n = name;
        const char FAR *p = e;
        while (*n && *p == *n) {
            n++;
            p++;
        }
        if (!*n && *p == '=')
            return p + 1;
        while (*e)
            e++;
        e++;
    }
    return NULL;
}

/* The system directory is the one KRNL286.EXE is in (as on Windows,
   where it is in WINDOWS\SYSTEM). The Windows directory is the value of
   the environment variable "windir", which WIN.COM (or LOSE.COM) passes:
   observed on Windows 3.1, every task's environment holds lowercase
   "windir=C:\WINDOWS", the same as GetWindowsDirectory. Without it (KERNEL
   started directly), w16 takes the parent of the system directory if that
   is called SYSTEM, else the system directory itself. */
void loader_init(const char FAR *kernel_path)
{
    const char FAR *w = env_var("windir");
    u16 n;
    dir_of(sys_dir, kernel_path);
    if (w && *w && kstrlen(w) < sizeof win_dir) {
        str_copy(win_dir, w, sizeof win_dir);
        n = kstrlen(win_dir);
        if (n > 3 && win_dir[n - 1] == '\\')
            win_dir[n - 1] = 0;         /* as GetWindowsDirectory gives it */
        return;
    }
    str_copy(win_dir, sys_dir, sizeof win_dir);
    n = kstrlen(win_dir);
    if (n > 7 && kstricmp(win_dir + n - 7, "\\SYSTEM") == 0) {
        win_dir[n - 7] = 0;
        if (n - 7 == 2)
            str_copy(win_dir, sys_dir, 4);     /* "C:\SYSTEM" -> "C:\" */
    }
}

static int has_path(const char FAR *name)
{
    for (; *name; name++)
        if (*name == '\\' || *name == '/' || *name == ':')
            return 1;
    return 0;
}

/* dir + "\" + name (+ ext) into out; 0 if it does not fit a DOS path */
static int join(char *out, const char FAR *dir, u16 dlen, const char FAR *name,
                const char *ext)
{
    u16 n = 0, i;
    for (i = 0; i < dlen; i++) {
        if (n >= DOS_PATHMAX - 1)
            return 0;
        out[n++] = dir[i];
    }
    if (n && out[n - 1] != '\\' && out[n - 1] != ':') {
        if (n >= DOS_PATHMAX - 1)
            return 0;
        out[n++] = '\\';
    }
    for (; *name; name++) {
        if (n >= DOS_PATHMAX - 1)
            return 0;
        out[n++] = *name;
    }
    for (; ext && *ext; ext++) {
        if (n >= DOS_PATHMAX - 1)
            return 0;
        out[n++] = *ext;
    }
    out[n] = 0;
    return 1;
}

static int try_dir(const char FAR *dir, u16 dlen, const char FAR *name,
                   const char *ext, char *found, u16 *fh)
{
    u16 err;
    return join(found, dir, dlen, name, ext) && f_open(found, fh, &err);
}

/* The PATH variable of KERNEL's environment, or NULL. */
static const char FAR *env_path(void)
{
    return env_var("PATH");
}

/* Open a module's file. A name with a path is opened as it is (the DOS
   error is the result: 2 or 3). Otherwise, observed on Windows 3.1 (each
   directory holding a copy, removed one by one): the current directory,
   the Windows directory, the system directory, the directory of the
   running task's program, then the PATH directories; no extension is
   added (LoadLibrary("TKNOD") did not find TKNOD.DLL). When Windows
   loads its shell there is no running task, and DLLs in the shell's own
   directory were not found.
   UNVERIFIED: network directories (the documentation lists them last). */
/* While a program (not a library) is loaded for a task started after
   the shell, the directory it was found in: the place of the search
   that is the current task's directory otherwise. Observed on Windows
   3.1 (tests/apps/tk69.c, TK69 as the shell and started from WIN.INI
   run=, Standard and 386 Enhanced mode): WinExec of C:\TK69X\TK69A.EXE,
   which imports TKID, with copies of TKID.DLL in TK69A's directory, the
   current directory, the Windows and system directories and the caller's
   directory, finds them in the order current, Windows, system, TK69A's;
   the caller's copy never, nor C:\TK69X's for LoadLibrary of a DLL in
   C:\TK69X that imports TKID. So a program installed in a directory of
   its own (StarOffice 3.1: C:\OFFICE31\SWRITER3.EXE and its DLLs there)
   finds its DLLs from any current directory. The shell's own directory
   is not searched for the shell's DLLs (tests/tk5ref.sh): the shell is
   not loaded through load_module.
   UNVERIFIED: 3.1 also left TK69A's directory out with C:\TK69C as the
   current directory (C:\TK69X\TK69A.EXE named in full, relative or by
   "..", and with a copy in C:\TK69C\TK69X), but not with C:\, C:\TK6,
   C:\TK69CC or C:\ABCDE, nor for C:\TK69X\SUB\TK69A.EXE from C:\TK69C:
   apparently a faulty comparison with the current directory, which w16
   does not copy. */
static char prog_dir[DOS_PATHMAX];
static int prog_dir_wanted;     /* LoadModule's load (load_module) */

static int open_search(const char FAR *name, const char *ext, char *found,
                       u16 *fh, u16 *err)
{
    module FAR *t;
    const char FAR *p;
    char dir[DOS_PATHMAX];

    if (has_path(name)) {
        if (!join(found, "", 0, name, ext)) {
            *err = LE_NOPATH;
            return 0;
        }
        return f_open(found, fh, err);
    }
    *err = LE_NOTFOUND;
    if (try_dir("", 0, name, ext, found, fh) ||
        try_dir(win_dir, kstrlen(win_dir), name, ext, found, fh) ||
        try_dir(sys_dir, kstrlen(sys_dir), name, ext, found, fh))
        return 1;
    /* the fourth place: the directory of the program being loaded while a
       program is (for the DLLs it imports, also those of its DLLs), else
       the current task's (below: prog_dir) */
    if (prog_dir[0]) {
        if (try_dir(prog_dir, kstrlen(prog_dir), name, ext, found, fh))
            return 1;
    } else if ((t = task_module()) != NULL) {
        dir_of(dir, t->path);
        if (try_dir(dir, kstrlen(dir), name, ext, found, fh))
            return 1;
    }
    for (p = env_path(); p && *p; ) {
        u16 n = 0;
        while (p[n] && p[n] != ';')
            n++;
        if (n && try_dir(p, n, name, ext, found, fh))
            return 1;
        p += n;
        if (*p == ';')
            p++;
    }
    return 0;
}

/* ---- relocation ---- */

/* Copy a length-prefixed string to a C string of at most max - 1 chars. */
static void pstr_to_c(const u8 FAR *p, char *out, u16 max)
{
    u16 n = p[0] < max - 1 ? p[0] : max - 1, i;
    for (i = 0; i < n; i++)
        out[i] = (char)p[1 + i];
    out[n] = 0;
}

/* (an offset past the module table, in a malformed file, gives an empty
   name: KERNEL audit, medium 16) */
static const u8 FAR *imported_name(module FAR *m, u16 offset)
{
    static const u8 none[1] = { 0 };
    const u8 FAR *p = MK_FP(m->ne_sel, NE_HDR(m)->impname_off + offset);
    if ((u32)NE_HDR(m)->impname_off + offset > 0xFFFFu || !pstr_fits(p))
        return none;
    return p;
}

/* The name of imported module `index` (1-based), from the file's tables:
   the module table holds hModules there instead. Only while loading. */
static const u8 FAR *modref_name(module FAR *m, u16 index)
{
    const ne_header FAR *fh = MK_FP(m->ft_sel, 0);
    if (!m->ft_sel || index < 1 || index > fh->modref_count)
        return NULL;
    return imported_name(m, *(const u16 FAR *)MK_FP(m->ft_sel, fh->modref_off + 2 * (index - 1)));
}

static void patch(u16 sel, const ne_reloc FAR *rr, u16 tsel, u16 toff)
{
    u8 FAR *p = MK_FP(sel, 0);
    u16 off = rr->offset, guard;
    u8 src = rr->src & NERS_MASK;
    int add = (rr->flags & NERF_ADDITIVE) != 0;
    u32 lim = (u32)sel_lim16(sel) + 1;

    /* a chain only inside the segment, and not around for ever (a bad
       file's: KERNEL audit, H8) */
    for (guard = 0; guard < 0x8000; guard++) {
        u16 FAR *w = (u16 FAR *)(p + off);
        u16 next;
        if ((u32)off + (src == NERS_LOBYTE ? 1 : src == NERS_FARPTR ? 4 : 2) > lim)
            return;
        next = src == NERS_LOBYTE ? NE_CHAIN_END : *w;
        switch (src) {
        case NERS_LOBYTE:
            p[off] = add ? (u8)(p[off] + toff) : (u8)toff;
            add = 1;
            break;
        case NERS_SEGMENT:
            *w = tsel;
            break;
        case NERS_OFFSET:
            *w = add ? *w + toff : toff;
            break;
        case NERS_FARPTR:
            w[0] = add ? w[0] + toff : toff;
            w[1] = tsel;
            break;
        default:
            return;             /* 32-bit fixups: not valid in Win16 */
        }
        if (add || next == NE_CHAIN_END)
            break;
        off = next;
    }
}

/* Resolve one relocation's target. Returns 0 if the record is skipped. */
static int target(module FAR *m, const ne_reloc FAR *rr, u16 *tsel, u16 *toff)
{
    int is_const;
    u16 segno, ord;
    const u8 FAR *modname;
    module FAR *tm;
    char name[MODNAME_MAX + 1];

    switch (rr->flags & NERF_TYPEMASK) {
    case NERF_INTERNAL:
        segno = rr->t1 & 0xFF;
        if (segno == NE_MOVABLE_SEG)
            return module_entry(m, rr->t2, tsel, toff, &is_const);
        if (segno < 1 || segno > m->seg_count)
            return 0;
        *tsel = m->seg[segno - 1].sel;
        *toff = rr->t2;
        return 1;

    case NERF_IMPORTORD:
    case NERF_IMPORTNAME:
        modname = modref_name(m, rr->t1);
        if (!modname)
            return 0;
        pstr_to_c(modname, name, sizeof name);
        tm = module_of(MOD_MODREF(m, rr->t1 - 1));
        if ((rr->flags & NERF_TYPEMASK) == NERF_IMPORTORD) {
            if (tm && module_entry(tm, rr->t2, tsel, toff, &is_const)) {
                if (!is_const && trace_wanted(name, rr->t2))
                    thunk_trace(name, rr->t2, tsel, toff);
                return 1;
            }
            return thunk_make(name, rr->t2, NULL, tsel, toff);
        }
        /* (bit 15 ignored, as GetProcAddress's: "#32769" is 1, observed
           there; UNVERIFIED for an import) */
        if (tm && mod_find_name(tm, imported_name(m, rr->t2), &ord) &&
            module_entry(tm, ord & 0x7FFF, tsel, toff, &is_const)) {
            /* imports by name are traced too (Acrobat Reader's DLLs
               import USER's functions so) */
            if (!is_const && trace_wanted(name, ord & 0x7FFF))
                thunk_trace(name, ord & 0x7FFF, tsel, toff);
            return 1;
        }
        return thunk_make(name, 0, imported_name(m, rr->t2), tsel, toff);

    default:
        return 0;               /* OS fixups: os_fixup() */
    }
}

/* Floating-point OS fixups (NERF_OSFIXUP; include/w16/ne.h). Observed on
   Windows 3.1 (tests/apps/tk6.c; Standard and 386 Enhanced mode agree):
   - with a coprocessor (WF_80x87), the FWAIT at a type 1-5 site becomes a
     NOP (9B D9 C0 -> 90 D9 C0, 9B 26 D9 07 -> 90 26 D9 07), so the
     coprocessor runs the instruction itself; a type 6 site (NOP FWAIT)
     becomes INT 3Dh (CD 3D), which KERNEL handles even when WIN87EM is
     not loaded (int3d_handler);
   - without one, FIxRQQ is added to the word at the site and, for types
     1-3, FJxRQQ to the word one byte further: 9B D9 -> CD 35 (INT 34h +
     escape - D8h), 9B 3E D9 -> CD 3C 19 (INT 3Ch; the escape byte keeps
     its low 3 bits and gets the segment in its top 2: DS 00, SS 01, CS
     10, ES 11), 90 9B -> CD 3D. WIN87EM's emulator handles these; a
     program that does not import WIN87EM gets no emulator.
   Code is never patched back afterwards (observed in both cases).
   The record's additive flag does not matter and there are no chains
   (observed with tests/apps/tk10.c: a record without the flag whose site
   held the offset of another site patched only its own site, as a
   number: 04BCh became 04B1h with a coprocessor, 60EEh without). With a
   coprocessor the first byte is lowered by 0Bh (9Bh -> 90h). */
static void os_fixup(u16 sel, const ne_reloc FAR *rr, int have87)
{
    static const u16 fi[] = { NEFIX_FIARQQ, NEFIX_FISRQQ, NEFIX_FICRQQ,
                              NEFIX_FIERQQ, NEFIX_FIDRQQ, NEFIX_FIWRQQ };
    static const u16 fj[] = { NEFIX_FJARQQ, NEFIX_FJSRQQ, NEFIX_FJCRQQ };
    u8 FAR *p = MK_FP(sel, 0);
    u16 type = rr->t1, off = rr->offset;

    /* (within the selector, as patch: KRNL286's 64K segment is a block
       of 10010h, its selector's limit FFFFh) */
    /* (the bytes each case changes: one with a coprocessor, else a word,
       and for types 1-3 a word one byte further too; 3 for all skipped a
       type 4-6 fixup in a segment's last two bytes) */
    if (type < NEOSFIX_DS || type > NEOSFIX_W ||
        (u32)off + (have87 && type != NEOSFIX_W ? 1 : type <= NEOSFIX_CS ? 3 : 2) >
        (u32)sel_lim16(sel) + 1)
        return;
    if (have87 && type != NEOSFIX_W) {
        p[off] -= 0x0B;
    } else {
        *(u16 FAR *)(p + off) += fi[type - 1];
        if (type <= NEOSFIX_CS)
            *(u16 FAR *)(p + off + 1) += fj[type - 1];
    }
}

static int relocate_segment(module FAR *m, u16 fh, u16 i, u32 data_end)
{
    ne_reloc buf[32];
    u16 n, done = 0;
    int have87 = (get_winflags() & WF_80x87) != 0;

    if (!f_seek(fh, data_end) || !f_read(fh, &n, 2))
        return 0;
    while (done < n) {
        u16 k, batch = n - done > 32 ? 32 : n - done;
        if (!f_read(fh, buf, batch * sizeof(ne_reloc)))
            return 0;
        for (k = 0; k < batch; k++) {
            u16 tsel, toff;
            if ((buf[k].flags & NERF_TYPEMASK) == NERF_OSFIXUP)
                os_fixup(m->seg[i].sel, &buf[k], have87);
            else if (target(m, &buf[k], &tsel, &toff))
                patch(m->seg[i].sel, &buf[k], tsel, toff);
        }
        done += batch;
    }
    return 1;
}

/* Prologues of exported procedures. Observed on Windows 3.1: in a DLL,
   "mov ax, ds; nop" (8C D8 90) and "push ds; pop ax; nop" (1E 58 90) at
   an exported entry become "mov ax, DGROUP" (B8 and the DS selector); in a
   program they become three NOPs, so the AX a MakeProcInstance thunk
   loads is used. (Published descriptions, e.g. Pietrek's "Windows
   Internals", describe the same.)
   UNVERIFIED: entries that are not exported, and DLLs without DGROUP
   (left alone here). */
static void patch_prologues(module FAR *m, u16 only)
{
    ne_header FAR *h = NE_HDR(m);
    u16 t = m->ne_sel, b, last = 0, w = 0;
    u32 size = 0;
    int lib = (m->flags & NEF_LIBRARY) != 0;
    u16 dgroup = h->auto_data && h->auto_data <= m->seg_count
                 ? m->seg[h->auto_data - 1].sel : 0;

    if (lib && !dgroup)
        return;
    /* the in-memory entry table (mdb.c) */
    for (b = MDB_W(t, MDB_ENTRY); b; b = MDB_W(t, b + 4)) {
        u16 k, count = MDB_W(t, b + 2) - MDB_W(t, b);
        for (k = 0; k < count; k++) {
            const u8 FAR *e = MK_FP(t, b + 6 + 5 * k);
            u16 segno = e[2], off = *(const u16 FAR *)(e + 3);
            u8 FAR *c;
            if (e[0] == NEB_CONSTANT || !(e[1] & NEE_EXPORTED) ||
                segno < 1 || segno > m->seg_count || (only && segno != only) ||
                (MOD_SEG(m, segno - 1)->flags & NESEG_DATA))
                continue;
            if (segno != last) {        /* (once a segment: the second
                                           KERNEL audit, performance 16) */
                last = segno;
                size = (u32)sel_lim16(m->seg[segno - 1].sel) + 1;
            }
            if ((u32)off + 3 > size)
                continue;
            c = MK_FP(m->seg[segno - 1].sel, off);
            if (!((c[0] == 0x8C && c[1] == 0xD8 && c[2] == 0x90) ||
                  (c[0] == 0x1E && c[1] == 0x58 && c[2] == 0x90)))
                continue;
            /* a loaded code segment through a data alias (its selector
               cannot be written through: PatchCodeHandle) */
            if (only) {
                if (!w && (w = AllocCStoDSAlias(m->seg[segno - 1].sel)) == 0)
                    return;
                c = MK_FP(w, off);
            }
            if (lib) {
                c[0] = 0xB8;
                c[1] = (u8)dgroup;
                c[2] = (u8)(dgroup >> 8);
            } else {
                c[0] = c[1] = c[2] = 0x90;
            }
        }
    }
    if (w)
        FreeSelector(w);
}

/* PatchCodeHandle (kmisc2.c): the prologues of the segment whose
   selector is sel, as patch_prologues does at load. A self-loading
   program's loader calls it for the segments it loads: KERNEL patches
   none of a self-loading program's segments itself (observed on 3.1,
   TK78: an exported "push ds / pop ax / nop" in the loader segment and
   in one the loader loaded stayed so until PatchCodeHandle, which made
   both three NOPs; w16 patched them at load through their code
   selectors, a fault on a processor that checks: the second KERNEL
   audit, H2) */
void loader_patch_seg(u16 sel)
{
    module FAR *m = module_of(sel);
    u16 i;
    if (!m)
        return;
    for (i = 0; i < m->seg_count; i++)
        if (m->seg[i].sel && ((m->seg[i].sel ^ sel) & ~3u) == 0) {
            patch_prologues(m, i + 1);
            return;
        }
}

/* ---- loading and freeing ---- */

static void release(module FAR *m);
static u16 entry_ds(module FAR *m);

/* Usage counts (observed on Windows 3.1, tk5.c and tk15.c): loading a
   module, or another instance of a program, or LoadLibrary of a loaded
   DLL, adds one use to the module and to every DLL in its import
   closure, each once however many paths lead to it (a program importing
   TKDLL and TKDLB, where TKDLL imports TKDLB, gave 1 for both; a second
   instance 2 for both). Freeing takes one use from each, and the DLLs
   that reach 0 are freed (WEP first). Pietrek describes the same
   (IncExeUsage, DecExeUsage). KERNEL is counted too (observed under a
   booted 3.1, TK29: 11 at the shell, one more with every DLL loaded,
   whatever it imports), but never freed. */
static u16 walk_gen;            /* marks modules already counted */
static u16 load_depth;          /* nested load_file calls */
static u16 load_task;           /* the task the outermost one runs in */

static int unused_dll(module FAR *m);

/* task.c: task t ends. A task ended inside a load (a DLL's
   initialisation faulted, and the task ended after its Application
   Error box: TK85 case L) leaves its load unfinished; no DLL was freed
   from then on (sweep waits for the outermost load), where 3.1 went on
   freeing them (TK85 case W after L). The half-loaded DLLs (the only
   ones nobody uses between loads) stay, as on 3.1 (no NFY_DELMODULE
   for TK85L.DLL): marked as ending, the sweep leaves them */
static module FAR *sl_mod;              /* (below: self-loading programs) */

void loader_task_end(u16 t)
{
    module FAR *m;
    if (!load_depth || load_task != t)
        return;
    load_depth = 0;
    /* and the load's state: a program's list of DLLs to initialise
       stayed, and every later LoadLibrary put its DLL there, never
       initialised; the program's directory stayed in the search (a
       self-loading program whose BootApp faulted) */
    if (defer_sel)
        GlobalFree(defer_sel);
    defer_sel = 0;
    prog_dir_wanted = 0;
    prog_dir[0] = 0;
    sl_mod = NULL;
    load_base = 0;
    for (m = module_first; m; m = m->next)
        if (unused_dll(m))
            m->ending = 1;
}

static void closure_walk(module FAR *m, int delta)
{
    u16 i, n;
    module FAR *d;
    if (m->walk == walk_gen)
        return;
    m->walk = walk_gen;
    if (delta > 0)
        MOD_USAGE(m)++;
    else if (MOD_USAGE(m))
        MOD_USAGE(m)--;
    n = NE_HDR(m)->modref_count;
    for (i = 0; i < n; i++) {
        d = module_of(MOD_MODREF(m, i));
        if (d && (d->flags & NEF_LIBRARY))
            closure_walk(d, delta);
    }
}

static void uses(module FAR *m, int delta)
{
    if (!++walk_gen) {                  /* wrapped: clear every mark */
        module FAR *x;
        for (x = module_first; x; x = x->next)
            x->walk = 0;
        walk_gen = 1;
    }
    closure_walk(m, delta);
}

static void destroy(module FAR *m);
static void call_wep(module FAR *m, u16 why);

/* Free the DLLs nobody uses any more, importers first (the module list
   has a module before the modules it imports). Not while loading. A DLL
   whose WEP is running is left to the sweep that called it: a WEP that
   frees another library (FreeLibrary sweeps again) must not get its own
   WEP called a second time (observed, tests/apps/tk5.c: TKID's WEP freeing
   TKDLB runs once on 3.1; w16 recursed). UNVERIFIED: a WEP that loads its
   own DLL again; it stays, as it is in use. */
/* a DLL nobody uses any more, whose WEP has not run */
static int unused_dll(module FAR *m)
{
    return m != module_first && (m->flags & NEF_LIBRARY) && !MOD_USAGE(m) && !m->ending;
}

/* m imports another unused DLL: that one goes first. Observed on 3.1
   (TK62 "wep", Standard mode, KRNL286): TKWA imports TKWB; when both go
   at once, TKWB's WEP runs before TKWA's, whichever was loaded first.
   w16 went in the module list's order (KERNEL audit, H11). */
static int imports_unused(module FAR *m)
{
    u16 i, n = NE_HDR(m)->modref_count;
    module FAR *d;
    for (i = 0; i < n; i++) {
        d = module_of(MOD_MODREF(m, i));
        if (d && d != m && unused_dll(d))
            return 1;
    }
    return 0;
}

static void sweep(void)
{
    module FAR *m;
    int deep = 1;               /* 0: a cycle, take them in list order */
    int skipped = 0;            /* one was left for the DLLs it imports */
    if (load_depth)
        return;
    for (m = module_first; m; ) {
        if (unused_dll(m) && deep && imports_unused(m)) {
            skipped = 1;
            m = m->next;
            if (!m) {           /* every one imports another: a cycle */
                deep = 0;
                m = module_first;
            }
            continue;
        }
        if (unused_dll(m)) {
            m->ending = 1;
            /* not for a DLL whose initialisation never ran (one a
               program imports, the program's load or start having failed
               first; KERNEL audit, low). UNVERIFIED on 3.1 */
            if ((NE_HDR(m)->flags & MDBF_WEP) && m->lib_ran)
                call_wep(m, 0);
            if (MOD_USAGE(m)) {         /* loaded again by its WEP */
                m->ending = 0;
                m = m->next;
                continue;
            }
            module_signal(m->ne_sel, 0x80);     /* Pietrek: after WEP */
            destroy(m);
            m = module_first;
            deep = 1;
            skipped = 0;
            continue;
        }
        m = m->next;
        /* the end, with DLLs skipped and none freed: a cycle (also when
           a module in use followed them, which left the cycle loaded for
           good) */
        if (!m && deep && skipped) {
            deep = 0;
            m = module_first;
        }
    }
}

/* Free a module's memory (its imports: uses() and sweep()). */
static void destroy(module FAR *m)
{
    u16 i;
    th_delmodule(m);                    /* toolhelp.c: 65h, 52h each */
    mod_unlink(m);
    for (i = 0; i < m->seg_count; i++)
        if (m->seg[i].hnd)
            GlobalFree(m->seg[i].hnd);
    if (m->nonres_sel)
        GlobalFree(m->nonres_sel);
    if (m->ft_sel)
        GlobalFree(m->ft_sel);
    if (m->dg_snap)
        GlobalFree(m->dg_snap);
    if (m->ne_sel) {
        rsrc_free(m);
        /* and every other block the module owns (the table owns
           itself): a self-loading program's MyAlloc blocks that its
           segment table does not name, a DLL's GMEM_SHARE blocks
           (Pietrek: the module's memory goes with it; they stayed) */
        gfree_owner(m->ne_sel);
        GlobalFree(m->ne_sel);
    }
    GlobalFree(m->self);
}

extern u16 __cdecl wep_call(u16 cs, u16 ip, u16 ds, u16 di, u16 arg);
extern u16 wep_task;                            /* fault.c */

/* A DLL nobody uses any more gets its WEP called (observed on Windows
   3.1: with 0, WEP_FREE_DLL) before it is freed. */
static void call_wep(module FAR *m, u16 why)
{
    static const u8 wep[] = "\3WEP";
    u16 ord, sel, off;
    int is_const;

    if (mod_find_name(m, (const u8 FAR *)wep, &ord) &&
        module_entry(m, ord, &sel, &off, &is_const) && !is_const) {
        /* (a fault in it returns 0 here: fault.c, wep_task) */
        u16 was = wep_task;
        wep_task = cur_task ? cur_task : 0xFFFF;
        wep_call(sel, off, entry_ds(m), module_instance(m), why);
        wep_task = was;
    }
}

/**
 * @brief Windows ends: the WEP of every DLL still loaded, with 1
 *        (WEP_SYSTEM_EXIT), in the order they were loaded. Observed on
 *        Windows 3.1 (TK85 case O: DLLs a program left loaded, their WEPs
 *        after the shell's end, in both modes); w16 called none. Once: a WEP
 *        that ends Windows again does not start over.
 */
void loader_exit_weps(void)
{
    static u8 done;
    module FAR *m;
    if (done)
        return;
    done = 1;
    for (m = module_first; m; m = m->next)
        if (m != module_first && (m->flags & NEF_LIBRARY) && !m->ending && m->lib_ran &&
            (NE_HDR(m)->flags & MDBF_WEP)) {
            m->ending = 1;
            call_wep(m, 1);
        }
}

/* One use less of a DLL (FreeLibrary, FreeModule); KERNEL and programs
   stay (a program goes with its last instance, module_end_instance). */
static void release(module FAR *m)
{
    if (m == module_first || !(m->flags & NEF_LIBRARY))
        return;
    uses(m, -1);
    sweep();
}

static int is_pending(const char *name)
{
    u16 i;
    if (winboot_active)
        return 0;                       /* Windows' own modules are there */
    for (i = 0; pending_modules[i]; i++)
        if (kstricmp(pending_modules[i], name) == 0)
            return 1;
    return 0;
}

static module FAR *load_file(const char FAR *name, const char *ext, int program,
                             u16 *err);

/* A module another one imports from: shared if loaded, else loaded from
   NAME.DLL. *hmod is its hModule, or 0 for a module w16 does not have
   yet (pending_modules). Returns 0 with *err set on failure.
   Observed: NAME.EXE is not tried (TKUSEX.DLL, importing TKEXEM with only
   TKEXEM.EXE present, failed with 2). */
static int acquire_import(const char *name, u16 *hmod, u16 *err)
{
    module FAR *d = module_find(name);
    *hmod = 0;
    if (!d && is_pending(name))
        return 1;
    if (!d) {
        char logname[MODNAME_MAX + 5];
        u16 i;
        for (i = 0; name[i] && i < MODNAME_MAX; i++)
            logname[i] = name[i];
        kmemcpy(logname + i, ".DLL", 5);
        diag_load_start(logname);       /* observed: "SHELL.DLL" */
        d = load_file(name, ".DLL", 0, err);
        diag_load_end(logname, d ? 32 : *err);
        if (!d)
            return 0;
    }
    *hmod = d->ne_sel;
    return 1;
}

/* DS for a DLL's entry point and WEP: the DGROUP selector; for a DLL
   without DGROUP the hModule (observed at the entry point of TKNOD.DLL;
   UNVERIFIED for WEP). */
static u16 entry_ds(module FAR *m)
{
    u16 ad = NE_HDR(m)->auto_data;
    return ad && ad <= m->seg_count ? m->seg[ad - 1].sel : m->ne_sel;
}

static module FAR *load_fail(module FAR *m, const char FAR *path, const char *why)
{
    kdbg("w16: cannot load ");
    kdbg(path);
    kdbg(": ");
    kdbg(why);
    kdbg("\r\n");
    if (m)
        destroy(m);
    return NULL;
}

/* Append hmod to the deferred list; 0 if out of memory. */
static int defer_add(u16 hmod)
{
    u16 n = *(u16 FAR *)MK_FP(defer_sel, 0);
    /* (a fixed block: it may move, keeping its selector, when it cannot
       grow in place; without GMEM_MOVEABLE a program importing over 30
       DLLs failed to load: KERNEL audit, H13) */
    if ((u32)(n + 2) * 2 > gsize_of_sel(defer_sel) &&
        !GlobalReAlloc(defer_sel, (u32)(n + 2) * 2 + 64, GMEM_MOVEABLE))
        return 0;
    *(u16 FAR *)MK_FP(defer_sel, 2 + 2 * n) = hmod;
    *(u16 FAR *)MK_FP(defer_sel, 0) = n + 1;
    return 1;
}

/* Copy the DGROUP of a program just loaded, for its later instances;
   new_instance points its fixups to DGROUP itself at the new one
   (redo_self_fixups). Pietrek (LMPrevInstance): a later instance gets a
   DGROUP of its own, loaded as segments are. */
static int snapshot(module FAR *m)
{
    u16 ad = NE_HDR(m)->auto_data, sel;
    u32 n;
    if (!ad || ad > m->seg_count)
        return 1;
    /* KRNL286 sizes are odd multiples of 10h (arena and block together
       rounded to 20h): asking for the size rounded down to 20h gives the
       same size back; at most 64K is data */
    n = gsize_of_sel(m->seg[ad - 1].sel);
    /* (not below 20h: a 10h-byte DGROUP asked for 0 and failed) */
    if (!galloc(GMEM_FIXED, (n & ~0x1FUL) ? (n & ~0x1FUL) : n, m->ne_sel, &sel))
        return 0;
    if (n > 0x10000UL)
        n = 0x10000UL;
    m->dg_snap = sel;
    m->dg_snap_of = m->seg[ad - 1].sel;
    if (n > 0x8000UL) {
        kmemcpy(MK_FP(sel, 0), MK_FP(m->seg[ad - 1].sel, 0), 0x8000);
        kmemcpy(MK_FP(sel, 0x8000), MK_FP(m->seg[ad - 1].sel, 0x8000), (u16)(n - 0x8000UL));
    } else {
        kmemcpy(MK_FP(sel, 0), MK_FP(m->seg[ad - 1].sel, 0), (u16)n);
    }
    return 1;
}

static module FAR *load_body(const char FAR *name, const char *ext, int program,
                             u16 *err);

/* Load a module from its file (name searched as in open_search, ext
   appended), with the modules it imports from, and run a DLL's
   initialisation (or, for a program loaded for a new task, list them:
   last_libinit). Programs only if `program`. */
static module FAR *load_file(const char FAR *name, const char *ext, int program,
                             u16 *err)
{
    u16 saved = defer_sel;
    module FAR *m;
    /* a module that imports itself under another name loads its file
       again and again: out of memory instead of out of stack (KERNEL
       audit, H12; no working program nests imports this deep) */
    if (load_depth >= 32) {
        *err = LE_NOMEM;
        return NULL;
    }
    if (!load_depth++)
        load_task = cur_task;
    m = load_body(name, ext, program, err);
    load_depth--;
    if (defer_sel != saved) {
        if (m && *(u16 FAR *)MK_FP(defer_sel, 0))
            last_libinit = defer_sel;
        else
            GlobalFree(defer_sel);
        defer_sel = saved;
    }
    return m;
}

/* ---- self-loading programs ----
   A program whose header has flag 0800h loads its own segments (Windows
   3.1 SDK, Programmer's Reference Vol. 1 ch. 24, "Self-Loading Windows
   Applications"; Pietrek, Windows Internals ch. 3, BootApplication and
   LoadApplSegment): KERNEL loads segment 1 as usual, with its fixups;
   segment 1 begins with the loader data table: "A0" at 0, the program's
   BootApp at 4, LoadAppSeg at 8 and ExitProc at 18h, and KERNEL fills in
   MyAlloc at 10h, EntryAddrProc at 14h and SetOwner at 24h before it
   calls BootApp(hBlock, hFile) (hBlock: the module table, hFile: a DOS
   handle of the program's file). BootApp allocates the segments with
   MyAlloc, stores their handles in the module table's segment entries
   (offset 8 of each) and loads the PRELOAD ones with LoadAppSeg(hBlock,
   hFile, segment) (it returns the selector), which sets bits 1 and 2 of
   the entry's flags (allocated, loaded). Pietrek: 3.1 never calls
   ExitProc. w16 discards nothing and loads on no fault, so it calls
   LoadAppSeg itself after BootApp for every segment not loaded yet.
   Observed on Windows 3.1 (tests/apps/tk78.c, KRNL386, boot-test case
   selfload), and done so here:
   - the table's reserved slot 0Ch gets a far pointer too (Pietrek's
     fourth): KERNEL's THHOOK + 2 (pGlobalHeap, then hExeHead ...);
   - BootApp is called with DS = KERNEL's data segment, CX = ES = segment
     1's selector, DX = its handle; the file handle stands just past
     segment 1's relocation records; the module's usage count is 1; the
     other segments' entries have the file's flags without the privilege
     bits, code 4000h more and, if not discardable, 0400h (segment 1:
     4000h, allocated, loaded); the automatic data segment's minimum
     allocation is the file's (no heap or stack added);
   - BootApp's AX is LoadModule's result when below 32 (0 "insufficient
     memory", 2 "cannot find file", the rest UNVERIFIED): the load fails;
   - MyAlloc(flags, size, elem) returns the selector in AX and the handle
     in DX (the SDK has them the other way round); a code segment's
     selector is a code selector; for 0 bytes AX = 0, DX = a handle of a
     discarded block;
   - EntryAddrProc returns the address in DX:AX (0 for an entry whose
     segment is not loaded, FFFFh:value for a constant, as GetProcAddress)
     and leaves CX = AX | DX (ZF set for 0), ES = the module table, BX =
     the offset of the entry's 5-byte record in its entry table (3 more
     for a constant; BX unchanged for no entry). WinPlay3's and an MPEG
     player's Blinker loader said "BLINKER - Unknown relocation type"
     after w16's EntryAddrProc left these registers as its C code had
     them;
   - after BootApp, KERNEL has closed the file: LoadAppSeg for a segment
     still to load gets hFile FFFFh; when it returns 0, KERNEL opens the
     file and calls it again with that handle (at position 0), as Pietrek
     has it. 3.1 does this for the entry point's segment when the task
     starts (a test program that left it so failed to start on 3.1 with
     "insufficient memory": UNVERIFIED why); w16 for every segment, at
     once.
   Not done: GlobalFlags of MyAlloc's blocks (3.1: 0900h code, 0400h
   data, 4000h / 4900h discarded), the type of a reallocated discarded
   code segment (3.1 code at once, w16 once all are loaded). */
static module FAR *sl_mod;              /* the module BootApp is loading */
/* MyAlloc's blocks: handle and selector pairs, in a block that grows
   (there were 64 places: a program with more segments lost the rest) */
static u16 sl_tab, sl_cap, sl_n;
#define SL_HND(k) (*(u16 FAR *)MK_FP(sl_tab, 4 * (k)))
#define SL_SEL(k) (*(u16 FAR *)MK_FP(sl_tab, 4 * (k) + 2))

static int sl_room(void)
{
    u16 sel;
    if (sl_n < sl_cap)
        return 1;
    if (sl_cap + 64 > 0xFFF0u / 4)
        return 0;
    if (!sl_tab) {
        if (!galloc(GMEM_FIXED, (sl_cap + 64) * 4, 0, &sel))
            return 0;
        sl_tab = sel;
    } else if (!GlobalReAlloc(sl_tab, (u32)(sl_cap + 64) * 4, GMEM_MOVEABLE)) {
        return 0;               /* (a fixed block: it keeps its selector) */
    }
    sl_cap += 64;
    return 1;
}

/* BootApp and LoadAppSeg: the far Pascal procedure cs:ip with up to 3
   word arguments, DS = KERNEL's, CX = ES = sel1 and DX = hnd1; returns
   DX:AX (kentry.asm) */
extern u32 __cdecl sl_call(u16 cs, u16 ip, u16 sel1, u16 hnd1, u16 nargs,
                           u16 a0, u16 a1, u16 a2);
extern void __far sl_entryaddr(void);   /* kentry.asm: EntryAddrProc */
#pragma aux sl_entryaddr "*"
extern u16 thhook_w[];                  /* toolhelp.c: THHOOK */
#pragma aux thhook_w "THHOOK"

/* the selector for a handle the program stored in the module table */
static u16 sl_selector(u16 v)
{
    u16 k, s;
    for (k = 0; k < sl_n; k++)
        if (SL_HND(k) == v || SL_SEL(k) == v)
            return SL_SEL(k);
    s = (u16)(GlobalHandle(v) >> 16);
    return s;                           /* (0: discarded, not loaded) */
}

/* the segment handles the program stored in the module table into seg[]
   (a handle MyAlloc gave for 0 bytes, reallocated by the program: its
   selector through GlobalHandle; w16 jumped to the handle) */
static void sl_sync(module FAR *m)
{
    u16 i, k;
    for (i = 0; i < m->seg_count; i++) {
        u16 v = MOD_SEGHND(m, i);
        if (!v)
            continue;
        m->seg[i].hnd = v;
        m->seg[i].sel = sl_selector(v);
        for (k = 0; k < sl_n; k++)
            if (SL_SEL(k) == v)
                m->seg[i].hnd = SL_HND(k);
    }
}

/* with [w16] int21log=1: the loader-table calls (debuglog) */
static void sl_trace(const char *what, u16 a, u16 b, u16 c, u16 d, u16 e)
{
    extern u16 __cdecl i21_log;
    static const char hx[] = "0123456789ABCDEF";
    char t[40];
    u16 n = 0, k, j, v;
    if (!i21_log)
        return;
    for (k = 0; k < 5; k++) {
        v = k == 0 ? a : k == 1 ? b : k == 2 ? c : k == 3 ? d : e;
        for (j = 0; j < 4; j++)
            t[n++] = hx[(v >> (12 - 4 * j)) & 15];
        t[n++] = ' ';
    }
    t[n++] = '\r';
    t[n++] = '\n';
    t[n] = 0;
    kdbg_file(what);
    kdbg_file(t);
}

/* MyAlloc (table 10h): memory for a segment of wSize << wElem bytes:
   the selector in AX, the handle in DX (observed); for 0 bytes only a
   handle (a discarded block), AX = 0. WinPlay3's installer asks for 0
   bytes and gives the segment its memory with GlobalReAlloc. */
static u32 KAPI sl_myalloc(u16 flags, u16 size, u16 elem)
{
    u32 n = elem < 16 ? (u32)size << elem : 0;
    u16 h, sel;
    if (n > 0x10000UL)
        n = 0x10000UL;
    h = galloc((flags & NESEG_MOVABLE) || !n ? GMEM_MOVEABLE : GMEM_FIXED, n,
               sl_mod ? sl_mod->ne_sel : 0, &sel);
    if (!h)
        return 0;
    if (!n) {
        sl_trace("MyAlloc flags size elem hnd (handle only): ", flags, size, elem, h, 0);
        return (u32)h << 16;
    }
    if (!(flags & NESEG_DATA))
        gset_code(sel);
    if (sl_room()) {
        SL_HND(sl_n) = h;
        SL_SEL(sl_n) = sel;
        sl_n++;
    }
    sl_trace("MyAlloc flags size elem hnd sel: ", flags, size, elem, h, sel);
    return ((u32)h << 16) | sel;
}

/* EntryAddrProc (table 14h), its C half (kentry.asm sl_entryaddr sets
   BX, CX, ES and the flags): the far address of entry wEntryNo; *rec
   gets the offset of its record in the module table (+3 for a
   constant), untouched when there is none */
u32 __cdecl __far sl_entry_c(u16 hblock, u16 entry, u16 FAR *rec)
{
    module FAR *m = module_of(hblock);
    u16 sel, off, t, b;
    int is_const;
    if (!m)
        return 0;
    /* (a self-loading module's table only, which its loader writes, also
       after BootApp: the others are w16's, and were rewritten and
       scanned for every entry asked for) */
    if (m->flags & NEF_SELFLOAD)
        sl_sync(m);
    if (!module_entry(m, entry, &sel, &off, &is_const))
        sel = off = 0;
    else if (is_const)
        sel = 0xFFFF;
    else if (!sel)
        off = 0;
    else if (trace_wanted(m->name, entry))
        thunk_trace(m->name, entry, &sel, &off);   /* [w16] trace=: a
                                    self-loader's imports (Acrobat Reader) */
    t = m->ne_sel;
    for (b = MDB_W(t, MDB_ENTRY); b; b = MDB_W(t, b + 4))
        if (entry > MDB_W(t, b) && entry <= MDB_W(t, b + 2)) {
            u16 r = b + 6 + 5 * (entry - MDB_W(t, b) - 1);
            *rec = is_const ? r + 3 : r;
            break;
        }
    sl_trace("EntryAddrProc block entry sel off: ", hblock, entry, sel, off, 0);
    return ((u32)sel << 16) | off;
}

/* SetOwner (table 24h) */
static void KAPI sl_setowner(u16 h, u16 owner)
{
    sl_trace("SetOwner h owner: ", h, owner, 0, 0, 0);
    FarSetOwner(h, owner);
}

/* with [w16] int21log=1: each segment after BootApp (debuglog) */
static void sl_note(module FAR *m, u16 i, u16 ret)
{
    extern u16 __cdecl i21_log;
    static const char hx[] = "0123456789ABCDEF";
    char b[48];
    u16 n = 0, k, j, v;
    if (!i21_log)
        return;
    for (k = 0; k < 5; k++) {
        v = k == 0 ? i + 1 : k == 1 ? MOD_SEG(m, i)->flags : k == 2 ? MOD_SEGHND(m, i) :
            k == 3 ? m->seg[i].sel : ret;
        for (j = 0; j < 4; j++)
            b[n++] = hx[(v >> (12 - 4 * j)) & 15];
        b[n++] = ' ';
    }
    b[n++] = '\r';
    b[n++] = '\n';
    b[n] = 0;
    kdbg_file("selfload seg flags hnd sel ret: ");
    kdbg_file(b);
}

/* Run the program's BootApp, then LoadAppSeg for each segment it left.
   Returns 1 when loaded, else 0 with LoadModule's error in *e (BootApp's
   AX below 32, or LE_BADFORMAT). */
static int boot_app(module FAR *m, u16 *e)
{
    u8 FAR *t = MK_FP(m->seg[0].sel, 0);
    const ne_segment FAR *s1 = MOD_SEG(m, 0);
    u16 fh, err, i, hb = m->ne_sel, ret, use, sel1 = m->seg[0].sel, hnd1 = m->seg[0].hnd;
    u32 boot, load, pos;
    module FAR *outer = sl_mod;
    u16 shift = NE_HDR(m)->align_shift ? NE_HDR(m)->align_shift : 9;

    if (gsize_of_sel(m->seg[0].sel) < 0x28 || t[0] != 'A' || t[1] != '0')
        return *e = LE_BADFORMAT, 0;
    *(u32 FAR *)(t + 0x0C) = (u32)(void __far *)&thhook_w[1];
    *(u32 FAR *)(t + 0x10) = (u32)(void __far *)sl_myalloc;
    *(u32 FAR *)(t + 0x14) = (u32)(void __far *)sl_entryaddr;
    *(u32 FAR *)(t + 0x24) = (u32)(void __far *)sl_setowner;
    boot = *(u32 FAR *)(t + 4);
    load = *(u32 FAR *)(t + 8);
    if (!(s1->flags & NESEG_DATA))
        gset_code(m->seg[0].sel);
    if (!f_open(m->path, &fh, &err))
        return *e = LE_BADFORMAT, 0;
    /* the handle just past segment 1 and its relocation records */
    pos = ((u32)s1->sector << shift) + (s1->file_len ? s1->file_len : 0x10000UL);
    if (s1->flags & NESEG_RELOCS) {
        u16 cnt = 0;
        if (f_seek(fh, pos) && f_read(fh, &cnt, 2))
            pos += 2 + 8 * (u32)cnt;
    }
    f_seek(fh, pos);
    thhook_sync();
    /* (the selectors MyAlloc gave the programs before: their handles
       may be another block's by now; a nested BootApp keeps the outer
       one's: the second KERNEL audit, medium 7) */
    if (!outer)
        sl_n = 0;
    sl_mod = m;
    use = MOD_USAGE(m);
    MOD_USAGE(m) = 1;
    ret = (u16)sl_call((u16)(boot >> 16), (u16)boot, sel1, hnd1, 2, hb, fh, 0);
    MOD_USAGE(m) = use;
    f_close(fh);
    sl_sync(m);
    if (ret < 32) {
        sl_mod = outer;
        return *e = ret, 0;
    }
    for (i = 1; i < m->seg_count; i++) {
        u16 sel = 0;
        if (!(MOD_SEG(m, i)->flags & NESEG_LOADED) || !m->seg[i].sel) {
            sel = (u16)sl_call((u16)(load >> 16), (u16)load, sel1, hnd1, 3, hb, 0xFFFF, i + 1);
            if (!sel && f_open(m->path, &fh, &err)) {
                sel = (u16)sl_call((u16)(load >> 16), (u16)load, sel1, hnd1, 3, hb, fh, i + 1);
                f_close(fh);
            }
            sl_sync(m);
            if (!m->seg[i].sel && sel)
                m->seg[i].hnd = m->seg[i].sel = sel;
        }
        sl_note(m, i, sel);
        if (!m->seg[i].sel) {
            sl_mod = outer;
            return *e = LE_BADFORMAT, 0;
        }
    }
    sl_mod = outer;
    return 1;
}

/* a name with a character below 20h: no DOS file has one, and Windows
   3.1's LoadLibrary returned 2 for one without its "Cannot find" box
   (TK94 LoadLibraryCtl, "\x1B\x01": the first bytes OpenFile leaves in
   an OFSTRUCT) */
static int ctl_name(const char FAR *name)
{
    for (; *name; name++)
        if ((u8)*name < 0x20)
            return 1;
    return 0;
}

static module FAR *load_body(const char FAR *name, const char *ext, int program,
                             u16 *err)
{
    char path[DOS_PATHMAX];
    u8 mz[64];
    ne_header h;
    u32 ne_base;
    u16 fh, i, shift, sel, ne_len;
    module FAR *m;

    if (!open_search(name, ext, path, &fh, err)) {
        /* a library (LoadLibrary, or a module a program or DLL imports
           from), not a program: KERNEL's "File Error" box (kmisc2.c) */
        if (!program && (*err == LE_NOTFOUND || *err == LE_NOPATH) && !ctl_name(name))
            file_error_box(name, ext);
        return NULL;
    }
    h.magic = 0;
    if (!f_read(fh, mz, sizeof mz) || *(u16 *)mz != MZ_MAGIC ||
        (ne_base = *(u32 *)(mz + MZ_LFANEW_OFF)) == 0 ||
        !f_seek(fh, ne_base) || !f_read(fh, &h, sizeof h) || h.magic != NE_MAGIC) {
        f_close(fh);
        *err = LE_BADFORMAT;
        if (load_depth == load_base + 1) {
            last_not_ne = 1;
            /* "PE\0\0" where the NE header would be: a 32-bit Windows
               program (the published PE format) */
            last_pe = h.magic == PE_MAGIC && ((u16 *)&h)[1] == 0;
        }
        return NULL;
    }
    /* another system's NE file. Observed on Windows 3.1 (TK69, KRNL386,
       Standard mode): LoadModule of a copy of a Windows program whose
       target system (NE 36h) is 1 (OS/2) gives 12, also with an expected
       version of 0 (OS/2 1.x); 3 gives 13; 4 and 5 give 14; 0 loads it as
       2 does. UNVERIFIED: the values above 5 (taken as 4 and 5). Before,
       w16 loaded such a file as a Windows module. */
    /* Pietrek (LoadExeHeader): a file whose linker marked errors in the
       image (flag 2000h), or older than the first linker that made NE
       files (version 4), is not loaded. Observed on 3.1 (TK86 "nehdr",
       KRNL386): 11 for both; w16 loaded them (the second KERNEL audit,
       low 7). (A compressed "SZDD" file gives 11 there too, as here,
       not Pietrek's 19.) */
    if ((h.flags & 0x2000) || h.linker_ver < 4) {
        f_close(fh);
        *err = LE_BADEXE;
        return NULL;
    }
    if (h.target_os != NEOS_WINDOWS && h.target_os != 0) {
        f_close(fh);
        *err = h.target_os == NEOS_OS2 ? LE_OS2 : h.target_os == NEOS_DOS4 ? LE_DOS4 : LE_UNKNOWNEXE;
        return NULL;
    }
    if (!(h.flags & NEF_LIBRARY) && !program) {
        f_close(fh);
        *err = LE_PROGRAM;
        return NULL;
    }
    /* the program's directory, for the DLLs it imports (prog_dir) */
    if (!(h.flags & NEF_LIBRARY) && load_depth == 1 && prog_dir_wanted)
        dir_of(prog_dir, path);
    if (!(h.flags & NEF_LIBRARY) && cur_task) {
        u16 dsel;
        if (!galloc(GMEM_FIXED, 64, 0, &dsel)) {
            f_close(fh);
            *err = LE_NOMEM;
            return NULL;
        }
        defer_sel = dsel;
    }
    *err = LE_BADFORMAT;
    /* the tables in their order, inside what is read below: a file whose
       offsets wrap past 64K or run backwards had the table copies read
       past the block (KERNEL audit, H9); it is a bad format instead
       (UNVERIFIED: 3.1's code for such a file) */
    if ((u32)h.entry_off + h.entry_len > 0xFFF0UL || h.seg_off < sizeof h ||
        (u32)h.seg_off + (u32)h.seg_count * sizeof(ne_segment) > h.rsrc_off ||
        h.resname_off < h.rsrc_off || h.modref_off < h.resname_off ||
        (u32)h.modref_off + 2UL * h.modref_count > h.impname_off ||
        h.entry_off < h.impname_off || h.align_shift > 16) {
        f_close(fh);
        return NULL;
    }
    /* observed on 3.1 (TK66 "entries", KRNL386 in Standard and 386
       Enhanced mode): LoadLibrary of TKENT2.DLL, whose entry table is
       8D02h bytes (12000 entries), gives 10, no box; KRNL286 ended
       Windows there. w16 gave 8 (KERNEL audit, C5). UNVERIFIED: where
       the limit lies between 5DC2h (TKEA.DLL, 8000 entries: 3.1 ended
       Windows in all three runs; w16 loads it) and 8D02h; w16 takes
       8000h */
    /* a self-loading file without segment 1, its loader: it was taken
       from the next table */
    if ((h.flags & NEF_SELFLOAD) && !h.seg_count) {
        f_close(fh);
        return NULL;
    }
    if (h.entry_len >= 0x8000u) {
        f_close(fh);
        *err = LE_BIGENTRY;
        return NULL;
    }
    ne_len = h.entry_off + h.entry_len;
    *err = LE_NOMEM;
    m = mod_new(h.seg_count);
    if (!m) {
        f_close(fh);
        return NULL;
    }
    m->flags = h.flags;
    if (!galloc(GMEM_FIXED, ne_len, 0, &sel)) {
        f_close(fh);
        return load_fail(m, path, "out of memory");
    }
    m->ft_sel = sel;
    *err = LE_BADFORMAT;
    if (!f_seek(fh, ne_base) || !f_read(fh, MK_FP(sel, 0), ne_len)) {
        f_close(fh);
        return load_fail(m, path, "cannot read module tables");
    }
    mod_set_path(m, path);
    {
        regs16 r;                       /* the file's date and time */
        r.ax = 0x5700;
        r.bx = fh;
        r.ds = r.es = 0;
        if (dos21(&r))
            r.cx = r.dx = 0;
        m->ne_sel = mdb_build(MK_FP(m->ft_sel, 0), m->path, r.dx, r.cx, 0);
    }
    if (!m->ne_sel) {
        f_close(fh);
        *err = LE_NOMEM;
        return load_fail(m, path, "out of memory");
    }
    mod_set_name(m);
    /* Pietrek (LoadExeHeader): a program's stack is made at least 5K, a
       heap under 100 bytes (but not 0) 100. Observed (tests/apps/tk16.c,
       TK16S linked with 400h and 20h): the module table, and BX and CX
       at the program's entry, say 1400h and 64h (KERNEL audit #11) */
    if (!(h.flags & NEF_LIBRARY) && h.stack_size < 0x1400)
        h.stack_size = 0x1400;
    if (h.heap_size && h.heap_size < 100)
        h.heap_size = 100;
    NE_HDR(m)->stack_size = h.stack_size;
    NE_HDR(m)->heap_size = h.heap_size;
    /* Pietrek (LoadExeHeader): an expected Windows version of 0 is taken
       as 2.01 (a missing-functionality item of the KERNEL audit).
       UNVERIFIED by a probe: on 3.1 the probe stopped where it started
       such a program (TK16A with 3Eh set to 0), no further output */
    if (!NE_HDR(m)->expver)
        NE_HDR(m)->expver = 0x0201;

    /* A file read here is a module of its own even when a module of the
       same name is loaded: the module names are compared only before the
       file is opened (find_loaded). Observed on 3.1: a copy of a running
       program under another file name (tests/apps/tk16.c, "renamed": its
       own DGROUP, hPrevInstance 0, the first one's usage still 1), and a
       library TKFD.DLL whose module is called TKFC loaded while module
       TKFC (from TKFB.DLL) is (tests/apps/tk60.c: two modules TKFC, each
       used once; GetModuleHandle("TKFC") then finds the first). */
    mod_link(m);

    if (h.nonres_len) {
        if (!galloc(GMEM_FIXED, h.nonres_len + 1UL, 0, &sel)) {
            f_close(fh);
            *err = LE_NOMEM;
            return load_fail(m, path, "out of memory");
        }
        m->nonres_sel = sel;
        if (!f_seek(fh, h.nonres_off) || !f_read(fh, MK_FP(sel, 0), h.nonres_len)) {
            f_close(fh);
            return load_fail(m, path, "cannot read the non-resident names");
        }
    }

    /* allocate and read every segment */
    shift = h.align_shift ? h.align_shift : 9;
    for (i = 0; i < h.seg_count; i++) {
        ne_segment FAR *s = MOD_SEG(m, i);
        u32 size = s->min_alloc ? s->min_alloc : 0x10000UL;
        u32 flen = s->sector ? (s->file_len ? s->file_len : 0x10000UL) : 0;
        if (flen > size)
            size = flen;
        if (i + 1 == h.auto_data) {
            /* DGROUP stays one selector, below 64K (Pietrek: the local
               heap keeps "the DGROUP below 64K"; local.c SEG_MAX). A full
               64K would be two selector tiles, and a local heap grown in
               it would move to new selectors. UNVERIFIED: 3.1's size for
               data, heap and stack that add up to 64K or more */
            size += (u32)h.heap_size + h.stack_size;
            if (size > 0xFFF0UL)
                size = 0xFFF0UL;
            /* but never less than its data in the file: observed on 3.1
               (TK62 "bigdg", both kernels), a DLL whose DGROUP holds
               FFF8h bytes of data loads; w16 read them past an FFF0h
               segment (KERNEL audit, H7) */
            if (size < flen)
                size = flen;
        }
        if ((h.flags & NEF_SELFLOAD) && i) {
            /* BootApp allocates and loads it (boot_app). Observed (TK78):
               the file's flags without the privilege bits, code 4000h
               more and 0400h if not discardable; the automatic data
               segment's minimum allocation stays the file's */
            m->seg[i].hnd = m->seg[i].sel = 0;
            MOD_SEGHND(m, i) = 0;
            s->flags &= ~(NESEG_DPL | NESEG_ALLOCED | NESEG_LOADED);
            if (!(s->flags & NESEG_DATA))
                s->flags |= (s->flags & NESEG_DISCARD) ? 0x4000 : 0x4400;
            if (i + 1 == h.auto_data)
                m->dg_min = s->min_alloc;
            continue;
        }
        /* observed (KRNL286, tests/apps/tk11.c): a program's fixed
           segments are loaded moveable (even handles, hInstance = DS &
           ~1). UNVERIFIED: a DLL's fixed segments stay fixed. */
        m->seg[i].hnd = galloc(((s->flags & NESEG_MOVABLE) || !(h.flags & NEF_LIBRARY) ?
                                GMEM_MOVEABLE : GMEM_FIXED) |
                               (i + 1 == h.auto_data ? GA_REQ_DGROUP : 0),
                               size, m->ne_sel, &sel);
        m->seg[i].sel = sel;
        if (!m->seg[i].hnd) {
            f_close(fh);
            *err = LE_NOMEM;
            return load_fail(m, path, "out of memory");
        }
        /* in the module table: the handle, and the flags of a loaded
           segment. Observed with GetCodeInfo (TK25): a DLL's fixed code
           segment stays fixed (USER's first: file 0D40h, loaded C146h);
           the DPL bits go; a DLL's segments get 8000h, code segments
           4000h, a program's code 0400h too (program code 0D40h ->
           4556h, program data 0D41h -> 0157h, SHELL's code 1D50h ->
           D156h, SHELL's data -> 8077h). UNVERIFIED: what those bits
           mean, other kinds of segments. */
        MOD_SEGHND(m, i) = m->seg[i].hnd;
        s->flags = (s->flags & ~NESEG_DPL) | NESEG_ALLOCED | NESEG_LOADED |
                   (((s->flags & NESEG_MOVABLE) || !(h.flags & NEF_LIBRARY)) ? NESEG_MOVABLE : 0);
        if (h.flags & NEF_LIBRARY)
            s->flags |= 0x8000;
        if (!(s->flags & NESEG_DATA))   /* (a self-loader's segment 1:
                                           4000h only, TK78) */
            s->flags |= (h.flags & (NEF_LIBRARY | NEF_SELFLOAD)) ? 0x4000 : 0x4400;
        /* observed (TK25): the automatic data segment's minimum
           allocation includes the local heap and the stack */
        if (i + 1 == h.auto_data) {
            m->dg_min = s->min_alloc;
            if (size < 0x10000UL)
                s->min_alloc = (u16)size;
        }
        if (flen && !f_read_seg(fh, (u32)s->sector << shift, sel, flen, size,
                                (s->flags & NESEG_ITERATED) != 0)) {
            f_close(fh);
            return load_fail(m, path, "cannot read segment");
        }
    }
    f_close(fh);

    /* the modules it imports from (observed: loaded, and initialised,
       before the module itself; one that is missing fails the load with
       2 and nothing stays loaded); their hModules go to the module
       reference table */
    for (i = 0; i < h.modref_count; i++) {
        char dname[MODNAME_MAX + 1];
        pstr_to_c(modref_name(m, i + 1), dname, sizeof dname);
        if (!acquire_import(dname, &sel, err)) {
            destroy(m);
            return NULL;
        }
        MOD_MODREF(m, i) = sel;
    }

    /* relocations: all segments are writable data selectors until now */
    *err = LE_BADFORMAT;
    /* (by the full path recorded: the DLLs' initialisation just run may
       have changed the current directory a relative path depends on) */
    if (!f_open(m->path[0] ? m->path : path, &fh, err))
        return load_fail(m, path, "cannot reopen");
    for (i = 0; i < ((h.flags & NEF_SELFLOAD) ? 1 : h.seg_count); i++) {
        const ne_segment FAR *s = MOD_SEG(m, i);
        if ((s->flags & NESEG_RELOCS) && s->sector) {
            u32 flen = s->file_len ? s->file_len : 0x10000UL;
            if (!relocate_segment(m, fh, i, ((u32)s->sector << shift) + flen)) {
                f_close(fh);
                *err = LE_BADFORMAT;
                return load_fail(m, path, "bad relocation data");
            }
        }
    }
    f_close(fh);
    GlobalFree(m->ft_sel);
    m->ft_sel = 0;
    if ((h.flags & NEF_SELFLOAD) && !boot_app(m, err))
        return load_fail(m, path, "the program's BootApp failed");
    if (!(h.flags & NEF_LIBRARY) && !snapshot(m)) {
        *err = LE_NOMEM;
        return load_fail(m, path, "out of memory");
    }
    if (!(h.flags & NEF_SELFLOAD))      /* (its loader's: PatchCodeHandle) */
        patch_prologues(m, 0);
    for (i = (h.flags & NEF_SELFLOAD) ? 1 : 0; i < h.seg_count; i++)
        if (!(MOD_SEG(m, i)->flags & NESEG_DATA))
            gset_code(m->seg[i].sel);
    th_loadsegs(m);                     /* toolhelp.c: 50h each */
    rsrc_init(m);

    /* A DLL's initialisation, on the caller's stack. Observed on Windows
       3.1 at the entry point: AX = 1, CX = heap size, DX = DS = the DGROUP
       selector, DI = hInstance (DS & ~1), SI = 0, ES = 0; DS:0000-000F all
       zero and no local heap yet (the DLL makes it, LocalInit); returning
       0 makes LoadLibrary return 0, and the DLL's WEP runs before it is
       freed. A DLL without DGROUP gets DS = DX = DI = its hModule.
       UNVERIFIED: WEP's argument after a failed initialisation (0 here). */
    if (h.flags & NEF_LIBRARY) {
        NE_HDR(m)->flags |= MDBF_WEP;   /* observed on DLLs (table 0Ch) */
        module_signal(m->ne_sel, 0x40); /* Pietrek: before its init */
        /* its initialisation runs now (or there is none); a deferred one
           sets lib_ran when it runs (module_init_dll) */
        if (!(h.cs && h.cs <= h.seg_count && defer_sel))
            m->lib_ran = 1;
    }
    if ((h.flags & NEF_LIBRARY) && !(h.cs && h.cs <= h.seg_count && defer_sel))
        th_startdll(m, h.cs && h.cs <= h.seg_count ? m->seg[h.cs - 1].sel : 0,
                    h.cs && h.cs <= h.seg_count ? h.ip : 0);   /* 64h */
    if ((h.flags & NEF_LIBRARY) && h.cs && h.cs <= h.seg_count && defer_sel) {
        if (!defer_add(m->ne_sel)) {
            *err = LE_NOMEM;
            module_signal(m->ne_sel, 0x80);     /* (USER was told of */
            destroy(m);                         /* it: audit, medium 10) */
            return NULL;
        }
    } else if ((h.flags & NEF_LIBRARY) && h.cs && h.cs <= h.seg_count) {
        if (!mod_call(m->seg[h.cs - 1].sel, h.ip, entry_ds(m), h.heap_size,
                      module_instance(m), 0, m->ne_sel)) {     /* (arg: hModule, kentry.asm) */
            *err = LE_FAILED;
            call_wep(m, 0);
            module_signal(m->ne_sel, 0x80);     /* Pietrek: after WEP, as
                                                   sweep (audit, medium 10) */
            destroy(m);
            return NULL;
        }
    }
    *err = 0;
    return m;
}

/* LoadLibrary / LoadModule (and WinExec). Observed on Windows 3.1: a
   loaded module is found by MAKELP(0, hModule), or by name whatever the
   path (even C:\TKNODIR\TKDLB.DLL, a directory that does not exist); then
   its usage count goes up and nothing is read. By name (tests/apps/
   tk60.c, KRNL286 and KRNL386, both modes): first by file name as
   module_find_file (with module TKFB loaded from TKFA.DLL, "TKFA.DLL"
   and "TKFA.DLLX" find it; with TKFN loaded, "TKFNX" and "TKFN.DLL" find
   that rather than a module named TKFN), then the base name (the last
   component up to its first dot) as a module name (with only TKFA.DLL
   loaded, "C:\TKMN\TKFB.DLL", "TKFB.EXE" and "C:\X\TKFB" find module
   TKFB and TKFB.DLL is not read), as Pietrek describes (LMAlreadyLoaded:
   FindExeFile, then FindExeInfo). */
static module FAR *find_loaded(const char FAR *name)
{
    char base[MODNAME_MAX + 1];
    module FAR *m;
    if (!FP_SEG(name))
        return module_of(FP_OFF(name));
    m = module_find_file(name);
    if (!m && mod_base_name(name, base))
        m = module_find((const char FAR *)base);
    return m;
}

static module FAR *acquire(const char FAR *name, u16 *err)
{
    module FAR *m;

    m = find_loaded(name);
    if (m) {
        if (!(m->flags & NEF_LIBRARY) && m != module_first) {
            *err = LE_PROGRAM;          /* observed, also while it runs */
            return NULL;
        }
        uses(m, 1);
        return m;
    }
    if (!FP_SEG(name)) {
        *err = LE_NOTFOUND;             /* UNVERIFIED */
        return NULL;
    }
    m = load_file(name, NULL, 0, err);
    if (m)
        uses(m, 1);
    sweep();                            /* what a failed load left */
    return m;
}

/* the same, while a task is current (the boot task): *libinit gets the
   list of DLLs the program's InitTask is to initialise (for task_create) */
module FAR *module_load_program_init(const char FAR *path, u16 *err, u16 *libinit)
{
    module FAR *m;
    last_libinit = 0;
    m = load_file(path, NULL, 1, err);
    *libinit = last_libinit;
    last_libinit = 0;
    if (m)
        uses(m, 1);
    sweep();
    return m;
}

module FAR *module_load_program(const char FAR *path, u16 *err)
{
    module FAR *m = load_file(path, NULL, 1, err);
    if (m)
        uses(m, 1);
    sweep();
    return m;
}

/* ---- API ---- */

/* Observed: the hInstance (module_instance) or an error below 32: 2 file
   not found (also when a module it imports is missing), 3 path not
   found, 20 not an NE file (a text file, an MZ file without NE header),
   0 when its initialisation returns 0. */
/* An empty name. Observed on Windows 3.1 (tests/apps/tk60.c, KRNL286 and
   KRNL386, both modes): LoadLibrary("") and LoadModule("") give 2 and
   write the word 2 at the string's offset 2 (bytes 2 and 3; as OpenFile
   sets an OFSTRUCT's nErrCode), the caller's bytes past its NUL;
   GetModuleHandle("") writes nothing. */
static u32 name_room(const char FAR *p, int write);

extern u32 ptr_room(const void FAR *p, int write);      /* kmisc.c */

static int empty_name(const char FAR *name)
{
    /* (a name that cannot be read is not read: LoadModule's came here
       unchecked and faulted in KERNEL; the load then refuses it, 2.
       UNVERIFIED what 3.1's LoadModule gives) */
    if (!FP_SEG(name) || !ptr_room(name, 0) || name[0])
        return 0;
    /* (only where the word can be written: "" in a segment's last bytes
       or a code segment ended the task on 3.1, TK94; w16 goes on) */
    if (name_room(name, 1) >= 4)
        *(u16 FAR *)(name + 2) = LE_NOTFOUND;
    return 1;
}

/* LoadLibrary is LoadModule with the parameter block -1 (Pietrek,
   Windows Internals, ch. 3), through LoadModule's exported entry
   (kentry.asm KLOADMODULE), as programs that hook LoadModule expect
   (ARCHITECTURE.md 11.13); the boot's loads come here too (winboot.c
   boot_load: 3.1's LoadNewExe calls LoadModule, Pietrek ch. 1) */
extern void __far KLOADMODULE(void);
#pragma aux KLOADMODULE "*"
typedef u16 (__far __pascal *lm_entry)(const char FAR *name, void FAR *params);

u16 KAPI LoadLibrary(const char FAR *name)                     /* KERNEL.95 */
{
    return ((lm_entry)KLOADMODULE)(name, (void FAR *)-1L);
}

extern int ptr_dead(const void FAR *p);                 /* kmisc.c */
extern u32 ptr_room(const void FAR *p, int write);      /* kmisc.c */
static u32 name_room(const char FAR *p, int write)
{
    return ptr_room(p, write);
}

static u16 load_library(const char FAR *name)
{
    u16 err, r;
    u32 room, i;
    module FAR *m;
    /* Observed (TK94, 3.1 both kernels): NULL and a freed or not-present
       name give 0 (3.1 recovers the fault through its "__GP" table); a
       name past its segment's limit gave 2. A name that runs past the
       limit with no NUL ended the task on 3.1: w16 gives 2 there too. */
    if ((!FP_SEG(name) && !FP_OFF(name)) || ptr_dead(name))
        return 0;
    if (!FP_SEG(name))                  /* MAKELP(0, hModule): by handle */
        goto by_handle;
    room = ptr_room(name, 0);
    for (i = 0; i < room && name[i]; i++)
        ;
    if (i == room)
        return LE_NOTFOUND;
by_handle:
    if (empty_name(name))
        return LE_NOTFOUND;
    if (FP_SEG(name))
        diag_load_start(name);
    m = acquire(name, &err);
    r = m ? module_instance(m) : err;
    if (FP_SEG(name))
        diag_load_end(name, r < 32 ? r : 32);
    return r;
}

/* Observed: one use less (hInstance or hModule); at 0 the DLL's WEP runs
   and it is unloaded (GetModuleHandle gives 0 afterwards). */
void KAPI FreeLibrary(u16 h)                                   /* KERNEL.96 */
{
    module FAR *m = module_of(h);
    if (m)
        release(m);
}

/* LoadModule's parameter block */
typedef struct loadparms {
    u16 env;                    /* observed: 0 shares KERNEL's (one
                                   selector for all tasks); else a copy */
    const u8 FAR *cmd;          /* length byte, text, CR */
    const u16 FAR *show;        /* 2, nCmdShow */
    u32 reserved;
} loadparms;

/* Start a task for an instance of program m whose DGROUP is dg. */
static u16 start_task(module FAR *m, u16 dg_sel, u16 dg_hnd, u16 hprev,
                      const loadparms FAR *lp, u16 libinit)
{
    u16 t = task_create(m, dg_sel, dg_hnd, hprev, lp ? lp->cmd : NULL,
                        lp ? lp->show : NULL, libinit);
    if (!t)
        return 0;
    if (lp && lp->env)
        task_set_env(t, lp->env);
    task_start(t);
    return dg_hnd;
}

/* In dg, a copy of program m's DGROUP as loaded: the fixups to DGROUP
   itself (internal references to its segment, from the file's
   relocation records; the chains are in the file's data, which the copy
   no longer holds) get selector dg instead of the first instance's.
   Observed (tests/apps/tk16.c "second"): a static far pointer to a
   program's own data points to each instance's DGROUP on 3.1; w16 gave
   the second instance the first one's (KERNEL audit #13). Returns 0 if
   the file cannot be read. UNVERIFIED: references through the movable
   entry table into DGROUP (exported data). */
static int redo_self_fixups(module FAR *m, u16 dg)
{
    u16 ad = NE_HDR(m)->auto_data, fh, err, raw, n, done = 0, k, guard;
    u16 shift = NE_HDR(m)->align_shift ? NE_HDR(m)->align_shift : 9;
    const ne_segment FAR *s = MOD_SEG(m, ad - 1);
    u32 flen, data, lim;
    ne_reloc buf[32];
    int ok = 0;

    /* (not a self-loading program's: its file is its own loader's, and
       its segments were given to that loader, not read raw; UNVERIFIED
       what 3.1 does with such a program's second instance) */
    if (!(s->flags & NESEG_RELOCS) || !s->sector || (m->flags & NEF_SELFLOAD))
        return 1;
    /* (the segment's own size: a 64K DGROUP's block is 10010h bytes on
       KRNL286, and a far pointer at FFFEh then wrote its selector at 0) */
    lim = (u32)sel_lim16(dg) + 1;
    flen = s->file_len ? s->file_len : 0x10000UL;
    data = (u32)s->sector << shift;
    if (!galloc(GMEM_FIXED, lim, 0, &raw))
        return 0;
    if (!f_open(m->path, &fh, &err)) {
        GlobalFree(raw);
        return 0;
    }
    if (!f_read_seg(fh, data, raw, flen, lim, (s->flags & NESEG_ITERATED) != 0) ||
        !f_seek(fh, data + flen) || !f_read(fh, &n, 2))
        goto out;
    while (done < n) {
        u16 batch = n - done > 32 ? 32 : n - done;
        if (!f_read(fh, buf, batch * sizeof(ne_reloc)))
            goto out;
        for (k = 0; k < batch; k++) {
            const ne_reloc *rr = &buf[k];
            u8 src = rr->src & NERS_MASK;
            u16 off = rr->offset, next;
            if ((rr->flags & NERF_TYPEMASK) != NERF_INTERNAL || (rr->t1 & 0xFF) != ad ||
                (src != NERS_SEGMENT && src != NERS_FARPTR))
                continue;
            for (guard = 0; guard < 0x8000; guard++) {  /* as patch(), the selector only */
                if ((u32)off + (src == NERS_FARPTR ? 4 : 2) > lim)
                    break;
                next = *(u16 FAR *)MK_FP(raw, off);
                *(u16 FAR *)MK_FP(dg, off + (src == NERS_FARPTR ? 2 : 0)) = dg;
                if ((rr->flags & NERF_ADDITIVE) || next == NE_CHAIN_END)
                    break;
                off = next;
            }
        }
        done += batch;
    }
    ok = 1;
out:
    f_close(fh);
    GlobalFree(raw);
    return ok;
}

/* Another instance of a loaded program: a new DGROUP (the module's as
   loaded), one more use of the module and of the DLLs it imports
   (import_uses; the DLLs are not initialised again); hPrevInstance is
   the first instance (observed with two). */
static u16 new_instance(module FAR *m, const loadparms FAR *lp)
{
    u16 i, n = 0, sel, hnd, hprev, r;
    u32 size;

    for (i = 0; i < m->seg_count; i++)
        if ((MOD_SEG(m, i)->flags & NESEG_DATA) && !(MOD_SEG(m, i)->flags & NESEG_RDONLY))
            n++;
    if (n > 1)
        return LE_MULTIDATA;
    if (!m->dg_snap)
        return LE_NOMEM;
    /* the first instance's size, as snapshot asked for it (KRNL286's
       sizes rounded down to 20h give the same size back; KRNL386's are
       multiples of 20h). Cut to FFF0h, an FFF0h DGROUP (10000h bytes
       under KRNL386) got FFE0h, and FFF0h were copied into it: a fault
       in KERNEL at a program's second instance; and data past FFF0h was
       cut off */
    size = gsize_of_sel(m->dg_snap);
    hnd = galloc(GMEM_MOVEABLE | GA_REQ_DGROUP, size & ~0x1FUL, m->ne_sel, &sel);
    if (!hnd)
        return LE_NOMEM;
    if (size > 0x10000UL)
        size = 0x10000UL;
    if (size > 0x8000UL) {
        kmemcpy(MK_FP(sel, 0), MK_FP(m->dg_snap, 0), 0x8000);
        kmemcpy(MK_FP(sel, 0x8000), MK_FP(m->dg_snap, 0x8000), (u16)(size - 0x8000UL));
    } else {
        kmemcpy(MK_FP(sel, 0), MK_FP(m->dg_snap, 0), (u16)size);
    }
    if (!redo_self_fixups(m, sel)) {
        GlobalFree(hnd);
        return LE_BADFORMAT;
    }
    hprev = task_prev_instance(m);
    uses(m, 1);
    r = start_task(m, sel, hnd, hprev, lp, 0);
    if (!r) {
        module_end_instance(m, hnd, sel);
        return LE_NOMEM;
    }
    return r;
}

/* One instance of program m has ended (task.c): its DGROUP goes, and one
   use of the module and the modules it imports; with the last one the
   module is freed (observed: GetModuleHandle gives 0 afterwards, and the
   implicitly loaded DLLs are gone). UNVERIFIED: which DGROUP the
   module's segment table holds when the first instance ends before
   another. */
void module_end_instance(module FAR *m, u16 dg_hnd, u16 dg_sel)
{
    u16 ad = NE_HDR(m)->auto_data;
    (void)dg_sel;
    uses(m, -1);
    if (MOD_USAGE(m)) {
        if (ad && ad <= m->seg_count && m->seg[ad - 1].hnd == dg_hnd) {
            u16 sel = 0, h = task_other_dgroup(m, dg_hnd, &sel);
            m->seg[ad - 1].hnd = h;
            m->seg[ad - 1].sel = sel;
            MOD_SEGHND(m, ad - 1) = h;
        }
        GlobalFree(dg_hnd);
        sweep();
        return;
    }
    if (ad && ad <= m->seg_count && m->seg[ad - 1].hnd != dg_hnd)
        GlobalFree(dg_hnd);
    destroy(m);
    sweep();
}

/* Initialise a DLL whose initialisation was deferred (InitTask, on the
   task's stack); returns its result. */
int module_init_dll(u16 hmod)
{
    module FAR *m = module_of(hmod);
    ne_header FAR *h;
    if (!m)
        return 1;
    h = NE_HDR(m);
    m->lib_ran = 1;
    if (!h->cs || h->cs > m->seg_count)
        return 1;
    th_startdll(m, m->seg[h->cs - 1].sel, h->ip);     /* toolhelp.c: 64h */
    return mod_call(m->seg[h->cs - 1].sel, h->ip, entry_ds(m), h->heap_size,
                    module_instance(m), 0, m->ne_sel) != 0;    /* (arg: hModule, kentry.asm) */
}

/* Whether Win32s is installed: its loader, W32SYS.DLL, is found. Observed
   on Windows 3.1 (no Win32s; DOSBox-X's file log, SH14 and Program
   Manager's Run of a PE file, Standard and 386 Enhanced mode): after
   reading the file's MZ header and the 64 bytes at e_lfanew, KERNEL looks
   for W32SYS.DLL as a library is searched (the current directory, the
   Windows directory, SYSTEM, the task's directory, the PATH), once only:
   later PE files in the same session were not followed by another
   search. w16 does the same search, once, and closes the file again.
   With one there, WinExec hands the file to it (exec_pe). */
static int win32s_installed(void)
{
    static int known, found;
    char path[DOS_PATHMAX];
    u16 fh, err;
    if (!known) {
        known = 1;
        found = open_search("W32SYS.DLL", NULL, path, &fh, &err);
        if (found)
            f_close(fh);
    }
    return found;
}

/* WinExec of a PE file with Win32s there: Win32s' loader starts it.
   Pietrek (Windows Internals ch. 3, ExecPE): KERNEL loads W32SYS.DLL with
   SetErrorMode(8000h) and goes on in its third entry. Observed on Windows
   3.1 (TK80, its TK80D.DLL as W32SYS.DLL, 386 Enhanced mode): the entry
   gets, Pascal convention, the program's name as WinExec made it (".EXE"
   added, no path searched: "PE.EXE"), its DOS command tail (a length byte,
   the text, CR; the tail WinExec builds for any program) and nCmdShow,
   and takes them off the stack; what it returns is WinExec's result
   (2 gave 2). W32SYS.DLL is loaded once and stays (usage 1 after two
   WinExecs). LoadModule of a PE file gives 21 and calls nothing.
   UNVERIFIED: what 3.1 does when W32SYS.DLL does not load or has no
   third entry (here: 21, as without Win32s). */
u16 KAPI LoadLibrary(const char FAR *name);
u32 KAPI GetProcAddress(u16 h, const char FAR *name);
u16 KAPI_ES SetErrorMode(u16 mode);
typedef u16 (__far __pascal *pe_entry)(const char FAR *name, const void FAR *tail, u16 show);

static u16 exec_pe(const char FAR *name, const loadparms FAR *lp)
{
    static u32 entry;
    static u16 hw32;
    /* (only while W32SYS is the module it came from: freed, the address
       was called all the same) */
    if (entry && (!module_of(hw32) || module_of(hw32) != module_find("W32SYS")))
        entry = 0;
    if (!entry) {
        u16 mode = SetErrorMode(0x8000), h = LoadLibrary("W32SYS.DLL");
        SetErrorMode(mode);
        if (h < 32)
            return LE_WIN32;
        entry = GetProcAddress(h, (const char FAR *)MK_FP(0, 3));
        if (!entry) {
            FreeLibrary(h);
            return LE_WIN32;
        }
        hw32 = h;
    }
    return ((pe_entry)entry)(name, lp->cmd,
                             lp->show ? ((const u16 FAR *)lp->show)[1] : 1);
}

/* A DOS program (a file that is not a Windows module): Windows starts
   WINOLDAP.MOD from the system directory in its place (Standard mode;
   WINOA386.MOD in 386 Enhanced mode; Pietrek). Observed on 3.1 (TK33,
   in WINOLDAP.MOD's place, for WinExec("COMMAND.COM /C ECHO HI")): its
   command tail is the DOS program's tail, a NUL, then the program's name
   as given ("/C ECHO HI\0COMMAND.COM", length byte 16h, followed by
   0Ah), nCmdShow as given, hPrevInstance 0. Long tails (TK68, its
   TK68W in WINOLDAP.MOD's and WINOA386.MOD's place, KRNL286 and KRNL386,
   Standard and Enhanced mode; a .COM, a .BAT, a .PIF and a name with a
   path alike): the whole tail, its length byte up to FFh, the PDB grown to
   hold it (task_create); with more than 126 characters of arguments the
   separator is a CR instead of the NUL (it falls past the PDB's FFh), and
   WINOLDAP, 3.1's and w16's, then says "Cannot find the specified file."
   3.1 itself fails with tails of FEh and FFh bytes (Windows hangs or
   ends); w16 runs them. UNVERIFIED: the TDB's WINOLDAP flag (Pietrek: TDB
   16h bit 0) is not set yet. */
u16 KAPI LoadModule(const char FAR *name, void FAR *params);
#ifdef KRNL386
u16 KAPI LoadLibrary(const char FAR *name);
int KAPI GetPrivateProfileString(const char FAR *sec, const char FAR *key,
                                 const char FAR *def, char FAR *buf, int n,
                                 const char FAR *file);
#endif

static u16 start_oldapp(const char FAR *name, const loadparms FAR *lp)
{
    static char woa[DOS_PATHMAX + 16];
    static u8 tail[1 + 0xFF + 1];
    loadparms np;
    const u8 FAR *t = lp->cmd;
    u16 n = 0, i, k;

    k = t ? t[0] : 0;
    for (i = 0; i < k && n < 0xFF; i++)
        tail[1 + n++] = t[1 + i];
    if (n < 0xFF)
        tail[1 + n++] = k < 0x7F ? 0 : '\r';
    for (i = 0; name[i] && n < 0xFF; i++)
        tail[1 + n++] = name[i];
    tail[0] = (u8)n;
    tail[1 + n] = '\n';
    n = kstrlen(sys_dir);
    kmemcpy(woa, sys_dir, n);
    if (n && woa[n - 1] != '\\')
        woa[n++] = '\\';
#ifdef KRNL386
    /* 386 Enhanced mode (TK57 "mod", Microsoft's KRNL386 with COMMAND.COM
       running: module WINOLDAP from SYSTEM\WINOA386.MOD, which imports
       GRABBER; module GRABBER loaded from SYSTEM\VGA.3GR, SYSTEM.INI's
       [boot] 386grabber, usage 2). w16 loads the grabber here, before
       WINOA386.MOD, unless it is loaded (UNVERIFIED when 3.1 does) */
    if (k386_enhanced) {
        static char g[DOS_PATHMAX + 16];
        kmemcpy(woa + n, "WINOA386.MOD", 13);
        if (!module_find("GRABBER")) {
            kmemcpy(g, woa, n);
            if (GetPrivateProfileString("boot", "386grabber", "", g + n,
                                        (int)(sizeof g - n), "SYSTEM.INI") > 0)
                LoadLibrary(g);
        }
    } else
#endif
    kmemcpy(woa + n, "WINOLDAP.MOD", 13);
    np.env = lp->env;
    np.cmd = tail;
    np.show = lp->show;
    np.reserved = 0;
    return LoadModule(woa, &np);
}

/* Observed on Windows 3.1 (tk5.c, tk15.c): for a DLL the same as
   LoadLibrary; with the parameter block -1 (what LoadLibrary passes,
   Pietrek) a program gives 5. A program starts a task: a new module,
   whose DLLs are initialised in the task's InitTask, or another instance
   of a loaded one; the result is the hInstance, after the new task has
   run until it yielded. Errors as LoadLibrary's, but a file that is
   no Windows module (a document, a .COM, a .BAT, a DOS .EXE) gives 11
   and starts nothing (SH14): only WinExec hands those to WINOLDAP. A
   32-bit program (a PE file) gives 21 (SH14, both modes; Win32s not
   installed), and WinExec hands it to WINOLDAP too: DOS runs its MS-DOS
   stub ("This program cannot be run in DOS mode." in most). With [w16]
   PEError=1 (the default) and no Win32s, WinExec gives 21 as well and
   starts nothing, for the shell to say so.
   oldapp: WinExec's call. */
static u16 load_module(const char FAR *name, void FAR *params, int oldapp)
{
    const loadparms FAR *lp = params;
    module FAR *m;
    u16 err, libinit, ad, r;
    int not_ne, is_pe, outer;

    if (params == (void FAR *)-1L)
        return load_library(name);
    /* (a name that cannot be read, or runs past its segment without its
       NUL: 2, as load_library's; it was read unchecked and faulted in
       KERNEL. UNVERIFIED what 3.1's LoadModule gives) */
    if (FP_SEG(name)) {
        u32 room = ptr_room(name, 0), i;
        for (i = 0; i < room && name[i]; i++)
            ;
        if (i == room)
            return LE_NOTFOUND;
    }
    m = find_loaded(name);
    /* a Win32 program's path matched to WIN32S.EXE's module (module
       W32SXXXX: Win32s gives it the program's path, which GetModuleFileName
       shows): not an instance of it to start again. Its file is loaded
       and handed to W32SYS as any Win32 program's: a second Win32 program
       started while one ran got a WIN32S.EXE with no command line, which
       ended at once (W32UT's [W32UT] two=1; Photoshop 4.0.1 started twice) */
    if (m && m == module_find("W32SXXXX") && FP_SEG(name))
        m = NULL;
    if (m && ((m->flags & NEF_LIBRARY) || m == module_first)) {
        uses(m, 1);
        return module_instance(m);
    }
    if (m)
        return new_instance(m, lp);
    if (!FP_SEG(name))
        return LE_NOTFOUND;             /* UNVERIFIED */
    last_libinit = 0;
    last_not_ne = 0;
    last_pe = 0;
    outer = !load_depth;        /* not from a DLL's initialisation */
    if (outer)
        prog_dir_wanted = 1;
    {
        u16 base = load_base;
        load_base = load_depth;
        m = load_file(name, NULL, 1, &err);
        load_base = base;
    }
    if (outer) {
        prog_dir_wanted = 0;
        prog_dir[0] = 0;
    }
    libinit = last_libinit;
    last_libinit = 0;
    not_ne = last_not_ne;
    last_not_ne = 0;
    is_pe = last_pe;
    last_pe = 0;
    if (m)
        uses(m, 1);
    sweep();
    if (!m && err == LE_BADFORMAT && not_ne && lp) {
        if (is_pe) {
            /* Windows 3.1 then looks for Win32s' W32SYS.DLL; without it
               LoadModule gives 21, WinExec hands the file to WINOLDAP
               (DOS runs the program's stub) */
            int w32s = win32s_installed();
            if (oldapp && w32s)
                return exec_pe(name, lp);
            if (oldapp && winboot_active && !pe_error)
                return start_oldapp(name, lp);
            return LE_WIN32;
        }
        if (oldapp && winboot_active)
            return start_oldapp(name, lp);
        return LE_BADEXE;
    }
    /* observed on 3.1 (TK69): WinExec of an NE file for target 4
       (Windows/386) returns an instance where LoadModule gives 14; 12 and
       13 (OS/2, DOS 4) it returns as LoadModule. UNVERIFIED that it is
       WINOLDAP that runs (the MS-DOS stub): taken from the 11 case */
    if (!m && err == LE_UNKNOWNEXE && oldapp && winboot_active && lp)
        return start_oldapp(name, lp);
    if (!m)
        return err;
    if (m->flags & NEF_LIBRARY)
        return module_instance(m);
    ad = NE_HDR(m)->auto_data;
    r = ad && ad <= m->seg_count
        ? start_task(m, m->seg[ad - 1].sel, m->seg[ad - 1].hnd, 0, lp, libinit) : 0;
    if (!r) {
        if (libinit)
            GlobalFree(libinit);
        uses(m, -1);
        destroy(m);
        sweep();
        return LE_NOMEM;
    }
    return r;
}

u16 KAPI LoadModule(const char FAR *name, void FAR *params)    /* KERNEL.45 */
{
    /* LoadLibrary's (the block -1) NULL or freed or not-present name: 0
       (load_library); LoadModule's own is UNVERIFIED and goes on */
    if (params == (void FAR *)-1L && ((!FP_SEG(name) && !FP_OFF(name)) || ptr_dead(name)))
        return 0;
    if (empty_name(name))
        return LE_NOTFOUND;
    {
        u16 r = load_module(name, params, 0);
        /* [w16] int21log=1 (a debugging aid): a lpCmdShow block with a far
           pointer in its words 2 and 3 (Win32s's W32SYS.DLL, count 0Ch):
           the result and 48 bytes there again, after the new task ran
           (task.c logs them as the task is made) */
        extern u16 __cdecl i21_log;
        if (i21_log && params != (void FAR *)-1L && FP_SEG(params) &&
            ptr_room(params, 0) >= 10) {
            const u16 FAR *show = *(const u16 FAR * const FAR *)((const u8 FAR *)params + 6);
            if (FP_SEG(show) && ptr_room(show, 0) >= 8 && show[0] == 0x0C) {
                static const char hx[] = "0123456789ABCDEF";
                char t[32 + 48 * 3];
                const u8 FAR *q = (const u8 FAR *)MK_FP(show[3], show[2]);
                u16 j, i, n2 = ptr_room(q, 0) >= 48 ? 48 : (u16)ptr_room(q, 0);
                kmemcpy(t, "w16: LoadModule ", 16);
                j = 16;
                for (i = 0; i < 4; i++)
                    t[j++] = hx[(r >> (12 - 4 * i)) & 15];
                t[j++] = ' ';
                for (i = 0; i < n2; i++) {
                    t[j++] = hx[q[i] >> 4];
                    t[j++] = hx[q[i] & 15];
                    t[j++] = ' ';
                }
                t[j++] = '\r';
                t[j++] = '\n';
                t[j] = 0;
                kdbg_file(t);
            }
        }
        return r;
    }
}

/* WinExec (KERNEL.166): LoadModule with the command line split into the
   program and its tail. Observed on Windows 3.1 (tk15.c, tk16.c): one
   blank after the program's name is not part of the tail (with three,
   the tail starts with two); a name without extension gets ".EXE"; the
   name is searched as LoadLibrary's (TK16A was found in the directory of
   the caller's program); nCmdShow reaches InitTask; a missing file gives
   2, a missing directory 3; a command line of 256 characters or more
   gives 0 and starts nothing, and the tail is the rest of the line
   whatever its length (TK68: 140 or 243 characters reach the program's
   PDB or WINOLDAP's tail).
   UNVERIFIED: tabs, quotes, a name ending in a dot. */
/* a dot in the last part of a path */
static int has_ext(const char *name)
{
    int dot = 0;
    for (; *name; name++)
        if (*name == '.')
            dot = 1;
        else if (*name == '\\' || *name == '/' || *name == ':')
            dot = 0;
    return dot;
}

extern u32 ptr_room(const void FAR *p, int write);   /* kmisc.c */

u16 KAPI WinExec(const char FAR *cmd, u16 show)                /* KERNEL.166 */
{
    char name[DOS_PATHMAX];
    u8 tail[1 + 0xFF + 1];
    u16 shw[8];
    loadparms lp;
    u16 i = 0, n = 0;

    /* observed (TK86 "winexec", 3.1 both kernels): NULL gives 2; w16
       read through it (a fault on a processor that checks: the second
       KERNEL audit, low 5) */
    {
        /* (and not past its segment's end: the scan read on without a NUL
           and faulted in KERNEL; 2 as for NULL, UNVERIFIED on 3.1) */
        u32 room = ptr_room(cmd, 0);
        if (!room)
            return LE_NOTFOUND;
        while (cmd[n]) {
            if (++n > 0xFF)
                return 0;
            if ((u32)n >= room)
                return LE_NOTFOUND;
        }
    }
    {
        extern u16 __cdecl i21_log;     /* [w16] int21log: the command too */
        if (i21_log) {
            kdbg_file("WinExec \"");
            kdbg_file(cmd);
            kdbg_file("\"\r\n");
        }
    }
    n = 0;
    while (cmd[i] == ' ')
        i++;
    while (cmd[i] && cmd[i] != ' ') {
        if (n >= sizeof name - 1)
            return LE_NOTFOUND;
        name[n++] = cmd[i++];
    }
    name[n] = 0;
    if (!has_ext(name)) {
        if (n + 4 >= sizeof name)
            return LE_NOTFOUND;
        name[n++] = '.';
        name[n++] = 'E';
        name[n++] = 'X';
        name[n++] = 'E';
        name[n] = 0;
    }
    if (cmd[i] == ' ')
        i++;
    for (n = 0; cmd[i] && n < 0xFF; n++)
        tail[1 + n] = (u8)cmd[i++];
    tail[0] = (u8)n;
    tail[1 + n] = 13;
    shw[0] = 2;
    shw[1] = show;
    /* the rest of the first FCB the PDB gets from it (task_create): as
       DOS's child PSP has it */
    shw[2] = shw[3] = shw[4] = shw[5] = 0x2020;
    shw[6] = shw[7] = 0;
    lp.env = 0;
    lp.cmd = tail;
    lp.show = shw;
    lp.reserved = 0;
    /* a .PIF goes to WINOLDAP unopened: a missing one gives WINOLDAP's
       "Cannot find the specified file." box and its instance (SH14) */
    n = kstrlen(name);
    if (n >= 4 && name[n - 4] == '.' && (name[n - 3] | 0x20) == 'p' &&
        (name[n - 2] | 0x20) == 'i' && (name[n - 1] | 0x20) == 'f' && winboot_active)
        return start_oldapp(name, &lp);
    return load_module(name, &lp, 1);
}


/* Observed: the same as FreeLibrary; the value in AX afterwards is not
   meaningful (F300h on Windows 3.1). */
u16 KAPI FreeModule(u16 h)                                     /* KERNEL.46 */
{
    module FAR *m = module_of(h);
    if (m)
        release(m);
    return 0;
}

/* Observed: "C:\WINDOWS" and "C:\WINDOWS\SYSTEM" (no trailing backslash).
   A buffer too small for the path and its NUL (0 up to the length):
   the length + 1 and the buffer untouched (TK73, 386 Enhanced mode). */
static u16 copy_dir(const char *dir, char FAR *buf, u16 n)
{
    u16 len = kstrlen(dir), i;
    /* a drive's root, kept as "X:", is "X:\" (Windows 3.1's KERNEL as
       described for it, the KERNEL specs 2026-12: UNVERIFIED) */
    int root = len == 2 && dir[1] == ':';
    if (len + root >= n)
        return len + root + 1;
    for (i = 0; i < len; i++)
        buf[i] = dir[i];
    if (root)
        buf[i++] = '\\';
    buf[i] = 0;
    return len + root;
}

u16 KAPI_ES GetWindowsDirectory(char FAR *buf, u16 n)             /* KERNEL.134 */
{
    return copy_dir(win_dir, buf, n);
}

u16 KAPI_ES GetSystemDirectory(char FAR *buf, u16 n)              /* KERNEL.135 */
{
    return copy_dir(sys_dir, buf, n);
}
