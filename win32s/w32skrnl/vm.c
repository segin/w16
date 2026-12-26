/*
 * vm.c - Win32 virtual memory, file mapping and pointer-validation APIs
 * for w16's W32SKRNL.DLL, built directly on W32S.386 PM API functions
 * 06h, 07h, 08h, 09h, 0Dh, 0Fh, 11h, 12h and 13h (ARCHITECTURE.md 12.20).
 */
#include "w32skrnl.h"

/* Named and unnamed file mappings and active mapped views: linked lists
 * on the internal system heap (no fixed limit: zero-one-infinity). */
static struct w32_mapping *mapping_head;
static struct w32_view    *view_head;

/* ---- Virtual memory (06h, 07h, 08h, 09h) ---- */

void *W32API VirtualAlloc(void *lpAddress, u32 dwSize, u32 flAllocationType, u32 flProtect)
{
    u32 lin_in = lpAddress ? W32_TO_LIN(lpAddress) : 0;
    u32 lin_out = 0;
    u32 st;

    if (!(flAllocationType & (MEM_COMMIT | MEM_RESERVE))) {
        SetLastError(ERROR_INVALID_PARAMETER);  /* (3.1's, before the device) */
        return NULL;
    }
    st = vxd_virtual_alloc(lin_in, dwSize, flAllocationType, flProtect, &lin_out);
    if (st != STATUS_SUCCESS || !lin_out) {
        SetLastError(ntstatus_to_win32(st ? st : STATUS_NO_MEMORY));
        return NULL;
    }
    return (void *)LIN_TO_W32(lin_out);
}

u32 W32API VirtualFree(void *lpAddress, u32 dwSize, u32 dwFreeType)
{
    u32 ok = 0;
    u32 st;

    if (!lpAddress) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!(dwFreeType & (MEM_DECOMMIT | MEM_RELEASE))) {
        SetLastError(1);                /* (3.1's: ERROR_INVALID_FUNCTION) */
        return 0;
    }
    if ((dwFreeType & MEM_RELEASE) && dwSize != 0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    st = vxd_virtual_free(W32_TO_LIN(lpAddress), dwSize, dwFreeType, &ok);
    if (st != STATUS_SUCCESS || !ok) {
        SetLastError(ntstatus_to_win32(st ? st : STATUS_MEMORY_NOT_ALLOCATED));
        return 0;
    }
    return 1u;
}

u32 W32API VirtualProtect(void *lpAddress, u32 dwSize, u32 flNewProtect, u32 *lpflOldProtect)
{
    u32 ok = 0;
    u32 st;

    if (!lpflOldProtect || !dwSize) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    st = vxd_virtual_protect(W32_TO_LIN(lpAddress), dwSize, flNewProtect, lpflOldProtect, &ok);
    if (st != STATUS_SUCCESS || !ok) {
        SetLastError(st ? ntstatus_to_win32(st) : ERROR_INVALID_ADDRESS);
        return 0;
    }
    return 1u;
}

u32 W32API VirtualQuery(const void *lpAddress, struct w32_mbi *lpBuffer, u32 dwLength)
{
    u32 bytes = 0;
    u32 st;

    if (!lpBuffer) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    st = vxd_virtual_query(W32_TO_LIN(lpAddress), lpBuffer, dwLength, &bytes);
    if (st != STATUS_SUCCESS) {
        SetLastError(ntstatus_to_win32(st));
        return 0;
    }
    return bytes;
}

void W32API GetSystemInfo(struct w32_system_info *lpSystemInfo)
{
    if (!lpSystemInfo)
        return;
    k_memset(lpSystemInfo, 0, sizeof *lpSystemInfo);
    lpSystemInfo->dwPageSize = PAGE_SIZE;
    /* UNVERIFIED: exact min/max application addresses and processor type
     * reported by Win32s 1.30c's GetSystemInfo (a probe calling GetSystemInfo
     * on Windows 3.1 with Win32s 1.30c would settle them). */
    lpSystemInfo->lpMinimumApplicationAddress = (void *)0x00010000u;
    lpSystemInfo->lpMaximumApplicationAddress = (void *)0xBFFFFFFFu;
    lpSystemInfo->dwActiveProcessorMask = 1u;
    lpSystemInfo->dwNumberOfProcessors = 1u;
    lpSystemInfo->dwProcessorType = 386u;
    lpSystemInfo->dwAllocationGranularity = ALLOC_GRAN;
    lpSystemInfo->wProcessorLevel = 3u;
    lpSystemInfo->wProcessorRevision = 0u;
}

/* ---- File mappings (0Dh, 0Fh, 11h, 12h, 13h) ---- */

static struct w32_mapping *find_mapping_by_name(const char *name)
{
    struct w32_mapping *m;
    if (!name || !name[0])
        return NULL;
    for (m = mapping_head; m; m = m->next)
        if (m->name && k_strcmp(m->name, name) == 0)
            return m;
    return NULL;
}

static void unlink_mapping(struct w32_mapping *target)
{
    struct w32_mapping **pp;
    for (pp = &mapping_head; *pp; pp = &(*pp)->next) {
        if (*pp == target) {
            *pp = target->next;
            return;
        }
    }
}

void vm_close_mapping_obj(struct w32_mapping *m)
{
    u32 cookie = 0;
    if (!m)
        return;
    if (m->refcount > 1u) {
        m->refcount--;
        return;
    }
    vxd_close_mapping(m->vxd_id, &cookie);
    unlink_mapping(m);
    if (m->name)
        sys_free(m->name);
    sys_free(m);
}

u32 W32API CreateFileMappingA(u32 hFile, void *lpAttributes, u32 flProtect,
                              u32 dwMaximumSizeHigh, u32 dwMaximumSizeLow,
                              const char *lpName)
{
    struct w32_mapping *m;
    u32 dos_h;
    u32 size_pair[2];
    u32 *sp = NULL;
    u32 prot = flProtect & 0xFFFFu;
    u32 sec_flags = flProtect & 0xFFFF0000u;
    u32 vxd_id = 0;
    u32 st;
    u32 h;
    u32 pid = w32s_cur_proc ? w32s_cur_proc->pid : 0;
    u32 pdb = w32s_cur_proc ? (u32)w32s_cur_proc->pdb_sel : 0;

    (void)lpAttributes;
    if (!sec_flags)
        sec_flags = SEC_COMMIT;

    /* Win32 SDK: if a named mapping already exists, return a handle to it
     * and set ERROR_ALREADY_EXISTS. */
    if (lpName && lpName[0]) {
        m = find_mapping_by_name(lpName);
        if (m) {
            h = handle_alloc(HND_MAPPING, pid, 0, flProtect, m);
            if (!h) {
                SetLastError(ERROR_NOT_ENOUGH_MEMORY);
                return 0;
            }
            m->refcount++;
            SetLastError(ERROR_ALREADY_EXISTS);
            return h;
        }
    }

    if (hFile == INVALID_HANDLE_VAL) {
        dos_h = INVALID_HANDLE_VAL;
        if (!dwMaximumSizeLow && !dwMaximumSizeHigh) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return 0;
        }
    } else {
        struct w32_handle *fh = handle_get(hFile);
        if (!fh || fh->kind != HND_FILE) {
            SetLastError(ERROR_INVALID_HANDLE);
            return 0;
        }
        dos_h = fh->dos_h;
    }

    if (dwMaximumSizeLow || dwMaximumSizeHigh) {
        size_pair[0] = dwMaximumSizeLow;
        size_pair[1] = dwMaximumSizeHigh;
        sp = size_pair;
    }

    m = (struct w32_mapping *)sys_zalloc(sizeof *m);
    if (!m) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    if (lpName && lpName[0]) {
        m->name = sys_strdup(lpName);
        if (!m->name) {
            sys_free(m);
            SetLastError(ERROR_NOT_ENOUGH_MEMORY);
            return 0;
        }
    }

    st = vxd_create_mapping(&vxd_id, (u32)m, sp, prot, sec_flags, dos_h, pdb);
    if (st != STATUS_SUCCESS || !vxd_id) {
        if (m->name)
            sys_free(m->name);
        sys_free(m);
        SetLastError(ntstatus_to_win32(st ? st : STATUS_INSUFFICIENT_RESOURCES));
        return 0;
    }

    m->vxd_id = vxd_id;
    m->refcount = 1u;
    m->protect = prot;
    m->size_lo = dwMaximumSizeLow || dwMaximumSizeHigh || hFile == INVALID_HANDLE_VAL
               ? dwMaximumSizeLow : GetFileSize(hFile, NULL);
    m->size_hi = dwMaximumSizeHigh;
    m->next = mapping_head;
    mapping_head = m;

    h = handle_alloc(HND_MAPPING, pid, 0, flProtect, m);
    if (!h) {
        vm_close_mapping_obj(m);
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    SetLastError(ERROR_SUCCESS);
    return h;
}

u32 W32API OpenFileMappingA(u32 dwDesiredAccess, u32 bInheritHandle, const char *lpName)
{
    struct w32_mapping *m;
    u32 h;
    u32 pid = w32s_cur_proc ? w32s_cur_proc->pid : 0;

    (void)bInheritHandle;
    if (!lpName || !lpName[0]) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    m = find_mapping_by_name(lpName);
    if (!m) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return 0;
    }
    h = handle_alloc(HND_MAPPING, pid, 0, dwDesiredAccess, m);
    if (!h) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    m->refcount++;
    SetLastError(ERROR_SUCCESS);
    return h;
}

void *W32API MapViewOfFileEx(u32 hFileMappingObject, u32 dwDesiredAccess,
                             u32 dwFileOffsetHigh, u32 dwFileOffsetLow,
                             u32 dwNumberOfBytesToMap, void *lpBaseAddress)
{
    struct w32_handle *mh;
    struct w32_view *v;
    u32 prot;
    u32 view_lin = 0;
    u32 mapped_size = 0;
    u32 st;
    u32 pid = w32s_cur_proc ? w32s_cur_proc->pid : 0;

    /* UNVERIFIED: whether W32S.386 11h supports a caller-supplied base address
     * for MapViewOfFileEx; win386/vxd/w32s.c always chooses the view address. */
    (void)lpBaseAddress;
    mh = handle_get(hFileMappingObject);
    if (!mh || mh->kind != HND_MAPPING || !mh->map) {
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
    if (dwDesiredAccess & FILE_MAP_COPY)
        prot = PAGE_WRITECOPY;
    else if (dwDesiredAccess & FILE_MAP_WRITE)
        prot = PAGE_READWRITE;
    else if (dwDesiredAccess & FILE_MAP_READ)
        prot = PAGE_READONLY;
    else {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }

    /* (the device takes 0 for the whole mapping only: from an offset, the
     * rest of it) */
    if (!dwNumberOfBytesToMap && dwFileOffsetLow && mh->map->size_lo > dwFileOffsetLow)
        dwNumberOfBytesToMap = mh->map->size_lo - dwFileOffsetLow;
    st = vxd_map_view(mh->map->vxd_id, dwFileOffsetLow, dwFileOffsetHigh,
                      dwNumberOfBytesToMap, dwDesiredAccess, prot,
                      &view_lin, &mapped_size);
    if (st != STATUS_SUCCESS || !view_lin) {
        SetLastError(ntstatus_to_win32(st ? st : STATUS_INSUFFICIENT_RESOURCES));
        return NULL;
    }

    v = (struct w32_view *)sys_zalloc(sizeof *v);
    if (v) {
        v->lin_addr = view_lin;
        v->w32_addr = LIN_TO_W32(view_lin) + (dwFileOffsetLow & (PAGE_SIZE - 1u));
        v->size = mapped_size;
        v->owner_pid = pid;
        v->next = view_head;
        view_head = v;
    }
    return (void *)(LIN_TO_W32(view_lin) + (dwFileOffsetLow & (PAGE_SIZE - 1u)));
}

void *W32API MapViewOfFile(u32 hFileMappingObject, u32 dwDesiredAccess,
                           u32 dwFileOffsetHigh, u32 dwFileOffsetLow,
                           u32 dwNumberOfBytesToMap)
{
    return MapViewOfFileEx(hFileMappingObject, dwDesiredAccess,
                           dwFileOffsetHigh, dwFileOffsetLow,
                           dwNumberOfBytesToMap, NULL);
}

u32 W32API UnmapViewOfFile(const void *lpBaseAddress)
{
    struct w32_view **pp;
    struct w32_view *found = NULL;
    u32 lin;
    u32 w32;
    u32 sz = 0;

    if (!lpBaseAddress) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    for (pp = &view_head; *pp; pp = &(*pp)->next) {
        if ((*pp)->w32_addr == (u32)lpBaseAddress) {
            found = *pp;
            *pp = found->next;
            break;
        }
    }
    if (found) {
        lin = found->lin_addr;
        w32 = found->w32_addr;
        sys_free(found);
    } else {
        w32 = (u32)lpBaseAddress;
        lin = W32_TO_LIN(w32 & ~(PAGE_SIZE - 1u));
    }

    /* Observed two-step unmap sequence on Windows 3.1 (12.20): 13h then 12h. */
    vxd_unmap_view_query(lin, &sz);
    if (!found && !sz) {
        SetLastError(1);                /* no view there (3.1's: W32ALL) */
        return 0;
    }
    vxd_unmap_view_end(lin, w32);
    return 1u;
}

/* is it in one of the views? */
int vm_is_view(u32 w32)
{
    struct w32_view *v;
    for (v = view_head; v; v = v->next)
        if (w32 >= v->w32_addr && w32 - v->w32_addr < (v->size ? v->size : 1u))
            return 1;
    return 0;
}

void vm_cleanup_process(u32 pid)
{
    struct w32_view **pp = &view_head;
    while (*pp) {
        struct w32_view *v = *pp;
        if (v->owner_pid == pid) {
            u32 sz = 0;
            *pp = v->next;
            vxd_unmap_view_query(v->lin_addr, &sz);
            vxd_unmap_view_end(v->lin_addr, v->w32_addr);
            sys_free(v);
        } else {
            pp = &v->next;
        }
    }
}

/* ---- Pointer validation (built on VirtualQuery, never faults) ---- */

static u32 check_range(const void *lp, u32 ucb, int write)
{
    u32 a = (u32)lp;
    u32 end;
    struct w32_mbi m;

    if (!ucb)
        return 0;
    if (!lp || a + ucb < a)
        return 1u;
    end = a + ucb;
    while (a < end) {
        u32 p;
        if (VirtualQuery((const void *)a, &m, sizeof m) < sizeof m)
            return 1u;
        if (m.State != MEM_COMMIT)
            return 1u;
        p = m.Protect & 0xFFu;
        if (p == PAGE_NOACCESS || (m.Protect & PAGE_GUARD))
            return 1u;
        if (write && p != PAGE_READWRITE && p != PAGE_WRITECOPY &&
            p != PAGE_EXECUTE_READWRITE && p != PAGE_EXECUTE_WRITECOPY)
            return 1u;
        if (m.RegionSize == 0 || (u32)m.BaseAddress + m.RegionSize <= a)
            return 1u;
        a = (u32)m.BaseAddress + m.RegionSize;
    }
    return 0;
}

u32 W32API IsBadReadPtr(const void *lp, u32 ucb)
{
    return check_range(lp, ucb, 0);
}

u32 W32API IsBadWritePtr(void *lp, u32 ucb)
{
    return check_range(lp, ucb, 1);
}

u32 W32API IsBadCodePtr(const void *lpfn)
{
    return check_range(lpfn, 1u, 0);
}

u32 W32API IsBadStringPtrA(const char *lpsz, u32 ucchMax)
{
    u32 i;
    if (!ucchMax)
        return 0;
    if (!lpsz)
        return 1u;
    for (i = 0; i < ucchMax; i++) {
        if (check_range(lpsz + i, 1u, 0))
            return 1u;
        if (!lpsz[i])
            return 0;
    }
    return 0;
}
