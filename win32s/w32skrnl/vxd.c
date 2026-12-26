/*
 * vxd.c - W32S.386 PM API client layer (device 002Dh), kernel bootstrap,
 * status translation and freestanding helpers for w16's W32SKRNL.DLL.
 *
 * Every W32S.386 function number, register assignment and stack parameter
 * block layout here matches the run-time observations recorded in
 * ARCHITECTURE.md 12.20 and implemented in w16's device win386/vxd/w32s.c.
 */
#include "w32skrnl.h"

struct w32s_boot_info w32s_boot;
int w32s_initialized;
static u32 boot_last_error;

/* ---- freestanding memory and string helpers (no CRT: -zl) ---- */

void *k_memset(void *dst, int c, u32 n)
{
    u8 *p = (u8 *)dst;
    while (n--)
        *p++ = (u8)c;
    return dst;
}

void *k_memcpy(void *dst, const void *src, u32 n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    while (n--)
        *d++ = *s++;
    return dst;
}

void *k_memmove(void *dst, const void *src, u32 n)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if (d < s) {
        while (n--)
            *d++ = *s++;
    } else if (d > s) {
        d += n;
        s += n;
        while (n--)
            *--d = *--s;
    }
    return dst;
}

u32 k_strlen(const char *s)
{
    u32 n = 0;
    if (!s)
        return 0;
    while (s[n])
        n++;
    return n;
}

char *k_strcpy(char *dst, const char *src)
{
    char *r = dst;
    while ((*dst++ = *src++) != 0)
        ;
    return r;
}

int k_strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (int)(u8)*a - (int)(u8)*b;
}

static u8 up_ascii(u8 c)
{
    return (c >= 'a' && c <= 'z') ? (u8)(c - 32u) : c;
}

int k_stricmp(const char *a, const char *b)
{
    while (*a && up_ascii((u8)*a) == up_ascii((u8)*b)) {
        a++;
        b++;
    }
    return (int)up_ascii((u8)*a) - (int)up_ascii((u8)*b);
}

int k_strnicmp(const char *a, const char *b, u32 n)
{
    while (n && *a && up_ascii((u8)*a) == up_ascii((u8)*b)) {
        a++;
        b++;
        n--;
    }
    if (!n)
        return 0;
    return (int)up_ascii((u8)*a) - (int)up_ascii((u8)*b);
}

/* ---- NTSTATUS and DOS error translation ---- */

/*
 * Convert an NTSTATUS returned in EAX by W32S.386 into a Win32 error code.
 * Observed on Windows 3.1 with Win32s 1.30c (W32M, ARCHITECTURE.md 12.20):
 *   - C000000Dh (VirtualAlloc size 0)      -> 1 (ERROR_INVALID_FUNCTION)
 *   - C0000018h (VirtualAlloc at 20000000h)-> 8 (ERROR_NOT_ENOUGH_MEMORY)
 *   - C00000A0h (VirtualFree bad address)  -> 9 (ERROR_INVALID_BLOCK)
 * Other mappings follow documented NTSTATUS->Win32 equivalences (UNVERIFIED
 * whether Win32s 1.30c returns another code for them).
 */
u32 ntstatus_to_win32(u32 status)
{
    switch (status) {
    case STATUS_SUCCESS:                return ERROR_SUCCESS;
    case STATUS_INVALID_PARAMETER:      return ERROR_INVALID_FUNCTION;  /* observed: 1 */
    case STATUS_CONFLICTING_ADDRESSES:  return ERROR_NOT_ENOUGH_MEMORY; /* observed: 8 */
    case STATUS_NO_MEMORY:              return ERROR_NOT_ENOUGH_MEMORY; /* UNVERIFIED */
    case STATUS_INSUFFICIENT_RESOURCES: return ERROR_NOT_ENOUGH_MEMORY; /* UNVERIFIED */
    case STATUS_MEMORY_NOT_ALLOCATED:   return ERROR_INVALID_BLOCK;     /* observed: 9 */
    case STATUS_ACCESS_VIOLATION:       return ERROR_NOACCESS;          /* UNVERIFIED */
    case 0xC000001Fu:                   /* a view's size */
    case 0xC000004Eu:                   /* more access than the mapping has */
                                        return ERROR_ACCESS_DENIED;
    default:                            return ERROR_INVALID_FUNCTION;  /* every other: 1 */
    }
}

u32 dos_err_to_win32(u32 dos_err)
{
    /* MS-DOS INT 21h extended error codes 1..80 match Win32 ERROR_* codes. */
    return dos_err ? dos_err : ERROR_INVALID_FUNCTION;
}

/* ---- GetLastError / SetLastError ---- */

u32 W32API GetLastError(void)
{
    return w32s_cur_proc ? w32s_cur_proc->tib.LastErrorValue : boot_last_error;
}

void W32API SetLastError(u32 err)
{
    if (w32s_cur_proc)
        w32s_cur_proc->tib.LastErrorValue = err;
    else
        boot_last_error = err;
}

/* ---- Low-level W32S.386 PM API bridge ---- */

int vxd_call(struct w32s_vxd_regs *r)
{
    if (!w32s_boot.vxd_thunk_off) {
        r->eax = STATUS_ACCESS_VIOLATION;
        r->eflags = 1u;
        return 0;
    }
    w32s_vxd_call_asm(w32s_boot.vxd_thunk_off, w32s_boot.vxd_thunk_sel, r);
    return (r->eflags & 1u) == 0;
}

/* Function 01h: register W32SKRNL's exception buffer, exception entry,
 * flat selectors, KERNEL DOS-call proc and CurTDB pointer (12.20). */
int vxd_register_kernel(u32 fault_lin, u32 exc_w32, u16 flat_cs, u16 flat_ds,
                        u32 dos_proc, u32 curtdb_ptr)
{
    struct w32s_vxd_regs r;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0001u;
    r.ebx = fault_lin;
    r.ecx = ((u32)flat_ds << 16) | (u32)flat_cs;
    r.edx = exc_w32;
    r.esi = dos_proc;
    r.edi = curtdb_ptr;
    return vxd_call(&r) && r.eax == 0;
}

/* Function 01h with all registers zero: W32SKRNL shutting down (12.20). */
void vxd_unregister_kernel(void)
{
    struct w32s_vxd_regs r;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0001u;
    vxd_call(&r);
}

/* Function 06h: VirtualAlloc.
 * Block on stack (linear in EDX):
 *   [0] linear ptr to [5], [1] lin addr, [2] size, [3] type, [4] prot, [5] out. */
u32 vxd_virtual_alloc(u32 lin, u32 size, u32 type, u32 prot, u32 *out_lin)
{
    u32 blk[6];
    struct w32s_vxd_regs r;
    blk[0] = W32_TO_LIN(&blk[5]);
    blk[1] = lin;
    blk[2] = size;
    blk[3] = type;
    blk[4] = prot;
    blk[5] = 0;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0006u;
    r.edx = W32_TO_LIN(blk);
    vxd_call(&r);
    if (out_lin)
        *out_lin = blk[5];
    return r.eax;
}

/* Function 07h: VirtualFree.
 * Block: [0] linear ptr to [4], [1] lin addr, [2] size, [3] free_type, [4] out ok. */
u32 vxd_virtual_free(u32 lin, u32 size, u32 free_type, u32 *out_ok)
{
    u32 blk[5];
    struct w32s_vxd_regs r;
    blk[0] = W32_TO_LIN(&blk[4]);
    blk[1] = lin;
    blk[2] = size;
    blk[3] = free_type;
    blk[4] = 0;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0007u;
    r.edx = W32_TO_LIN(blk);
    vxd_call(&r);
    if (out_ok)
        *out_ok = blk[4];
    return r.eax;
}

/* Function 08h: VirtualProtect.
 * Block: [0] linear ptr to [5], [1] lin addr, [2] size, [3] new_prot,
 *        [4] linear ptr to old_prot, [5] out ok. */
u32 vxd_virtual_protect(u32 lin, u32 size, u32 new_prot, u32 *old_prot, u32 *out_ok)
{
    u32 blk[6];
    u32 old_val = 0;
    struct w32s_vxd_regs r;
    blk[0] = W32_TO_LIN(&blk[5]);
    blk[1] = lin;
    blk[2] = size;
    blk[3] = new_prot;
    blk[4] = old_prot ? W32_TO_LIN(&old_val) : 0;
    blk[5] = 0;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0008u;
    r.edx = W32_TO_LIN(blk);
    vxd_call(&r);
    if (old_prot && blk[5])
        *old_prot = old_val;
    if (out_ok)
        *out_ok = blk[5];
    return r.eax;
}

/* Function 09h: VirtualQuery.
 * Block: [0] linear ptr to [4], [1] lin addr, [2] linear ptr to MBI,
 *        [3] length, [4] out bytes written. MBI receives Win32 addresses. */
u32 vxd_virtual_query(u32 lin, struct w32_mbi *mbi, u32 len, u32 *out_bytes)
{
    u32 blk[5];
    struct w32s_vxd_regs r;
    blk[0] = W32_TO_LIN(&blk[4]);
    blk[1] = lin;
    blk[2] = W32_TO_LIN(mbi);
    blk[3] = len;
    blk[4] = 0;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0009u;
    r.edx = W32_TO_LIN(blk);
    vxd_call(&r);
    if (out_bytes)
        *out_bytes = blk[4];
    return r.eax;
}

/* Function 0Ah: the reservation at lin gets the owner task, 0 for nobody (12.20). */
void vxd_lock_shared(u32 rec, u32 lin, u32 task)
{
    struct w32s_vxd_regs r;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x000Au;
    r.ebx = rec;
    r.ecx = task;
    r.edx = lin;
    vxd_call(&r);
}

/* Function 04h: register a PE image with W32S.386 so 02h can read and
 * relocate its sections (12.20, win386/vxd/w32s.c). */
u32 vxd_register_image(u32 *rec_w32, u32 pe_w32, u32 img_num, u32 proc_w32)
{
    struct w32s_vxd_regs r;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0004u;
    r.esi = (u32)rec_w32;
    r.edi = pe_w32;
    r.ecx = img_num;
    r.edx = proc_w32;
    if (!vxd_call(&r))
        return 0;
    return r.eax;
}

/* Function 02h: load and relocate one section of a registered PE image. */
int vxd_load_section(u32 lin_addr, u32 vsize, u32 raw_size, u32 sh_w32)
{
    struct w32s_vxd_regs r;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0002u;
    r.edx = lin_addr;
    r.ecx = vsize;
    r.edi = raw_size;
    r.esi = sh_w32;
    return vxd_call(&r) && r.eax == 0;
}

/* Function 05h: unregister an unloaded PE image. */
void vxd_unload_image(u32 lin_base, u32 w32_base, u32 img_num)
{
    struct w32s_vxd_regs r;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0005u;
    r.edx = lin_base;
    r.esi = w32_base;
    r.edi = img_num;
    vxd_call(&r);
}

/* Function 0Dh: CreateFileMapping. */
u32 vxd_create_mapping(u32 *out_id, u32 cookie, u32 *size_pair, u32 prot,
                       u32 sec_flags, u32 dos_h, u32 pdb_sel)
{
    u32 blk[8];
    u32 id = 0;
    struct w32s_vxd_regs r;
    blk[0] = W32_TO_LIN(&id);
    blk[1] = 0;
    blk[2] = cookie;
    blk[3] = size_pair ? W32_TO_LIN(size_pair) : 0;
    blk[4] = prot;
    blk[5] = sec_flags;
    blk[6] = dos_h;
    blk[7] = pdb_sel;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x000Du;
    r.edx = W32_TO_LIN(blk);
    vxd_call(&r);
    if (out_id)
        *out_id = id;
    return r.eax;
}

/* Function 0Fh: close a file mapping object. */
u32 vxd_close_mapping(u32 id, u32 *out_cookie)
{
    u32 blk[2];
    u32 cookie = 0;
    struct w32s_vxd_regs r;
    blk[0] = id;
    blk[1] = W32_TO_LIN(&cookie);
    k_memset(&r, 0, sizeof r);
    r.eax = 0x000Fu;
    r.edx = W32_TO_LIN(blk);
    vxd_call(&r);
    if (out_cookie)
        *out_cookie = cookie;
    return r.eax;
}

/* Function 11h: MapViewOfFile. */
u32 vxd_map_view(u32 id, u32 off_lo, u32 off_hi, u32 bytes, u32 access,
                 u32 prot, u32 *out_lin, u32 *out_mapped)
{
    u32 blk[10];
    u32 spec[3];
    u32 view_lin = 0;
    struct w32s_vxd_regs r;
    spec[0] = off_lo;
    spec[1] = off_hi;
    spec[2] = bytes;
    k_memset(blk, 0, sizeof blk);
    blk[0] = id;
    blk[2] = W32_TO_LIN(&view_lin);
    blk[5] = W32_TO_LIN(spec);
    blk[6] = W32_TO_LIN(&spec[2]);
    blk[9] = prot;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0011u;
    r.edx = W32_TO_LIN(blk);
    r.esi = access;
    r.edi = prot;
    vxd_call(&r);
    if (out_lin)
        *out_lin = view_lin;
    if (out_mapped)
        *out_mapped = spec[2];
    return r.eax;
}

/* Function 13h: FlushViewOfFile (all of the view; its size comes back, 0
 * where no view is). */
u32 vxd_unmap_view_query(u32 lin, u32 *out_size)
{
    u32 blk[4];
    u32 sz = 0, at = lin;
    struct w32s_vxd_regs r;
    blk[0] = 0;
    blk[1] = W32_TO_LIN(&at);
    blk[2] = W32_TO_LIN(&sz);
    blk[3] = 0;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0013u;
    r.edx = W32_TO_LIN(blk);
    vxd_call(&r);
    if (out_size)
        *out_size = sz;
    return r.eax;
}

/* Function 12h: second half of UnmapViewOfFile (release view pages). */
u32 vxd_unmap_view_end(u32 lin, u32 w32)
{
    u32 blk[6];
    struct w32s_vxd_regs r;
    blk[0] = 0;
    blk[1] = lin;
    blk[2] = 0;
    blk[3] = 0;
    blk[4] = 0;
    blk[5] = w32;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0012u;
    r.edx = W32_TO_LIN(blk);
    vxd_call(&r);
    return r.eax;
}

/* Function 14h: get (ECX=0) or set (ECX=1) debug registers for CONTEXT. */
void vxd_debug_regs(u32 thread, struct w32_context *ctx, u32 set_mode)
{
    struct w32s_vxd_regs r;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0014u;
    r.ebx = thread;
    r.ecx = set_mode;
    r.edx = W32_TO_LIN(&ctx->Dr0);
    r.esi = (u32)ctx;
    vxd_call(&r);
}

/* the coprocessor's state (FNSAVE starts it anew: put back) */
static void fpu_save(void *p);
#pragma aux fpu_save = "fnsave [eax]" "frstor [eax]" parm [eax] modify exact [];

/* Function 15h, and the FloatSave of a CONTEXT, which is ours to fill: save FPU state into CONTEXT (ECX=0, EDX=1) or notify resume (ECX=3). */
void vxd_fpu_state(u32 thread, u32 frame_or_ctx, u32 ecx_mode, u32 edx_flag)
{
    struct w32s_vxd_regs r;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x0015u;
    r.ebx = thread;
    r.ecx = ecx_mode;
    r.edx = edx_flag;
    r.esi = frame_or_ctx;
    vxd_call(&r);
    if (!ecx_mode && edx_flag == 1u && frame_or_ctx)
        fpu_save((void *)(frame_or_ctx + 0x1Cu));
}

/* Function 1Fh: called once at a Win32 process's start: how many pages
 * may be locked (12.20). */
void vxd_process_start(u32 proc_w32)
{
    struct w32s_vxd_regs r;
    u32 pages = 0;
    (void)proc_w32;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x001Fu;
    r.ecx = W32_TO_LIN(&pages);
    vxd_call(&r);
}

/* Function 0Bh: called at a Win32 process's end (12.20). */
void vxd_process_end(void)
{
    struct w32s_vxd_regs r;
    k_memset(&r, 0, sizeof r);
    r.eax = 0x000Bu;
    vxd_call(&r);
}

/* ---- DLL entry point and WIN32S16 bootstrap/shutdown ---- */

u32 __cdecl w32s_dll_main(u32 hinst, u32 reason, void *reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH && !w32s_boot.krnl_base)
        w32s_boot.krnl_base = hinst;
    return 1u;
}

/*
 * W32S_Init: called once by WIN32S16.DLL after placing W32SKRNL.DLL's image
 * (via W32S 1Dh at linear B0090000h / Win32 B00A0000h).
 * Registers our fault buffer and exception entry with W32S.386 function 01h
 * and brings up the internal system heap and module list.
 * UNVERIFIED: exact bootstrap entry name and parameter block from WIN32S16.
 */
u32 W32API W32S_Init(const struct w32s_boot_info *bi)
{
    u16 cs, ds;

    if (!bi || bi->size < sizeof(struct w32s_boot_info)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (w32s_initialized)
        return 1u;
    k_memcpy(&w32s_boot, bi, sizeof w32s_boot);
    /* the 16-bit services, through WIN32S16's table */
    if (!w32s_boot.win16)
        w32s_boot.win16 = win16_ops_build();
    cs = w32s_boot.flat_cs ? w32s_boot.flat_cs : (u16)w32s_get_cs();
    ds = w32s_boot.flat_ds ? w32s_boot.flat_ds : (u16)w32s_get_ds();
    w32s_boot.flat_cs = cs;
    w32s_boot.flat_ds = ds;
    if (!w32s_boot.arena_base)
        w32s_boot.arena_base = 0x88000000u;

    if (!vxd_register_kernel(W32_TO_LIN(&w32s_fault_buf),
                             (u32)w32s_exc_entry,
                             cs, ds,
                             w32s_boot.kernel_dos_proc,
                             w32s_boot.cur_tdb_ptr)) {
        SetLastError(ERROR_INVALID_FUNCTION);
        return 0;
    }
    if (!sys_heap_init()) {
        vxd_unregister_kernel();
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }
    loader_init(w32s_boot.krnl_base);
    w32s_initialized = 1;
    return 1u;
}

/*
 * W32S_Shutdown: called when the last Win32 process ends (observed in 12.20:
 * function 0Bh, then function 01h with all registers zero).
 */
void W32API W32S_Shutdown(void)
{
    if (!w32s_initialized)
        return;
    vxd_process_end();
    vxd_unregister_kernel();
    sys_heap_shutdown();
    w32s_initialized = 0;
}
