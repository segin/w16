/*
 * file.c - Win32 handle table, file I/O, process lifecycle, TLS, critical
 * sections, version/system queries and string functions for w16's
 * W32SKRNL.DLL (win32s/w32skrnl/).
 *
 * File I/O delegates MS-DOS INT 21h operations through WIN32S16's thunk
 * table (w32s_boot.win16). Handle tables, process lists and TLS slot
 * arrays grow dynamically with no fixed limits (zero-one-infinity).
 */
#include "w32skrnl.h"

struct w32_process *w32s_cur_proc_var;
static struct w32_process *proc_head;
static u32 next_pid = 1u;

/* the programs running, the newest first: where each one's ExitProcess goes
   back to (w32s_run_on_stack); each on W32S_RunProcess's own stack */
struct run_frame {
    struct run_frame *next;
    u32 task, esp;
};
static struct run_frame *run_frames;

/** @brief The frame of the program the current task runs. @return 0: none */
u32 w32s_run_frame(void)
{
    struct run_frame *f;
    u32 t = w32s_boot.cur_tdb_ptr ? *(volatile u16 *)W32S_Flat16(w32s_boot.cur_tdb_ptr) : 0;
    for (f = run_frames; f && t && f->task != t; f = f->next)
        ;
    return f ? f->esp : 0;
}

/**
 * @brief The current process, as an lvalue: on each use KERNEL's current
 *        TDB (THHOOK's CurTDB, whose 16:16 address WIN32S16 gives in the
 *        boot block) is read, and when it changed, the process of that
 *        task is made the current one; a task that is no Win32 process's
 *        leaves it as it was (a callback into another task's window runs
 *        in that task).
 * @return where the current process is kept
 */
struct w32_process **w32s_cur_proc_ref(void)
{
    static volatile u16 *cur_tdb;
    static u16 last_tdb;
    static int looking;
    if (!cur_tdb && w32s_boot.cur_tdb_ptr && w32s_boot.call16 && !looking) {
        looking = 1;
        cur_tdb = (volatile u16 *)W32S_Flat16(w32s_boot.cur_tdb_ptr);
        looking = 0;
    }
    if (cur_tdb) {
        u16 t = *cur_tdb;
        if (t != last_tdb) {
            struct w32_process *p;
            for (p = proc_head; p && p->htask16 != t; p = p->next)
                ;
            if (p)
                w32s_cur_proc_var = p;
            last_tdb = t;
        }
    }
    return &w32s_cur_proc_var;
}

/* Growable Win32 handle table (index i -> handle value (i + 4) << 2) */
static struct w32_handle *hnd_tab;
static u32 hnd_cap;

/* ---- Unified handle table ---- */

static int hnd_grow(void)
{
    u32 new_cap = hnd_cap ? hnd_cap * 2u : 64u;
    struct w32_handle *nt = (struct w32_handle *)sys_zalloc(new_cap * sizeof *nt);
    if (!nt)
        return 0;
    if (hnd_tab) {
        k_memcpy(nt, hnd_tab, hnd_cap * sizeof *nt);
        sys_free(hnd_tab);
    }
    hnd_tab = nt;
    hnd_cap = new_cap;
    return 1;
}

u32 handle_alloc(u32 kind, u32 owner_pid, u32 dos_h, u32 access,
                 struct w32_mapping *map)
{
    u32 i;
    for (i = 0; i < hnd_cap; i++)
        if (hnd_tab[i].kind == HND_FREE)
            break;
    if (i == hnd_cap) {
        if (!hnd_grow())
            return 0u;
    }
    hnd_tab[i].kind = kind;
    hnd_tab[i].owner_pid = owner_pid;
    hnd_tab[i].dos_h = dos_h;
    hnd_tab[i].access = access;
    hnd_tab[i].map = map;
    return (i + 4u) << 2;
}

struct w32_handle *handle_get(u32 h)
{
    u32 idx;
    if (!h || h == INVALID_HANDLE_VAL || (h & 3u) != 0)
        return NULL;
    idx = (h >> 2);
    if (idx < 4u)
        return NULL;
    idx -= 4u;
    if (idx >= hnd_cap || hnd_tab[idx].kind == HND_FREE)
        return NULL;
    return &hnd_tab[idx];
}

static void handle_close_entry(struct w32_handle *e)
{
    u32 err = 0;
    if (!e || e->kind == HND_FREE)
        return;
    if (e->kind == HND_FILE) {
        if (w32s_boot.win16 && w32s_boot.win16->file_close)
            w32s_boot.win16->file_close(e->dos_h, &err);
    } else if (e->kind == HND_MAPPING && e->map) {
        vm_close_mapping_obj(e->map);
    }
    k_memset(e, 0, sizeof *e);
}

void handle_cleanup_process(u32 pid)
{
    u32 i;
    for (i = 0; i < hnd_cap; i++)
        if (hnd_tab[i].kind != HND_FREE && hnd_tab[i].owner_pid == pid)
            handle_close_entry(&hnd_tab[i]);
}

/* ---- Win32 File I/O APIs ---- */

u32 W32API CreateFileA(const char *lpFileName, u32 dwDesiredAccess, u32 dwShareMode,
                       void *lpSecurityAttributes, u32 dwCreationDisposition,
                       u32 dwFlagsAndAttributes, u32 hTemplateFile)
{
    const struct w32s_win16_ops *w16 = w32s_boot.win16;
    u32 dos_mode;
    u32 dos_h = INVALID_HANDLE_VAL;
    u32 err = 0;
    u32 existed = 0;
    u32 h;
    u32 pid = w32s_cur_proc ? w32s_cur_proc->pid : 0;

    (void)dwShareMode;
    (void)lpSecurityAttributes;
    (void)hTemplateFile;
    if (!lpFileName || !lpFileName[0]) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VAL;
    }
    if (!w16 || !w16->file_open || !w16->file_create || !w16->file_close) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return INVALID_HANDLE_VAL;
    }

    if ((dwDesiredAccess & GENERIC_READ) && (dwDesiredAccess & GENERIC_WRITE))
        dos_mode = 2u; /* read/write */
    else if (dwDesiredAccess & GENERIC_WRITE)
        dos_mode = 1u; /* write-only */
    else
        dos_mode = 0u; /* read-only */

    switch (dwCreationDisposition) {
    case CREATE_NEW:
        dos_h = w16->file_open(lpFileName, 0u, &err);
        if (dos_h != INVALID_HANDLE_VAL) {
            w16->file_close(dos_h, &err);
            SetLastError(ERROR_FILE_EXISTS);
            return INVALID_HANDLE_VAL;
        }
        dos_h = w16->file_create(lpFileName, dwFlagsAndAttributes & 0x3Fu, &err);
        break;

    case CREATE_ALWAYS:
        dos_h = w16->file_open(lpFileName, 0u, &err);
        if (dos_h != INVALID_HANDLE_VAL) {
            w16->file_close(dos_h, &err);
            existed = 1u;
        }
        dos_h = w16->file_create(lpFileName, dwFlagsAndAttributes & 0x3Fu, &err);
        break;

    case OPEN_EXISTING:
        dos_h = w16->file_open(lpFileName, dos_mode, &err);
        break;

    case OPEN_ALWAYS:
        dos_h = w16->file_open(lpFileName, dos_mode, &err);
        if (dos_h != INVALID_HANDLE_VAL) {
            existed = 1u;
        } else {
            dos_h = w16->file_create(lpFileName, dwFlagsAndAttributes & 0x3Fu, &err);
        }
        break;

    case TRUNCATE_EXISTING:
        dos_h = w16->file_open(lpFileName, 2u, &err);
        if (dos_h != INVALID_HANDLE_VAL) {
            w16->file_close(dos_h, &err);
            dos_h = w16->file_create(lpFileName, 0u, &err);
        }
        break;

    default:
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VAL;
    }

    if (dos_h == INVALID_HANDLE_VAL) {
        SetLastError(dos_err_to_win32(err));
        return INVALID_HANDLE_VAL;
    }

    h = handle_alloc(HND_FILE, pid, dos_h, dwDesiredAccess, NULL);
    if (!h) {
        w16->file_close(dos_h, &err);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return INVALID_HANDLE_VAL;
    }
    SetLastError(existed ? ERROR_ALREADY_EXISTS : ERROR_SUCCESS);
    return h;
}

u32 W32API ReadFile(u32 hFile, void *lpBuffer, u32 nNumberOfBytesToRead,
                    u32 *lpNumberOfBytesRead, void *lpOverlapped)
{
    struct w32_handle *e = handle_get(hFile);
    const struct w32s_win16_ops *w16 = w32s_boot.win16;
    u8 *p = (u8 *)lpBuffer;
    u32 total = 0;

    (void)lpOverlapped;
    if (lpNumberOfBytesRead)
        *lpNumberOfBytesRead = 0u;
    if (!e || (e->kind != HND_FILE && e->kind != HND_STD)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0u;
    }
    if (!w16 || !w16->file_read) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return 0u;
    }
    while (total < nNumberOfBytesToRead) {
        u32 rem = nNumberOfBytesToRead - total;
        u32 chunk = rem > 0x8000u ? 0x8000u : rem;
        u32 err = 0;
        u32 got = w16->file_read(e->dos_h, p + total, chunk, &err);
        if (err) {
            SetLastError(dos_err_to_win32(err));
            return 0u;
        }
        total += got;
        if (got < chunk)
            break;
    }
    if (lpNumberOfBytesRead)
        *lpNumberOfBytesRead = total;
    return 1u;
}

u32 W32API WriteFile(u32 hFile, const void *lpBuffer, u32 nNumberOfBytesToWrite,
                     u32 *lpNumberOfBytesWritten, void *lpOverlapped)
{
    struct w32_handle *e = handle_get(hFile);
    const struct w32s_win16_ops *w16 = w32s_boot.win16;
    const u8 *p = (const u8 *)lpBuffer;
    u32 total = 0;

    (void)lpOverlapped;
    if (lpNumberOfBytesWritten)
        *lpNumberOfBytesWritten = 0u;
    if (!e || (e->kind != HND_FILE && e->kind != HND_STD)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0u;
    }
    if (!w16 || !w16->file_write) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return 0u;
    }
    if (nNumberOfBytesToWrite == 0)
        return 1u;
    while (total < nNumberOfBytesToWrite) {
        u32 rem = nNumberOfBytesToWrite - total;
        u32 chunk = rem > 0x8000u ? 0x8000u : rem;
        u32 err = 0;
        u32 put = w16->file_write(e->dos_h, p + total, chunk, &err);
        if (err) {
            SetLastError(dos_err_to_win32(err));
            return 0u;
        }
        total += put;
        if (put < chunk)
            break;
    }
    if (lpNumberOfBytesWritten)
        *lpNumberOfBytesWritten = total;
    return 1u;
}

u32 W32API SetFilePointer(u32 hFile, s32 lDistanceToMove, s32 *lpDistanceToMoveHigh,
                          u32 dwMoveMethod)
{
    struct w32_handle *e = handle_get(hFile);
    const struct w32s_win16_ops *w16 = w32s_boot.win16;
    u32 err = 0;
    u32 pos;

    if (!e || e->kind != HND_FILE) {
        SetLastError(ERROR_INVALID_HANDLE);
        return INVALID_HANDLE_VAL;
    }
    if (dwMoveMethod > FILE_END || !w16 || !w16->file_seek) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VAL;
    }
    pos = w16->file_seek(e->dos_h, lDistanceToMove, dwMoveMethod, &err);
    if (err) {
        SetLastError(dos_err_to_win32(err));
        return INVALID_HANDLE_VAL;
    }
    if (lpDistanceToMoveHigh)
        *lpDistanceToMoveHigh = 0;
    SetLastError(ERROR_SUCCESS);
    return pos;
}

u32 W32API GetFileSize(u32 hFile, u32 *lpFileSizeHigh)
{
    struct w32_handle *e = handle_get(hFile);
    const struct w32s_win16_ops *w16 = w32s_boot.win16;
    u32 cur, end, err = 0;

    if (!e || e->kind != HND_FILE || !w16 || !w16->file_seek) {
        SetLastError(ERROR_INVALID_HANDLE);
        return INVALID_HANDLE_VAL;
    }
    cur = w16->file_seek(e->dos_h, 0, FILE_CURRENT, &err);
    if (err) {
        SetLastError(dos_err_to_win32(err));
        return INVALID_HANDLE_VAL;
    }
    end = w16->file_seek(e->dos_h, 0, FILE_END, &err);
    w16->file_seek(e->dos_h, (s32)cur, FILE_BEGIN, &err);
    if (lpFileSizeHigh)
        *lpFileSizeHigh = 0u;
    SetLastError(ERROR_SUCCESS);
    return end;
}

u32 W32API GetFileType(u32 hFile)
{
    struct w32_handle *e = handle_get(hFile);
    if (!e) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FILE_TYPE_UNKNOWN;
    }
    if (e->kind == HND_STD)
        return FILE_TYPE_CHAR;
    if (e->kind == HND_FILE)
        return FILE_TYPE_DISK;
    return FILE_TYPE_UNKNOWN;
}

u32 W32API FlushFileBuffers(u32 hFile)
{
    struct w32_handle *e = handle_get(hFile);
    u32 err = 0;
    if (!e || e->kind != HND_FILE) {
        /* (no error set: 3.1's) */
        return 0u;
    }
    if (w32s_boot.win16 && w32s_boot.win16->file_commit)
        w32s_boot.win16->file_commit(e->dos_h, &err);
    return err ? 0u : 1u;
}

u32 W32API SetEndOfFile(u32 hFile)
{
    struct w32_handle *e = handle_get(hFile);
    u32 err = 0;
    if (!e || e->kind != HND_FILE || !w32s_boot.win16 || !w32s_boot.win16->file_write) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0u;
    }
    /* MS-DOS INT 21h 40h with CX=0 truncates or extends the file to current pos. */
    w32s_boot.win16->file_write(e->dos_h, NULL, 0u, &err);
    if (err) {
        SetLastError(dos_err_to_win32(err));
        return 0u;
    }
    return 1u;
}

u32 W32API DeleteFileA(const char *lpFileName)
{
    char cur[264];
    u32 err = 0;
    lpFileName = w32_path(lpFileName, cur, sizeof cur);
    if (!lpFileName || !w32s_boot.win16 || !w32s_boot.win16->file_delete) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0u;
    }
    if (!w32s_boot.win16->file_delete(lpFileName, &err)) {
        SetLastError(dos_err_to_win32(err));
        return 0u;
    }
    return 1u;
}

u32 W32API GetFileAttributesA(const char *lpFileName)
{
    char cur[264];
    u32 err = 0;
    u32 attr;
    lpFileName = w32_path(lpFileName, cur, sizeof cur);
    if (!lpFileName || !w32s_boot.win16 || !w32s_boot.win16->file_attr) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VAL;
    }
    attr = w32s_boot.win16->file_attr(lpFileName, 0u, 0u, &err);
    if (err) {
        SetLastError(dos_err_to_win32(err));
        return INVALID_HANDLE_VAL;
    }
    return attr ? attr : FILE_ATTRIBUTE_NORMAL;
}

u32 W32API CloseHandle(u32 hObject)
{
    struct w32_handle *e = handle_get(hObject);
    if (!e) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0u;
    }
    handle_close_entry(e);
    return 1u;
}

u32 W32API DuplicateHandle(u32 hSourceProcessHandle, u32 hSourceHandle,
                           u32 hTargetProcessHandle, u32 *lpTargetHandle,
                           u32 dwDesiredAccess, u32 bInheritHandle, u32 dwOptions)
{
    struct w32_handle *e = handle_get(hSourceHandle);
    u32 nh = 0;
    u32 pid = w32s_cur_proc ? w32s_cur_proc->pid : 0;

    (void)hSourceProcessHandle;
    (void)hTargetProcessHandle;
    (void)dwDesiredAccess;
    (void)bInheritHandle;
    if (!e || !lpTargetHandle) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0u;
    }
    if (e->kind == HND_FILE) {
        u32 err = 0, dup_dos;
        if (!w32s_boot.win16 || !w32s_boot.win16->file_dup) {
            SetLastError(ERROR_NOT_SUPPORTED);
            return 0u;
        }
        dup_dos = w32s_boot.win16->file_dup(e->dos_h, &err);
        if (dup_dos == INVALID_HANDLE_VAL || err) {
            SetLastError(dos_err_to_win32(err));
            return 0u;
        }
        nh = handle_alloc(HND_FILE, pid, dup_dos, e->access, NULL);
    } else if (e->kind == HND_MAPPING && e->map) {
        nh = handle_alloc(HND_MAPPING, pid, 0u, e->access, e->map);
        if (nh)
            e->map->refcount++;
    }
    if (!nh) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0u;
    }
    *lpTargetHandle = nh;
    if (dwOptions & 1u) /* DUPLICATE_CLOSE_SOURCE */
        handle_close_entry(e);
    return 1u;
}

u32 W32API GetStdHandle(u32 nStdHandle)
{
    if (!w32s_cur_proc)
        return INVALID_HANDLE_VAL;
    if (nStdHandle == STD_INPUT_HANDLE)  return w32s_cur_proc->std_in;
    if (nStdHandle == STD_OUTPUT_HANDLE) return w32s_cur_proc->std_out;
    if (nStdHandle == STD_ERROR_HANDLE)  return w32s_cur_proc->std_err;
    SetLastError(ERROR_INVALID_PARAMETER);  /* (3.1's) */
    return INVALID_HANDLE_VAL;
}

u32 W32API SetStdHandle(u32 nStdHandle, u32 hHandle)
{
    if (!w32s_cur_proc)
        return 0u;
    if (nStdHandle == STD_INPUT_HANDLE)       w32s_cur_proc->std_in  = hHandle;
    else if (nStdHandle == STD_OUTPUT_HANDLE) w32s_cur_proc->std_out = hHandle;
    else if (nStdHandle == STD_ERROR_HANDLE)  w32s_cur_proc->std_err = hHandle;
    else {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0u;
    }
    return 1u;
}

/* ---- Process lifecycle (W32S_RunProcess, ExitProcess) ---- */

static void exit_process_work(void);
static void __cdecl tell_end(void);

static void destroy_process_obj(struct w32_process *p)
{
    struct w32_process **pp;
    for (pp = &proc_head; *pp; pp = &(*pp)->next) {
        if (*pp == p) {
            *pp = p->next;
            break;
        }
    }
    loader_cleanup_process(p->pid);
    vm_cleanup_process(p->pid);
    handle_cleanup_process(p->pid);
    heap_cleanup_process(p);
    if (p->cmdline)
        sys_free(p->cmdline);
    if (p->env_block)
        sys_free(p->env_block);
    if (p->tls_vals)
        sys_free(p->tls_vals);
    sys_free(p);
}

/*
 * W32S_RunProcess: start a Win32 executable on the current WIN32S.EXE task.
 * UNVERIFIED: exact entry signature and parameter block passed by WIN32S16
 * when starting a Win32 program (see w32skrnl.h).
 */
u32 W32API W32S_RunProcess(const struct w32s_proc_params *pp)
{
    struct w32_process *p;
    struct w32_process *prev;
    struct run_frame run, **rp;
    u32 rc = 0;

    if (!w32s_initialized || !pp || pp->size < sizeof *pp || !pp->exe_path) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0u;
    }
    p = (struct w32_process *)sys_zalloc(sizeof *p);
    if (!p) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0u;
    }
    p->pid = next_pid++;
    p->tid = p->pid;
    p->htask16 = pp->htask16;
    p->pdb_sel = pp->pdb_sel;
    p->show_cmd = pp->show_cmd ? pp->show_cmd : 1u;
    p->hinst16 = (u16)pp->hinst16;
    w32s_hinst16 = pp->hinst16;
    p->cmdline = sys_strdup(pp->cmdline ? pp->cmdline : pp->exe_path);
    if (pp->env_block) {
        const char *e = pp->env_block;
        while (*e) {
            while (*e) e++;
            e++;
        }
        p->env_size = (u32)(e - pp->env_block) + 1u;
        p->env_block = (char *)sys_alloc(p->env_size);
        if (p->env_block)
            k_memcpy(p->env_block, pp->env_block, p->env_size);
    } else {
        p->env_size = 2u;
        p->env_block = (char *)sys_zalloc(2u);
    }
    if (!p->cmdline || !p->env_block) {
        if (p->cmdline) sys_free(p->cmdline);
        if (p->env_block) sys_free(p->env_block);
        sys_free(p);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0u;
    }

    p->tib.ExceptionList = (struct w32_seh_frame *)0xFFFFFFFFu;
    p->tib.StackBase = pp->stack_base;
    p->tib.StackLimit = pp->stack_limit;
    p->tib.Self = &p->tib;
    p->tib.ProcessId = p->pid;
    p->tib.ThreadId = p->tid;

    p->std_in  = handle_alloc(HND_STD, p->pid, 0u, GENERIC_READ,  NULL);
    p->std_out = handle_alloc(HND_STD, p->pid, 1u, GENERIC_WRITE, NULL);
    p->std_err = handle_alloc(HND_STD, p->pid, 2u, GENERIC_WRITE, NULL);

    p->next = proc_head;
    proc_head = p;
    prev = w32s_cur_proc;
    w32s_cur_proc = p;

    /* Initialize FS:[0] SEH chain end sentinel if FS selector is active. */
    if (w32s_get_fs() != 0)
        w32s_fs_set(0u, 0xFFFFFFFFu);

    /* Notify W32S.386 once at process start (1Fh, observed in 12.20). */
    vxd_process_start((u32)p);

    p->process_heap = HeapCreate(0u, ALLOC_GRAN, 0u);
    if (!p->process_heap) {
        w32s_cur_proc = prev;
        destroy_process_obj(p);
        return 0u;
    }

    /* the program's own directory current (3.1's Win32s, W32OD: C:\ for
       C:\W32OD.EXE, Windows having been started from C:\WINDOWS) */
    {
        char dir[260];
        u32 n = k_strlen(pp->exe_path), cut = 0, i;
        for (i = 0; i < n && i < sizeof dir - 1; i++) {
            dir[i] = pp->exe_path[i];
            if (dir[i] == '\\' || dir[i] == '/' || dir[i] == ':')
                cut = i + 1;
        }
        if (cut) {
            if (cut > 1 && dir[cut - 1] != ':' && !(cut == 3 && dir[1] == ':'))
                cut--;          /* (no trailing backslash but on a root) */
            dir[cut] = 0;
            SetCurrentDirectoryA(dir);
        }
    }

    p->exe_mod = loader_load_pe(pp->exe_path, 1);
#ifdef W32SKRNL_TRACE
    if (!p->exe_mod || !p->exe_mod->entry) {
        char b[24];
        u32 e = GetLastError(), i;
        for (i = 0; i < 8; i++)
            b[i] = "0123456789ABCDEF"[(e >> (28 - 4 * i)) & 15];
        b[8] = '\r'; b[9] = '\n'; b[10] = 0;
        OutputDebugStringA("W32SKRNL program not loaded, error ");
        OutputDebugStringA(b);
    }
#endif
    if (!p->exe_mod || !p->exe_mod->entry) {
        w32s_cur_proc = prev;
        destroy_process_obj(p);
        return 0u;
    }

    /* the program's own stack, as large as its header reserves (W32M
       grows its stack 192 KB deep), and FS over the TIB (the SEH chain at
       FS:[0]) */
    {
        const u8 *img = (const u8 *)p->exe_mod->base;
        const struct pe_nt_hdrs *nt = (const struct pe_nt_hdrs *)(img + *(const u32 *)(img + 0x3C));
        u32 size = nt->OptionalHeader.SizeOfStackReserve;
        u8 *stk;
        u16 fs;
        if (size < 0x20000u)
            size = 0x20000u;            /* (at least 128 KB: Win32s 1.30c's) */
        size = (size + 0xFFFFu) & ~0xFFFFu;
        stk = (u8 *)VirtualAlloc(0, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!stk) {
            w32s_cur_proc = prev;
            destroy_process_obj(p);
            return 0u;
        }
        p->tib.StackBase = stk + size;
        p->tib.StackLimit = stk;
        fs = (u16)win16_fs_selector(&p->tib, sizeof p->tib);
        /* (WIN32S16 loads it when 16-bit code calls the program back) */
        if (fs)
            win16_call(W16OP_SETFS, 1, fs, 0, 0, 0);
        run.task = pp->htask16;
        run.esp = 0;
        run.next = run_frames;
        run_frames = &run;
        rc = w32s_run_on_stack(p->exe_mod->entry, (u32)(stk + size), fs, &run.esp);
        /* (the entry returned: the end told on the program's stack, as
           ExitProcess's) */
        if (w32s_cur_proc == p && !(p->flags & W32P_ENDING))
            w32s_run_on_stack((u32)tell_end, (u32)(stk + size), fs, &run.esp);
        for (rp = &run_frames; *rp && *rp != &run; rp = &(*rp)->next)
            ;
        if (*rp)
            *rp = run.next;
    }
    /* the entry returned, or ExitProcess came back here: the process is
       gone (ExitProcess's work done once) */
    if (w32s_cur_proc == p)
        exit_process_work();
    return rc;
}

/* the process's end: its objects freed; W32S.386 told (observed on 3.1,
   12.20: function 0Bh at a process's end, and when the last Win32 process
   ends, 01h with all 0) */
static void exit_process_work(void)
{
    struct w32_process *p = w32s_cur_proc;
    /* (not after a fault: its task is dead, W32S_TaskDied) */
    if (p)
        p->flags |= W32P_ENDING;
    if (p) {
        ut_process_end(p->pid);
        w32s_cur_proc = p->next;
        destroy_process_obj(p);
    }
    if (!proc_head)
        W32S_Shutdown();
    else
        vxd_process_end();
}

/* the process's DLLs told of its end, once, by the process itself */
static void __cdecl tell_end(void)
{
    struct w32_process *p = w32s_cur_proc;
    if (p && !(p->flags & W32P_ENDING)) {
        p->flags |= W32P_ENDING;
        loader_detach_process(p->pid);
    }
}

/**
 * @brief W32S_TaskDied: a Win32 process's task ended without its process
 *        ending (KERNEL closed it after a fault: WIN32S16's TOOLHELP
 *        notification, NFY_EXITTASK): the process's end made, as
 *        ExitProcess's. Before, the dead process stayed in the list and
 *        the next Win32 program faulted at its first callback.
 * @param htask16 the task
 * @return 1 if it was a process's, 0 if not (or already gone)
 */
u32 W32API W32S_TaskDied(u32 htask16)
{
    struct w32_process *p, *prev = w32s_cur_proc;
    struct run_frame **rp;
    /* (its frame is on a stack the next program gets) */
    for (rp = &run_frames; *rp; )
        if ((*rp)->task == (u16)htask16)
            *rp = (*rp)->next;
        else
            rp = &(*rp)->next;
    for (p = proc_head; p && p->htask16 != (u16)htask16; p = p->next)
        ;
    if (!p)
        return 0;
    w32s_cur_proc = p;
    exit_process_work();
    if (prev != p)
        w32s_cur_proc = prev;
    return 1;
}

void W32API ExitProcess(u32 uExitCode)
{
#ifdef W32SKRNL_APITRACE
    {
        void w32s_api_dump(void);
        w32s_api_dump();
    }
#endif
#ifdef W32SKRNL_TRACE
    {
        char b[24];
        u32 i;
        for (i = 0; i < 8; i++)
            b[i] = "0123456789ABCDEF"[(uExitCode >> (28 - 4 * i)) & 15];
        b[8] = '\r'; b[9] = '\n'; b[10] = 0;
        OutputDebugStringA("W32SKRNL ExitProcess ");
        OutputDebugStringA(b);
    }
#endif
    tell_end();
    exit_process_work();
    if (w32s_boot.win16 && w32s_boot.win16->exit_task)
        w32s_boot.win16->exit_task(uExitCode);
    for (;;)
        ;
}

u32 W32API TerminateProcess(u32 hProcess, u32 uExitCode)
{
    if (hProcess == INVALID_HANDLE_VAL ||
        (w32s_cur_proc && hProcess == w32s_cur_proc->pid)) {
        ExitProcess(uExitCode);
    }
    SetLastError(ERROR_INVALID_HANDLE);
    return 0u;
}

/* ---- Version, command line, environment, directories, time ---- */

char *W32API GetCommandLineA(void)
{
    static char empty[] = "";
    return (w32s_cur_proc && w32s_cur_proc->cmdline) ? w32s_cur_proc->cmdline : empty;
}

void W32API GetStartupInfoA(struct w32_startup_info *lpStartupInfo)
{
    if (!lpStartupInfo)
        return;
    k_memset(lpStartupInfo, 0, sizeof *lpStartupInfo);
    lpStartupInfo->cb = sizeof *lpStartupInfo;
    lpStartupInfo->dwFlags = 1u; /* STARTF_USESHOWWINDOW */
    lpStartupInfo->wShowWindow = w32s_cur_proc ? w32s_cur_proc->show_cmd : 1u;
    lpStartupInfo->lpTitle = (w32s_cur_proc && w32s_cur_proc->exe_mod)
                             ? w32s_cur_proc->exe_mod->path : NULL;
}

/*
 * GetVersion: observed under Win32s 1.30c on Windows 3.1 (W32T, W32M,
 * ARCHITECTURE.md 9.8) to return 80AC0A03h:
 *   bit 31 = 1 (Win32s), bits 16..30 = 00ACh (build 172 = 1.30c),
 *   low word = 0A03h (Windows 3.10 from 16-bit KERNEL GetVersion).
 */
u32 W32API GetVersion(void)
{
    u32 w16ver = 0x0A03u;
    if (w32s_boot.win16 && w32s_boot.win16->get_version)
        w16ver = w32s_boot.win16->get_version() & 0xFFFFu;
    return 0x80AC0000u | w16ver;
}

u32 W32API GetVersionExA(struct w32_osversion_info *lpVersionInfo)
{
    u32 v;
    if (!lpVersionInfo || lpVersionInfo->dwOSVersionInfoSize < sizeof *lpVersionInfo) {
        SetLastError(122);              /* ERROR_INSUFFICIENT_BUFFER (3.1's) */
        return 0u;
    }
    /* (Win32s 1.30c: its own version, 1.30, build 172, and "Retail
       version", where GetVersion gives Windows's: W32UT, [W32UT] exp=1) */
    v = GetVersion();
    lpVersionInfo->dwMajorVersion = 1u;
    lpVersionInfo->dwMinorVersion = 30u;
    lpVersionInfo->dwBuildNumber  = (v >> 16) & 0x7FFFu;
    lpVersionInfo->dwPlatformId   = 0u; /* VER_PLATFORM_WIN32s */
    k_strcpy(lpVersionInfo->szCSDVersion, "Retail version");
    return 1u;
}

u32 W32API GetCurrentProcess(void)   { return 0xFFFFFFFFu; }
u32 W32API GetCurrentProcessId(void) { return w32s_cur_proc ? w32s_cur_proc->pid : 1u; }
u32 W32API GetCurrentThread(void)    { return 0xFFFFFFFEu; }
u32 W32API GetCurrentThreadId(void)  { return w32s_cur_proc ? w32s_cur_proc->tid : 1u; }

u32 W32API GetTickCount(void)
{
    if (w32s_boot.win16 && w32s_boot.win16->get_tick_count)
        return w32s_boot.win16->get_tick_count();
    return 0u;
}

void W32API Sleep(u32 dwMilliseconds)
{
    u32 start = GetTickCount();
    if (!w32s_boot.win16 || !w32s_boot.win16->yield)
        return;
    if (!dwMilliseconds) {
        w32s_boot.win16->yield();
        return;
    }
    while (GetTickCount() - start < dwMilliseconds)
        w32s_boot.win16->yield();
}

u32 W32API SetErrorMode(u32 uMode)
{
    u32 old = w32s_cur_proc ? w32s_cur_proc->error_mode : 0u;
    if (w32s_cur_proc)
        w32s_cur_proc->error_mode = uMode;
    return old;
}

u32 W32API GetWindowsDirectoryA(char *lpBuffer, u32 uSize)
{
    if (!w32s_boot.win16 || !w32s_boot.win16->get_win_dir)
        return 0u;
    return w32s_boot.win16->get_win_dir(lpBuffer, uSize);
}

u32 W32API GetSystemDirectoryA(char *lpBuffer, u32 uSize)
{
    if (!w32s_boot.win16 || !w32s_boot.win16->get_sys_dir)
        return 0u;
    return w32s_boot.win16->get_sys_dir(lpBuffer, uSize);
}

u32 W32API GetCurrentDirectoryA(u32 nBufferLength, char *lpBuffer)
{
    if (!w32s_boot.win16 || !w32s_boot.win16->get_cur_dir)
        return 0u;
    return w32s_boot.win16->get_cur_dir(lpBuffer, nBufferLength);
}

u32 W32API SetCurrentDirectoryA(const char *lpPathName)
{
    if (!lpPathName || !w32s_boot.win16 || !w32s_boot.win16->set_cur_dir) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0u;
    }
    return w32s_boot.win16->set_cur_dir(lpPathName);
}

/* (GetEnvironmentStringsA and FreeEnvironmentStringsA are Win32s's stubs) */
static char *env_block(void)
{
    static char empty[2] = { 0, 0 };
    return (w32s_cur_proc && w32s_cur_proc->env_block) ? w32s_cur_proc->env_block : empty;
}

char *W32API GetEnvironmentStrings(void)
{
    return env_block();
}

u32 W32API GetEnvironmentVariableA(const char *lpName, char *lpBuffer, u32 nSize)
{
    const char *e;
    u32 nlen;

    if (!lpName || !lpName[0])
        return 0u;                      /* (no error set: 3.1's) */
    e = env_block();
    nlen = k_strlen(lpName);
    while (*e) {
        if (k_strnicmp(e, lpName, nlen) == 0 && e[nlen] == '=') {
            const char *val = e + nlen + 1u;
            u32 vlen = k_strlen(val);
            if (!lpBuffer || nSize < vlen + 1u)
                return vlen + 1u;
            k_memcpy(lpBuffer, val, vlen + 1u);
            return vlen;
        }
        while (*e) e++;
        e++;
    }
    SetLastError(ERROR_ENVVAR_NOT_FOUND);
    return 0u;
}

/* the block rebuilt with NAME=VALUE in NAME's place (or at the end), or
   without it (VALUE NULL); names compared without regard to case */
u32 W32API SetEnvironmentVariableA(const char *lpName, const char *lpValue)
{
    const char *e;
    char *nb, *d;
    u32 nlen, vlen, size;
    struct w32_process *p = w32s_cur_proc;

    if (!lpName || !p) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0u;
    }
    if (!lpName[0])
        return 1u;                      /* (an empty name: TRUE, nothing set; W32ALL on 3.1) */
    nlen = k_strlen(lpName);
    vlen = lpValue ? k_strlen(lpValue) : 0u;
    e = env_block();
    size = 2u + (lpValue ? nlen + 1u + vlen + 1u : 0u);
    while (*e) {
        u32 l = k_strlen(e) + 1u;
        size += l;
        e += l;
    }
    nb = (char *)sys_alloc(size);
    if (!nb) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0u;
    }
    d = nb;
    for (e = env_block(); *e; e += k_strlen(e) + 1u) {
        if (k_strnicmp(e, lpName, nlen) == 0 && e[nlen] == '=')
            continue;
        k_memcpy(d, e, k_strlen(e) + 1u);
        d += k_strlen(e) + 1u;
    }
    if (lpValue) {
        k_memcpy(d, lpName, nlen);
        d[nlen] = '=';
        k_memcpy(d + nlen + 1u, lpValue, vlen + 1u);
        d += nlen + 1u + vlen + 1u;
    }
    *d++ = 0;
    if (d == nb + 1)
        *d++ = 0;
    if (p->env_block)
        sys_free(p->env_block);
    p->env_block = nb;
    p->env_size = (u32)(d - nb);
    return 1u;
}

/* ---- Thread-Local Storage (growable, zero-one-infinity) ----
 * The slots' numbers are one set for all processes, the values each one's
 * own: DLLs written for Win32s take a slot in their first process's
 * DllMain and use its number in the others too. A slot is its module's,
 * and goes with it. */
static u32 *tls_owner;                  /* the address that took each slot, 0: free */
static u32 tls_n;

/* room for slot i in p's values */
static int tls_room(struct w32_process *p, u32 i)
{
    u32 ncap = p->tls_cap ? p->tls_cap : 64u;
    void **nv;
    if (i < p->tls_cap)
        return 1;
    while (ncap <= i)
        ncap *= 2u;
    nv = (void **)sys_zalloc(ncap * sizeof(void *));
    if (!nv)
        return 0;
    if (p->tls_vals) {
        k_memcpy(nv, p->tls_vals, p->tls_cap * sizeof(void *));
        sys_free(p->tls_vals);
    }
    p->tls_vals = nv;
    p->tls_cap = ncap;
    p->tib.TlsArray = nv;
    return 1;
}

/**
 * @brief TlsAlloc (entry.asm's, which adds its caller).
 * @param caller an address in the module that asks: the slot is its
 * @return the slot, its value 0 in every process, or FFFFFFFFh
 */
u32 W32API tls_alloc(u32 caller)
{
    struct w32_process *p = w32s_cur_proc, *q;
    u32 i;
    for (i = 0; i < tls_n && tls_owner[i]; i++)
        ;
    if (p && i == tls_n) {
        u32 n = tls_n ? tls_n * 2u : 64u;
        u32 *t = (u32 *)sys_zalloc(n * sizeof *t);
        if (t) {
            if (tls_owner) {
                k_memcpy(t, tls_owner, tls_n * sizeof *t);
                sys_free(tls_owner);
            }
            tls_owner = t;
            tls_n = n;
        }
    }
    if (!p || i == tls_n || !tls_room(p, i)) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return TLS_OUT_OF_INDEXES;
    }
    tls_owner[i] = caller ? caller : 1u;
    for (q = proc_head; q; q = q->next)
        if (i < q->tls_cap)
            q->tls_vals[i] = NULL;
    return i;
}

/* a module at [from, to) is gone: its slots free */
void tls_module_gone(u32 from, u32 to)
{
    u32 i;
    for (i = 0; i < tls_n; i++)
        if (tls_owner[i] >= from && tls_owner[i] < to)
            tls_owner[i] = 0;
}

u32 W32API TlsFree(u32 dwTlsIndex)
{
    if (dwTlsIndex >= tls_n || !tls_owner[dwTlsIndex]) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0u;
    }
    tls_owner[dwTlsIndex] = 0;
    return 1u;
}

void *W32API TlsGetValue(u32 dwTlsIndex)
{
    struct w32_process *p = w32s_cur_proc;
    if (!p || dwTlsIndex >= p->tls_cap || !tls_owner[dwTlsIndex]) {
        SetLastError(ERROR_SUCCESS);   /* (an index not allocated: 0, no error: 3.1's) */
        return NULL;
    }
    SetLastError(ERROR_SUCCESS);
    return p->tls_vals[dwTlsIndex];
}

u32 W32API TlsSetValue(u32 dwTlsIndex, void *lpTlsValue)
{
    struct w32_process *p = w32s_cur_proc;
    if (!p || dwTlsIndex >= tls_n || !tls_owner[dwTlsIndex] || !tls_room(p, dwTlsIndex))
        return 1u;                      /* (an index not allocated: TRUE, nothing kept: 3.1's) */
    p->tls_vals[dwTlsIndex] = lpTlsValue;
    return 1u;
}

/* ---- Critical sections and Interlocked operations (single-threaded Win32s) ---- */

void W32API InitializeCriticalSection(struct w32_crit_sec *cs)
{
    if (!cs)
        return;
    k_memset(cs, 0, sizeof *cs);
    cs->LockCount = -1;
}

void W32API DeleteCriticalSection(struct w32_crit_sec *cs)
{
    if (!cs)
        return;
    k_memset(cs, 0, sizeof *cs);
}

void W32API EnterCriticalSection(struct w32_crit_sec *cs)
{
    if (!cs)
        return;
    cs->LockCount++;
    cs->RecursionCount++;
    cs->OwningThread = GetCurrentThreadId();
}

void W32API LeaveCriticalSection(struct w32_crit_sec *cs)
{
    if (!cs)
        return;
    if (cs->RecursionCount > 0)
        cs->RecursionCount--;
    if (cs->RecursionCount == 0)
        cs->OwningThread = 0u;
    cs->LockCount--;
}

s32 W32API InterlockedIncrement(volatile s32 *lpAddend)
{
    return w32s_interlocked_inc(lpAddend);
}

s32 W32API InterlockedDecrement(volatile s32 *lpAddend)
{
    return w32s_interlocked_dec(lpAddend);
}

s32 W32API InterlockedExchange(volatile s32 *Target, s32 Value)
{
    return w32s_interlocked_xchg(Target, Value);
}

/* ---- Debugging & fatal exit ---- */

void W32API OutputDebugStringA(const char *lpOutputString)
{
    if (lpOutputString && w32s_boot.win16 && w32s_boot.win16->output_debug_string)
        w32s_boot.win16->output_debug_string(lpOutputString);
}

void W32API DebugBreak(void)
{
    w32s_debug_break();
}

void W32API FatalAppExitA(u32 uAction, const char *lpMessageText)
{
    const char *msg = (lpMessageText && lpMessageText[0])
                      ? lpMessageText : "w16: fatal application exit";
    (void)uAction;
    if (w32s_boot.win16 && w32s_boot.win16->fatal_app_exit)
        w32s_boot.win16->fatal_app_exit(msg);
    ExitProcess(1u);
}

/* ---- Win32 string and code-page conversion helpers ---- */

s32 W32API lstrlenA(const char *lpString)
{
    return (s32)k_strlen(lpString);
}

char *W32API lstrcpyA(char *lpString1, const char *lpString2)
{
    if (!lpString1 || !lpString2)
        return NULL;
    return k_strcpy(lpString1, lpString2);
}

char *W32API lstrcpynA(char *lpString1, const char *lpString2, s32 iMaxLength)
{
    s32 i;
    if (!lpString1 || !lpString2)
        return NULL;
    if (iMaxLength <= 0)
        return lpString1;               /* (nothing copied, the buffer back: 3.1's) */
    for (i = 0; i + 1 < iMaxLength && lpString2[i]; i++)
        lpString1[i] = lpString2[i];
    lpString1[i] = 0;
    return lpString1;
}

char *W32API lstrcatA(char *lpString1, const char *lpString2)
{
    u32 n;
    if (!lpString1 || !lpString2)
        return NULL;
    n = k_strlen(lpString1);
    k_strcpy(lpString1 + n, lpString2);
    return lpString1;
}

s32 W32API lstrcmpA(const char *lpString1, const char *lpString2)
{
    if (!lpString1 && !lpString2) return 0;
    if (!lpString1) return -1;
    if (!lpString2) return 1;
    return (s32)k_strcmp(lpString1, lpString2);
}

s32 W32API lstrcmpiA(const char *lpString1, const char *lpString2)
{
    if (!lpString1 && !lpString2) return 0;
    if (!lpString1) return -1;
    if (!lpString2) return 1;
    return (s32)k_stricmp(lpString1, lpString2);
}

/*
 * UNVERIFIED: Win32s 1.30c maps NLS table files (.NLS) via W32S 0Dh/11h/13h
 * at startup for full code-page conversion (12.20). Here we provide basic
 * byte-to-UTF-16LE / UTF-16LE-to-byte conversion (ASCII / ISO-8859-1) until
 * NLS table loading is wired up.
 */
/* Windows code page 1252's 80h-9Fh as Unicode (the published table as it
   stood before 1998: no euro at 80h, nor Z and z with caron at 8Eh and
   9Eh; those and the unassigned ones map to the same code). Photoshop
   4.0.1's splash, "PANTONE CALIBRATED" with U+2122 in its UTF-16
   resource, showed "?" where Win32s 1.30c shows the trade mark (99h). */
static const u16 cp1252_hi[32] = {
    0x0080, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x008E, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x009E, 0x0178
};

/** @brief Whether a code page argument means the ANSI one (CP_ACP, 1252). */
static int ansi_cp(u32 cp)
{
    return cp == 0 || cp == 1252 || cp == 3;    /* (3: CP_THREAD_ACP) */
}

s32 W32API MultiByteToWideChar(u32 CodePage, u32 dwFlags, const char *lpMultiByteStr,
                               s32 cbMultiByte, u16 *lpWideCharStr, s32 cchWideChar)
{
    s32 len, i;
    (void)CodePage;
    (void)dwFlags;
    if (!lpMultiByteStr || cbMultiByte == 0 || cchWideChar < 0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    len = cbMultiByte < 0 ? (s32)k_strlen(lpMultiByteStr) + 1 : cbMultiByte;
    if (cchWideChar == 0)
        return len;
    if (!lpWideCharStr || cchWideChar < len) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    for (i = 0; i < len; i++) {
        u8 c = (u8)lpMultiByteStr[i];
        lpWideCharStr[i] = ansi_cp(CodePage) && c >= 0x80 && c < 0xA0 ? cp1252_hi[c - 0x80] : (u16)c;
    }
    return len;
}

s32 W32API WideCharToMultiByte(u32 CodePage, u32 dwFlags, const u16 *lpWideCharStr,
                               s32 cchWideChar, char *lpMultiByteStr, s32 cbMultiByte,
                               const char *lpDefaultChar, u32 *lpUsedDefaultChar)
{
    s32 len, i;
    char defc = (lpDefaultChar && lpDefaultChar[0]) ? lpDefaultChar[0] : '?';
    u32 used_def = 0u;

    (void)CodePage;
    (void)dwFlags;
    if (!lpWideCharStr || cchWideChar == 0 || cbMultiByte < 0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (cchWideChar < 0) {
        len = 0;
        while (lpWideCharStr[len])
            len++;
        len++;
    } else {
        len = cchWideChar;
    }
    if (cbMultiByte == 0)
        return len;
    if (!lpMultiByteStr || cbMultiByte < len) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    for (i = 0; i < len; i++) {
        u16 w = lpWideCharStr[i];
        u32 k;
        if (ansi_cp(CodePage) && w > 0xFFu) {
            for (k = 0; k < 32 && cp1252_hi[k] != w; k++)
                ;
            if (k < 32) {
                lpMultiByteStr[i] = (char)(u8)(0x80 + k);
                continue;
            }
        }
        if (w <= 0xFFu && !(ansi_cp(CodePage) && w >= 0x80u && w < 0xA0u && cp1252_hi[w - 0x80] != w)) {
            lpMultiByteStr[i] = (char)(u8)w;
        } else {
            lpMultiByteStr[i] = defc;
            used_def = 1u;
        }
    }
    if (lpUsedDefaultChar)
        *lpUsedDefaultChar = used_def;
    return len;
}
