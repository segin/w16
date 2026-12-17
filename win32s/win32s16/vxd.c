/*
 * vxd.c - W32S.386 protected-mode API session, 32-bit flat LDT selectors,
 * and W32SKRNL.DLL image placement (ARCHITECTURE.md 12.20, 12.23).
 *
 * Device call order and registers as observed under Windows 3.1 with VXY.386
 * and implemented in w16's win386/vxd/w32s.c:
 *   1. INT 2Fh AX=1684h BX=002Dh -> W32S.386 PM API far pointer.
 *   2. Function 00h: DX = KERNEL's DS -> EAX = 00C8xxxxh (version 2.00), DI = 1.
 *   3. Function 16h (EBX = 0) -> EDX = required DOS block size (80h).
 *   4. GlobalDOSAlloc(size) -> seg:sel (high word segment, low word selector).
 *   5. Function 16h (EBX = seg:sel) -> registers DOS PSP block with W32S.386.
 *   6. Function 1Ah (EBX = seg:sel) -> ECX = arena base, EDX = FFFDFFFFh.
 *   7. Two 32-bit flat LDT selectors: base FFFF0000h, limit 4 GB, C0FAh (code)
 *      and C0F2h (data).
 *   8. Function 1Dh (EDX = off:sel, i.e. SP:SS, pointing to {addr, size, type,
 *      prot}) -> allocates W32SKRNL's image at B0090000h and two small blocks.
 *   9. Function 01h -> registers W32SKRNL's exception buffer/entry, flat DS:CS,
 *      KERNEL's DOS procedure, and THHOOK+10h (CurTDB); all zeros at shutdown.
 *  10. Teardown when last Win32 process ends: 0Bh, 01h (all 0), 0Bh twice.
 */
#include "win32s16.h"

static WORD entry_locked_cs;

/* ---- flat LDT selector creation and teardown ---- */

/* Build an 8-byte 386 segment descriptor with base FFFF0000h, limit 4 GB
 * (G=1, D/B=1, limit=FFFFFh), P=1, DPL=cpl, S=1, code (0x1A) or data (0x12).
 * VXY.386 observed attr C0FAh (code) and C0F2h (data) at ring 3 (12.20). */
static void make_flat_desc(BYTE FAR *d, BOOL is_code)
{
    BYTE dpl = (BYTE)((w32s_cur_cs() & 3u) << 5);
    d[0] = 0xFF;                        /* limit[7:0] */
    d[1] = 0xFF;                        /* limit[15:8] */
    d[2] = 0x00;                        /* base[7:0]   = 00h */
    d[3] = 0x00;                        /* base[15:8]  = 00h */
    d[4] = 0xFF;                        /* base[23:16] = FFh */
    d[5] = (BYTE)(0x80u | dpl | (is_code ? 0x1Au : 0x12u));
    d[6] = 0xCF;                        /* G=1, D/B=1, limit[19:16]=Fh */
    d[7] = 0xFF;                        /* base[31:24] = FFh */
}

/* UNVERIFIED: whether Microsoft's WIN32S16 allocates the flat selectors with
 * AllocSelector, AllocSelectorArray, or DPMI 0000h directly; a trace of
 * WIN32S16's KERNEL/DPMI calls right after function 1Ah would settle it.
 * AllocSelector(DS) gives a present LDT slot tracked by both KRNL286 and
 * KRNL386 (kernel/selector.c). */
static WORD alloc_flat_sel(BOOL is_code)
{
    WORD sel = AllocSelector(w32s_cur_ds());
    BYTE d[8];
    if (!sel)
        return 0;
    make_flat_desc(d, is_code);
    if (!w32s_dpmi_set_desc(sel, d)) {
        /* Fallback via KERNEL selector APIs */
        SetSelectorBase(sel, W32S_FLAT_BASE);
        SetSelectorLimit(sel, 0xFFFFFUL);
        K_SELECTORACCESSRIGHTS(sel, 1, is_code ? 0xC01Au : 0xC012u);
    }
    return sel;
}

/* Shrink a 4 GB selector back to a 1-byte 16-bit data descriptor before
 * calling FreeSelector so KRNL386 never interprets a 4 GB limit as a huge
 * tiled run (kernel/selector.c). */
static void free_flat_sel(WORD sel)
{
    BYTE d[8];
    BYTE dpl;
    if (!sel)
        return;
    dpl = (BYTE)((w32s_cur_cs() & 3u) << 5);
    w32s_zero(d, sizeof d);
    d[5] = (BYTE)(0x80u | dpl | 0x12u);
    if (!w32s_dpmi_set_desc(sel, d)) {
        K_SELECTORACCESSRIGHTS(sel, 1, 0x0012u);
        SetSelectorLimit(sel, 0);
    }
    FreeSelector(sel);
}

/* Patch thunk32_info inside FIXED segment ENTRY_TEXT and compute the Win32
 * addresses of the USE32 transition stubs. */
static BOOL init_trampolines(void)
{
    WORD offs[8];
    WORD cs16 = w32s_cur_cs();
    WORD ds16 = w32s_cur_ds();
    WORD alias;
    DWORD code_base;
    DWORD FAR *info;

    if (!GlobalPageLock((HGLOBAL)cs16))
        return FALSE;
    entry_locked_cs = cs16;
    code_base = GetSelectorBase(cs16);
    if (!code_base)
        return FALSE;

    w32s_get_stub_offs(offs);
    alias = K_ALLOCCSTODSALIAS(cs16);
    if (!alias)
        return FALSE;
    info = (DWORD FAR *)MAKELP(alias, offs[0]);
    info[0] = (DWORD)cs16;
    info[1] = (DWORD)ds16;
    info[2] = (DWORD)offs[6];           /* thunk16_vxd */
    info[3] = (DWORD)offs[7];           /* thunk16_api */
    info[4] = (DWORD)w32s_flat_cs;
    info[5] = (DWORD)w32s_flat_ds;
    FreeSelector(alias);

    w32s_tramp32_ptr.off32 = W32S_LIN_TO_W32(code_base + (DWORD)offs[1]);
    w32s_tramp32_ptr.sel16 = w32s_flat_cs;

    w32s_thunk32_ret_ptr.off32 = W32S_LIN_TO_W32(code_base + (DWORD)offs[5]);
    w32s_thunk32_ret_ptr.sel16 = w32s_flat_cs;

    g_info.thunk32_vxd     = W32S_LIN_TO_W32(code_base + (DWORD)offs[2]);
    g_info.thunk32_api16   = W32S_LIN_TO_W32(code_base + (DWORD)offs[3]);
    g_info.thunk32_api16_std = W32S_LIN_TO_W32(code_base + (DWORD)offs[4]);
    return TRUE;
}

/* ---- W32S.386 PM API wrappers ---- */

/* Function 1Dh: VirtualAlloc for 16-bit callers (ARCHITECTURE.md 12.20,
 * win386/vxd/w32s.c: EDX = SP:SS, offset in high word, selector in low word,
 * pointing to 4 dwords {lin_addr, size, type, prot}). Returns linear address
 * or 0 on failure. */
DWORD vxd_alloc16(DWORD lin_addr, DWORD size, DWORD type, DWORD prot)
{
    DWORD args[4];
    DWORD FAR *p = args;
    W32S_REGS r;

    args[0] = lin_addr;
    args[1] = size;
    args[2] = type;
    args[3] = prot;

    w32s_zero(&r, sizeof r);
    r.eax = W32S_FN_VALLOC16;
    r.edx = ((DWORD)OFFSETOF(p) << 16) | (DWORD)SELECTOROF(p);
    if (!w32s_call_vxd(&r) || r.eax != 0)
        return 0;
    return r.edx;
}

/* Function 01h: register W32SKRNL's exception buffer (linear) and entry
 * (Win32) with W32S.386, or pass all zeros at shutdown (12.20). */
BOOL vxd_register_krnl(DWORD exc_buf_lin, DWORD exc_entry_w32)
{
    W32S_REGS r;
    w32s_zero(&r, sizeof r);
    r.eax = W32S_FN_REGISTER;
    if (exc_buf_lin || exc_entry_w32) {
        r.ebx = exc_buf_lin;
        r.ecx = ((DWORD)w32s_flat_ds << 16) | (DWORD)w32s_flat_cs;
        r.edx = exc_entry_w32;
        r.esi = g_info.kernel_dos_proc;
        r.edi = g_info.thhook_curtdb;
    }
    return w32s_call_vxd(&r) && r.eax == 0;
}

/* Function 0Bh: process / session end notification (12.20). */
void vxd_proc_end(void)
{
    W32S_REGS r;
    w32s_zero(&r, sizeof r);
    r.eax = W32S_FN_PROCEND;
    w32s_call_vxd(&r);
}

/* ---- Session start and stop ---- */

BOOL vxd_session_start(void)
{
    HMODULE hk;
    FARPROC thhook, dosproc;
    W32S_REGS r;
    DWORD dos_size, dos_blk, stk_lin;

    if (g_session_up)
        return TRUE;

    /* Win32s requires 386 Enhanced mode (WF_ENHANCED = 0x0020). */
    if (!(GetWinFlags() & WF_ENHANCED))
        return FALSE;

    w32s_vxd_entry = w32s_find_vxd();
    if (!w32s_vxd_entry)
        return FALSE;

    w32s_zero(&g_info, sizeof g_info);
    g_info.cb = sizeof g_info;
    g_info.w32s16_ds = w32s_cur_ds();

    /* Locate KERNEL's DS via THHOOK (KERNEL.332, a data export in KERNEL's
     * DGROUP; kernel/toolhelp.c), CurTDB at THHOOK+10h (fn 01h EDI), and
     * KERNEL's DOS-call procedure (fn 01h ESI).
     * UNVERIFIED: whether Microsoft's WIN32S16 passes DOS3Call (KERNEL.102),
     * NoHookDOSCall (101), or GetSetKernelDOSProc (311) in fn 01h's ESI;
     * comparing VXYApi's fn 01h ESI with GetProcAddress(KERNEL, 101/102) on
     * 3.1 would settle it. */
    hk = GetModuleHandle("KERNEL");
    thhook = hk ? GetProcAddress(hk, MAKEINTRESOURCE(332)) : NULL;
    dosproc = hk ? GetProcAddress(hk, MAKEINTRESOURCE(102)) : NULL;
    if (thhook) {
        g_info.kernel_ds = SELECTOROF(thhook);
        g_info.thhook_curtdb = MAKELONG(OFFSETOF(thhook) + 0x10u, SELECTOROF(thhook));
    }
    if (dosproc)
        g_info.kernel_dos_proc = (DWORD)dosproc;

    /* 1. Function 00h: version check (DX = KERNEL's DS, 12.20). */
    w32s_zero(&r, sizeof r);
    r.eax = W32S_FN_VERSION;
    r.edx = (DWORD)g_info.kernel_ds;
    if (!w32s_call_vxd(&r))
        return FALSE;
    if (HIWORD(r.eax) != 0x00C8u)       /* W32S 2.00 (00C8xxxxh) */
        return FALSE;
    g_info.vxd_version = r.eax;

    /* 2. Function 16h (first call): query DOS PSP block size (observed: 80h). */
    w32s_zero(&r, sizeof r);
    r.eax = W32S_FN_DOSBLOCK;
    r.ebx = 0;
    if (!w32s_call_vxd(&r))
        return FALSE;
    dos_size = r.edx ? r.edx : 0x80UL;
    if (dos_size > 0xFFF0UL)
        return FALSE;

    /* 3. Allocate the conventional-memory block via GlobalDOSAlloc. */
    dos_blk = GlobalDOSAlloc(dos_size);
    if (!dos_blk)
        return FALSE;
    w32s_zero(MAKELP(LOWORD(dos_blk), 0), (WORD)dos_size);
    g_info.dos_block = dos_blk;

    /* 4. Function 16h (second call): hand seg:sel to W32S.386. */
    w32s_zero(&r, sizeof r);
    r.eax = W32S_FN_DOSBLOCK;
    r.ebx = dos_blk;
    if (!w32s_call_vxd(&r))
        goto fail;

    /* 5. Function 1Ah: start Win32s session and read arena base (12.20). */
    w32s_zero(&r, sizeof r);
    r.eax = W32S_FN_START;
    r.ebx = dos_blk;
    if (!w32s_call_vxd(&r))
        goto fail;
    g_info.arena_base = r.ecx;
    g_info.arena_info = r.edx;

    /* 6. Create the two 32-bit flat LDT selectors (base FFFF0000h, 4 GB). */
    w32s_flat_cs = alloc_flat_sel(TRUE);
    w32s_flat_ds = alloc_flat_sel(FALSE);
    if (!w32s_flat_cs || !w32s_flat_ds)
        goto fail;
    g_info.flat_cs = w32s_flat_cs;
    g_info.flat_ds = w32s_flat_ds;

    if (!init_trampolines())
        goto fail;

    /* 7. Allocate the two small blocks observed via function 1Dh (12.20):
     * UNVERIFIED: exact sizes, flags, and purposes of Microsoft's two small
     * 1Dh blocks; VXYApi on 3.1 records their exact arguments. Here we
     * allocate one 4 KB exception/shared buffer and one 64 KB bootstrap
     * 32-bit stack so 16->32 calls work immediately. */
    g_info.exc_buf_lin = vxd_alloc16(0, 0x1000UL,
                                     W32S_MEM_RESERVE | W32S_MEM_COMMIT | W32S_MEM_SYSTEM,
                                     W32S_PAGE_READWRITE);
    stk_lin = vxd_alloc16(0, 0x10000UL,
                          W32S_MEM_RESERVE | W32S_MEM_COMMIT,
                          W32S_PAGE_READWRITE);
    if (!g_info.exc_buf_lin || !stk_lin)
        goto fail;
    g_info.boot_stk_w32 = W32S_LIN_TO_W32(stk_lin + 0x10000UL);
    /* (a Win32 task gets its own entry stack: thunk_task_start) */

    g_session_up = TRUE;
    return TRUE;

fail:
    vxd_session_stop();
    return FALSE;
}

void vxd_session_stop(void)
{
    /* Observed teardown order when Win32s ends with its last Win32 program
     * (ARCHITECTURE.md 12.20): 0Bh, 01h with all registers 0, then 0Bh twice
     * from the 16-bit side. */
    if (w32s_vxd_entry && g_session_up) {
        vxd_proc_end();
        vxd_register_krnl(0, 0);
        vxd_proc_end();
        vxd_proc_end();
    }

    thunk_shutdown();

    if (entry_locked_cs) {
        GlobalPageUnlock((HGLOBAL)entry_locked_cs);
        entry_locked_cs = 0;
    }
    if (w32s_flat_cs) {
        free_flat_sel(w32s_flat_cs);
        w32s_flat_cs = 0;
    }
    if (w32s_flat_ds) {
        free_flat_sel(w32s_flat_ds);
        w32s_flat_ds = 0;
    }
    if (g_info.dos_block) {
        GlobalDOSFree(LOWORD(g_info.dos_block));
        g_info.dos_block = 0;
    }

    w32s_tramp32_ptr.off32 = 0;
    w32s_tramp32_ptr.sel16 = 0;
    w32s_thunk32_ret_ptr.off32 = 0;
    w32s_thunk32_ret_ptr.sel16 = 0;
    w32s_vxd_entry = 0;
    g_session_up = FALSE;
}

/* ---- Minimal PE loader for W32SKRNL.DLL (function 1Dh at B0090000h) ---- */

/* PE format structures (Microsoft Portable Executable specification, public). */
#pragma pack(push, 1)
typedef struct PE_COFF_HDR {
    DWORD sig;                  /* "PE\0\0" = 0x00004550 */
    WORD  machine;
    WORD  num_sections;
    DWORD time_stamp;
    DWORD sym_ptr;
    DWORD num_syms;
    WORD  opt_size;
    WORD  chars;
} PE_COFF_HDR;

typedef struct PE_OPT_HDR {
    WORD  magic;                /* 0x010B (PE32) */
    BYTE  lmaj, lmin;
    DWORD code_size, idata_size, udata_size;
    DWORD entry_rva;
    DWORD code_base, data_base;
    DWORD image_base;
    DWORD sec_align, file_align;
    WORD  os_maj, os_min, img_maj, img_min, sub_maj, sub_min;
    DWORD win32_ver;
    DWORD image_size;
    DWORD headers_size;
    DWORD checksum;
    WORD  subsystem, dll_chars;
    DWORD stk_res, stk_com, heap_res, heap_com;
    DWORD loader_flags;
    DWORD num_rvas;
    DWORD dir[32];              /* up to 16 {rva, size} pairs */
} PE_OPT_HDR;

typedef struct PE_SEC_HDR {
    char  name[8];
    DWORD virt_size;
    DWORD virt_addr;
    DWORD raw_size;
    DWORD raw_ptr;
    DWORD reloc_ptr;
    DWORD line_ptr;
    WORD  num_relocs;
    WORD  num_lines;
    DWORD chars;
} PE_SEC_HDR;
#pragma pack(pop)

/* Read `len` bytes from open file `fh` at offset `foff` into Win32 flat
 * memory at `w32_dst` using a 4 KB stack/global staging buffer. */
static BOOL read_to_flat(HFILE fh, DWORD foff, DWORD w32_dst, DWORD len)
{
    HGLOBAL hb;
    BYTE FAR *buf;
    DWORD done = 0;

    if (!len)
        return TRUE;
    if (_llseek(fh, (LONG)foff, 0) == HFILE_ERROR)
        return FALSE;
    hb = GlobalAlloc(GMEM_MOVEABLE, 4096UL);
    if (!hb)
        return FALSE;
    buf = (BYTE FAR *)GlobalLock(hb);
    if (!buf) {
        GlobalFree(hb);
        return FALSE;
    }
    while (done < len) {
        WORD chunk = (len - done) > 4096UL ? 4096u : (WORD)(len - done);
        UINT got = _lread(fh, buf, chunk);
        if (got == (UINT)HFILE_ERROR || got == 0)
            break;
        w32s_flat_write(w32s_flat_ds, w32_dst + done, buf, (WORD)got);
        done += (DWORD)got;
        if (got < chunk)
            break;
    }
    GlobalUnlock(hb);
    GlobalFree(hb);
    return done > 0;
}

/* Apply PE base relocations (directory entry 5) in flat memory if W32SKRNL
 * could not be placed at its preferred ImageBase. */
static void relocate_flat(DWORD w32_base, DWORD reloc_rva, DWORD reloc_size, DWORD delta)
{
    DWORD off = 0;
    if (!delta || !reloc_rva || reloc_size < 8)
        return;
    while (off + 8 <= reloc_size) {
        DWORD hdr[2];
        DWORD page, blen, k;
        w32s_flat_read(w32s_flat_ds, w32_base + reloc_rva + off, hdr, 8);
        page = hdr[0];
        blen = hdr[1];
        if (blen < 8 || off + blen > reloc_size)
            break;
        for (k = 8; k + 2 <= blen; k += 2) {
            WORD ent;
            WORD type;
            DWORD target;
            w32s_flat_read(w32s_flat_ds, w32_base + reloc_rva + off + k, &ent, 2);
            type = ent >> 12;
            target = w32_base + page + (DWORD)(ent & 0x0FFFu);
            if (type == 3) {            /* IMAGE_REL_BASED_HIGHLOW */
                DWORD v;
                w32s_flat_read(w32s_flat_ds, target, &v, 4);
                v += delta;
                w32s_flat_write(w32s_flat_ds, target, &v, 4);
            } else if (type == 2) {     /* IMAGE_REL_BASED_LOW */
                WORD v;
                w32s_flat_read(w32s_flat_ds, target, &v, 2);
                v = (WORD)(v + LOWORD(delta));
                w32s_flat_write(w32s_flat_ds, target, &v, 2);
            } else if (type == 1) {     /* IMAGE_REL_BASED_HIGH */
                WORD v;
                w32s_flat_read(w32s_flat_ds, target, &v, 2);
                v = (WORD)(v + HIWORD(delta));
                w32s_flat_write(w32s_flat_ds, target, &v, 2);
            }
        }
        off += blen;
    }
}

/*
 * Load W32SKRNL.DLL into flat memory using W32S.386 function 1Dh (observed in
 * 12.20: WIN32S16 places W32SKRNL's image at linear B0090000h).
 * If `path` is NULL or empty, opens "<sysdir>\WIN32S\W32SKRNL.DLL".
 * UNVERIFIED: how Microsoft's WIN32S16 locates W32SKRNL.DLL (whether via
 * WIN32S.INI or GetSystemDirectory + "\WIN32S\W32SKRNL.DLL") and what
 * protection/type flags it passes to function 1Dh for W32SKRNL's image; a
 * file-access log and VXYApi on 3.1 would settle both.
 */
BOOL vxd_load_w32skrnl(LPCSTR path)
{
    char defpath[144];
    HFILE fh;
    BYTE mz[0x40];
    DWORD pe_off, want_lin, got_lin, w32_base, sec_off;
    PE_COFF_HDR coff;
    PE_OPT_HDR opt;
    WORD i, opt_read;

    if (!g_session_up && !vxd_session_start())
        return FALSE;
    if (g_info.krnl_w32_base)
        return TRUE;

    if (!path || !path[0]) {
        WORD n = (WORD)GetSystemDirectory(defpath, sizeof defpath - 24);
        if (!n)
            return FALSE;
        if (defpath[n - 1] != '\\')
            defpath[n++] = '\\';
        w32s_copy(defpath + n, "WIN32S\\W32SKRNL.DLL", 20);
        path = defpath;
    }

    fh = _lopen(path, OF_READ);
    if (fh == HFILE_ERROR)
        return FALSE;

    if (_lread(fh, mz, sizeof mz) != sizeof mz || mz[0] != 'M' || mz[1] != 'Z') {
        _lclose(fh);
        return FALSE;
    }
    pe_off = *(DWORD FAR *)(mz + 0x3C);
    if (_llseek(fh, (LONG)pe_off, 0) == HFILE_ERROR ||
        _lread(fh, &coff, sizeof coff) != sizeof coff ||
        coff.sig != 0x00004550UL || coff.opt_size < 0x60u) {
        _lclose(fh);
        return FALSE;
    }
    w32s_zero(&opt, sizeof opt);
    opt_read = coff.opt_size < sizeof opt ? coff.opt_size : (WORD)sizeof opt;
    if (_lread(fh, &opt, opt_read) != opt_read || opt.magic != 0x010Bu || !opt.image_size) {
        _lclose(fh);
        return FALSE;
    }

    /* Try W32S_KRNL_LIN_BASE (B0090000h, observed in 12.20), or the PE's
     * preferred linear base if it lies in the Win32s arena, else anywhere. */
    want_lin = W32S_KRNL_LIN_BASE;
    if (opt.image_base >= 0x80010000UL && opt.image_base < 0xC0000000UL)
        want_lin = W32S_W32_TO_LIN(opt.image_base);
    got_lin = vxd_alloc16(want_lin, opt.image_size,
                          W32S_MEM_RESERVE | W32S_MEM_COMMIT,
                          W32S_PAGE_EXEC_RW);
    if (!got_lin)
        got_lin = vxd_alloc16(0, opt.image_size,
                              W32S_MEM_RESERVE | W32S_MEM_COMMIT,
                              W32S_PAGE_EXEC_RW);
    if (!got_lin) {
        _lclose(fh);
        return FALSE;
    }
    w32_base = W32S_LIN_TO_W32(got_lin);

    /* Copy PE headers */
    if (opt.headers_size && !read_to_flat(fh, 0, w32_base, opt.headers_size)) {
        _lclose(fh);
        return FALSE;
    }

    /* Copy each section one at a time (no fixed section-count limit) */
    sec_off = pe_off + sizeof coff + (DWORD)coff.opt_size;
    for (i = 0; i < coff.num_sections; i++, sec_off += sizeof(PE_SEC_HDR)) {
        PE_SEC_HDR sh;
        if (_llseek(fh, (LONG)sec_off, 0) == HFILE_ERROR ||
            _lread(fh, &sh, sizeof sh) != sizeof sh) {
            _lclose(fh);
            return FALSE;
        }
        if (sh.raw_size && sh.raw_ptr) {
            if (!read_to_flat(fh, sh.raw_ptr, w32_base + sh.virt_addr, sh.raw_size)) {
                _lclose(fh);
                return FALSE;
            }
        }
    }
    _lclose(fh);

    if (w32_base != opt.image_base && opt.num_rvas > 5)
        relocate_flat(w32_base, opt.dir[10], opt.dir[11], w32_base - opt.image_base);

    g_info.krnl_w32_base = w32_base;
    g_info.krnl_w32_entry = opt.entry_rva ? (w32_base + opt.entry_rva) : 0;
    return TRUE;
}
