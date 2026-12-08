/*
 * pe.c - PE/COFF format check and resource directory reading for w16's
 * W32SYS.DLL (ordinals 2 IsPEFormat, 6 LoadPEResource, 7 GetPEResourceTable;
 * ARCHITECTURE.md 12.24, 20.2; shell/ver/ver.c; tools/mkpe.py).
 *
 * File I/O uses KERNEL's _llseek/_lread for ordinary DOS file handles, and
 * dynamically resolves LZSeek/LZRead from LZEXPAND.DLL only if an LZEXPAND
 * compressed handle (0400h-040Fh, ARCHITECTURE.md 19.2) is passed. That keeps
 * W32SYS.DLL free of a static dependency on LZEXPAND.DLL while still handling
 * compressed PE files opened through VER.DLL's LZOpenFile.
 *
 * No 32-bit multiply, divide, or variable-count shift is used so the code
 * links cleanly under OpenWatcom 16-bit (-2 -zl) without a C runtime.
 */
#include "w32sys.h"

typedef LONG (FAR PASCAL *PFN_LZSEEK)(HFILE, LONG, int);
typedef int  (FAR PASCAL *PFN_LZREAD)(HFILE, void FAR *, int);

static BOOL is_lz_handle(HFILE hFile)
{
    if (hFile < 0)
        return FALSE;
    return (WORD)hFile >= 0x0400u && (WORD)hFile <= 0x040Fu;
}

/*
 * UNVERIFIED: whether Microsoft's W32SYS.DLL supports LZEXPAND compressed
 * handles (0400h-040Fh) passed from VER.DLL or only raw DOS handles. Settled
 * by calling VER.DLL's GetFileVersionInfoSize on an SZDD-compressed PE file
 * on Windows 3.1 with Microsoft's W32SYS.DLL.
 */
static BOOL get_lz_procs(PFN_LZSEEK *pseek, PFN_LZREAD *pread)
{
    HMODULE hlz = GetModuleHandle("LZEXPAND");
    if (!hlz)
        return FALSE;
    *pseek = (PFN_LZSEEK)GetProcAddress(hlz, "LZSEEK");
    *pread = (PFN_LZREAD)GetProcAddress(hlz, "LZREAD");
    return *pseek != NULL && *pread != NULL;
}

static LONG pe_tell(HFILE hFile)
{
    PFN_LZSEEK lz_seek;
    PFN_LZREAD lz_read;
    if (is_lz_handle(hFile) && get_lz_procs(&lz_seek, &lz_read))
        return lz_seek(hFile, 0L, 1);
    return _llseek(hFile, 0L, 1);
}

static BOOL pe_seek(HFILE hFile, DWORD off)
{
    PFN_LZSEEK lz_seek;
    PFN_LZREAD lz_read;
    if (off > 0x7FFFFFFFUL)
        return FALSE;
    if (is_lz_handle(hFile) && get_lz_procs(&lz_seek, &lz_read))
        return lz_seek(hFile, (LONG)off, 0) >= 0L;
    return _llseek(hFile, (LONG)off, 0) != HFILE_ERROR;
}

/* Read `n` bytes from `hFile` at file offset `off` into `buf` (handles huge
 * buffers spanning multiple 64 KB segments via w32sys_ahincr). */
static BOOL pe_read_huge(HFILE hFile, DWORD off, void FAR *buf, DWORD n)
{
    WORD sel = SELECTOROF(buf);
    WORD o = OFFSETOF(buf);
    PFN_LZSEEK lz_seek = NULL;
    PFN_LZREAD lz_read = NULL;
    BOOL use_lz = FALSE;

    if (n == 0UL)
        return TRUE;
    if (is_lz_handle(hFile) && get_lz_procs(&lz_seek, &lz_read))
        use_lz = TRUE;
    if (!pe_seek(hFile, off))
        return FALSE;

    while (n > 0UL) {
        WORD k = n > 0x4000UL ? 0x4000u : (WORD)n;
        if (o != 0u && k > (WORD)(0u - o))
            k = (WORD)(0u - o);
        if (use_lz) {
            if (lz_read(hFile, MAKELP(sel, o), (int)k) != (int)k)
                return FALSE;
        } else {
            if (_lread(hFile, MAKELP(sel, o), (UINT)k) != (UINT)k)
                return FALSE;
        }
        o = (WORD)(o + k);
        if (o == 0u)
            sel = (WORD)(sel + w32sys_ahincr);
        n -= (DWORD)k;
    }
    return TRUE;
}

static BOOL pe_read(HFILE hFile, DWORD off, void FAR *buf, WORD n)
{
    return pe_read_huge(hFile, off, buf, (DWORD)n);
}

/* Read and validate DOS, COFF, and PE32 optional headers from an open file. */
static BOOL pe_read_headers(HFILE hFile, DWORD *pe_off_out,
                            PE_COFF_HDR *coff_out, PE_OPT_HDR *opt_out)
{
    PE_DOS_HDR dos;
    PE_COFF_HDR coff;
    WORD opt_read;

    if (!pe_read(hFile, 0UL, &dos, sizeof dos))
        return FALSE;
    if (dos.e_magic != PE_MZ_MAGIC)
        return FALSE;
    if (dos.e_lfanew < 0x40UL || dos.e_lfanew > 0x7FFFFFF0UL)
        return FALSE;

    if (!pe_read(hFile, dos.e_lfanew, &coff, sizeof coff))
        return FALSE;
    if (coff.sig != PE_NT_MAGIC)
        return FALSE;
    if (coff.opt_size < 0x60u)
        return FALSE;

    if (opt_out) {
        w_zero(opt_out, sizeof *opt_out);
        opt_read = coff.opt_size < sizeof *opt_out ? coff.opt_size : (WORD)sizeof *opt_out;
        if (!pe_read(hFile, dos.e_lfanew + (DWORD)sizeof coff, opt_out, opt_read))
            return FALSE;
        if (opt_out->magic != PE_OPT_MAGIC_PE32)
            return FALSE;
    } else {
        WORD magic = 0;
        if (!pe_read(hFile, dos.e_lfanew + (DWORD)sizeof coff, &magic, sizeof magic))
            return FALSE;
        if (magic != PE_OPT_MAGIC_PE32)
            return FALSE;
    }

    if (pe_off_out)
        *pe_off_out = dos.e_lfanew;
    if (coff_out)
        w_copy(coff_out, &coff, sizeof coff);
    return TRUE;
}

/* Internal helper for ExecPE (exec.c): verify the open file is an i386 PE32
 * executable image (not a DLL). */
BOOL pe_validate_exe(HFILE hFile)
{
    PE_COFF_HDR coff;
    PE_OPT_HDR opt;

    if (!pe_read_headers(hFile, NULL, &coff, &opt))
        return FALSE;
    if (coff.machine != PE_MACHINE_I386)
        return FALSE;
    if (coff.chars & PE_FILE_DLL)
        return FALSE;
    return TRUE;
}

/*
 * IsPEFormat (W32SYS.2): return TRUE (1) if the file is a PE32 image,
 * FALSE (0) otherwise.
 *
 * Observed via VER.DLL (ARCHITECTURE.md 20.2, shell/ver/ver.c): called as
 * IsPEFormat(NULL, hFile) on every non-NE file VER inspects.
 *
 * UNVERIFIED: exact precedence when both a non-NULL lpFileName and a valid
 * hFile are supplied (only lpFileName == NULL with an open hFile was observed
 * through VER.DLL). Settled by calling IsPEFormat directly from a Win16 probe
 * on Windows 3.1 with Microsoft's W32SYS.DLL.
 */
BOOL W32SYSAPI IsPEFormat(LPSTR lpFileName, HFILE hFile)
{
    BOOL opened = FALSE;
    BOOL ok;
    LONG saved_pos = -1L;

    if (lpFileName) {
        if (IsBadReadPtr(lpFileName, 1u))
            return FALSE;
        if (lpFileName[0] != '\0' && (hFile == HFILE_ERROR || hFile == 0)) {
            hFile = _lopen(lpFileName, OF_READ);
            if (hFile == HFILE_ERROR)
                return FALSE;
            opened = TRUE;
        }
    }
    if (hFile < 0)
        return FALSE;

    if (!opened)
        saved_pos = pe_tell(hFile);

    ok = pe_read_headers(hFile, NULL, NULL, NULL);

    if (opened)
        _lclose(hFile);
    else if (saved_pos >= 0L)
        pe_seek(hFile, (DWORD)saved_pos);

    return ok;
}

/*
 * GetPEResourceTable (W32SYS.7): read the PE file's resource directory
 * metadata into a moveable global block for LoadPEResource (W32SYS.6).
 * Returns 0 if the file is not a PE32 image or has no resource table.
 *
 * Observed via VER.DLL (ARCHITECTURE.md 20.2, shell/ver/ver.c): VER locks the
 * returned HGLOBAL, hands the pointer to LoadPEResource, then unlocks and
 * frees the handle without inspecting its contents.
 */
HGLOBAL W32SYSAPI GetPEResourceTable(HFILE hFile)
{
    DWORD pe_off, sec_off, rsrc_rva, rsrc_size, rsrc_foff = 0UL, rsrc_fmax = 0UL;
    DWORD sec_bytes, max_cache, dir_cached, total_size;
    PE_COFF_HDR coff;
    PE_OPT_HDR opt;
    PE_SEC_HDR sh;
    WORD i;
    BOOL found = FALSE;
    HGLOBAL hTab;
    BYTE FAR *p;
    W32S_RTABLE_HDR FAR *hdr;
    W32S_SEC_MAP FAR *smap;

    if (hFile < 0)
        return (HGLOBAL)0;
    if (!pe_read_headers(hFile, &pe_off, &coff, &opt))
        return (HGLOBAL)0;
    if (coff.num_sections == 0u || opt.num_rvas <= PE_DIR_RESOURCE)
        return (HGLOBAL)0;

    rsrc_rva = opt.dir[PE_DIR_RESOURCE].rva;
    rsrc_size = opt.dir[PE_DIR_RESOURCE].size;
    if (rsrc_rva == 0UL || rsrc_size == 0UL)
        return (HGLOBAL)0;

    /* Scan all sections (no fixed section-count cap) to locate the section
     * containing DataDirectory[2].rva. */
    sec_off = pe_off + (DWORD)sizeof coff + (DWORD)coff.opt_size;
    for (i = 0u; i < coff.num_sections; i++, sec_off += (DWORD)sizeof sh) {
        DWORD span;
        if (!pe_read(hFile, sec_off, &sh, sizeof sh))
            return (HGLOBAL)0;
        span = sh.virt_size > sh.raw_size ? sh.virt_size : sh.raw_size;
        if (sh.raw_ptr != 0UL && sh.raw_size != 0UL &&
            rsrc_rva >= sh.virt_addr &&
            rsrc_rva - sh.virt_addr < span &&
            rsrc_rva - sh.virt_addr < sh.raw_size) {
            DWORD delta = rsrc_rva - sh.virt_addr;
            rsrc_foff = sh.raw_ptr + delta;
            rsrc_fmax = sh.raw_size - delta;
            found = TRUE;
            break;
        }
    }
    if (!found || rsrc_fmax < (DWORD)sizeof(PE_RSRC_DIR))
        return (HGLOBAL)0;

    /* 16 bytes per W32S_SEC_MAP (shift by 4, avoiding 32-bit multiply). */
    sec_bytes = (DWORD)coff.num_sections << 4;
    if ((DWORD)sizeof(W32S_RTABLE_HDR) + sec_bytes > 0xFFF0UL)
        return (HGLOBAL)0;

    /* Cache up to 32 KB of .rsrc inline; larger resource sections fall back
     * seamlessly to hFile reads in LoadPEResource. */
    if ((DWORD)sizeof(W32S_RTABLE_HDR) + sec_bytes < 0xE000UL) {
        max_cache = 0xE000UL - (DWORD)sizeof(W32S_RTABLE_HDR) - sec_bytes;
        if (max_cache > 0x8000UL)
            max_cache = 0x8000UL;
        dir_cached = rsrc_fmax < max_cache ? rsrc_fmax : max_cache;
    } else {
        dir_cached = 0UL;
    }

    total_size = (DWORD)sizeof(W32S_RTABLE_HDR) + sec_bytes + dir_cached;
    hTab = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, total_size);
    if (!hTab)
        return (HGLOBAL)0;

    p = (BYTE FAR *)GlobalLock(hTab);
    if (!p) {
        GlobalFree(hTab);
        return (HGLOBAL)0;
    }

    hdr = (W32S_RTABLE_HDR FAR *)p;
    hdr->magic = W32S_RTABLE_MAGIC;
    hdr->rsrc_rva = rsrc_rva;
    hdr->rsrc_size = rsrc_size;
    hdr->rsrc_foff = rsrc_foff;
    hdr->rsrc_fmax = rsrc_fmax;
    hdr->num_sections = (DWORD)coff.num_sections;
    hdr->dir_cached = dir_cached;

    smap = (W32S_SEC_MAP FAR *)(p + sizeof(W32S_RTABLE_HDR));
    sec_off = pe_off + (DWORD)sizeof coff + (DWORD)coff.opt_size;
    for (i = 0u; i < coff.num_sections; i++, sec_off += (DWORD)sizeof sh) {
        if (!pe_read(hFile, sec_off, &sh, sizeof sh)) {
            GlobalUnlock(hTab);
            GlobalFree(hTab);
            return (HGLOBAL)0;
        }
        smap[i].virt_addr = sh.virt_addr;
        smap[i].virt_size = sh.virt_size;
        smap[i].raw_ptr = sh.raw_ptr;
        smap[i].raw_size = sh.raw_size;
    }

    if (dir_cached > 0UL) {
        BYTE FAR *dir_buf = p + (WORD)sizeof(W32S_RTABLE_HDR) + (WORD)sec_bytes;
        if (!pe_read(hFile, rsrc_foff, dir_buf, (WORD)dir_cached)) {
            GlobalUnlock(hTab);
            GlobalFree(hTab);
            return (HGLOBAL)0;
        }
    }

    GlobalUnlock(hTab);
    return hTab;
}

/* ---- Resource directory walking helpers for LoadPEResource ---- */

static BOOL rsrc_read(HFILE hFile, const W32S_RTABLE_HDR FAR *hdr,
                      DWORD rsrc_off, void FAR *dst, WORD len)
{
    if (len == 0u)
        return TRUE;
    if (rsrc_off > hdr->rsrc_fmax || (DWORD)len > hdr->rsrc_fmax - rsrc_off)
        return FALSE;
    if (rsrc_off + (DWORD)len <= hdr->dir_cached) {
        WORD base_off = (WORD)(sizeof(W32S_RTABLE_HDR) + ((WORD)hdr->num_sections << 4));
        const BYTE FAR *src = (const BYTE FAR *)hdr + (WORD)(base_off + (WORD)rsrc_off);
        w_copy(dst, src, len);
        return TRUE;
    }
    return pe_read(hFile, hdr->rsrc_foff + rsrc_off, dst, len);
}

/* Case-insensitive comparison of an ASCII key against a PE resource
 * IMAGE_RESOURCE_DIR_STRING_U (WORD char_count + UTF-16-LE WCHARs). */
static BOOL rsrc_name_eq(HFILE hFile, const W32S_RTABLE_HDR FAR *hdr,
                         DWORD str_off, LPCSTR key)
{
    WORD slen = 0u;
    WORD klen, i;
    DWORD pos;

    if (!rsrc_read(hFile, hdr, str_off, &slen, sizeof slen))
        return FALSE;
    klen = w_slen(key);
    if (slen != klen)
        return FALSE;

    pos = str_off + 2UL;
    for (i = 0u; i < slen; i++, pos += 2UL) {
        WORD wc = 0u;
        char c;
        if (!rsrc_read(hFile, hdr, pos, &wc, sizeof wc))
            return FALSE;
        if (wc >= 0x0100u)
            return FALSE;
        c = (char)wc;
        if (w_upper(c) != w_upper(key[i]))
            return FALSE;
    }
    return TRUE;
}

static BOOL rsrc_find_entry(HFILE hFile, const W32S_RTABLE_HDR FAR *hdr,
                            DWORD dir_off, LPCSTR key, BOOL want_sub,
                            DWORD *out_off)
{
    PE_RSRC_DIR dir;
    PE_RSRC_ENT ent;
    DWORD pos;
    WORD i;

    if (!rsrc_read(hFile, hdr, dir_off, &dir, sizeof dir))
        return FALSE;

    if (SELECTOROF(key) == 0u) {
        /* Integer resource ID (MAKEINTRESOURCE): scan ID entries after named ones. */
        DWORD want_id = (DWORD)OFFSETOF(key);
        pos = dir_off + (DWORD)sizeof dir + ((DWORD)dir.num_named << 3);
        for (i = 0u; i < dir.num_id; i++, pos += (DWORD)sizeof ent) {
            BOOL is_sub;
            if (!rsrc_read(hFile, hdr, pos, &ent, sizeof ent))
                return FALSE;
            if (ent.name_or_id & PE_RSRC_HIGH_BIT)
                continue;
            if (ent.name_or_id != want_id)
                continue;
            is_sub = (ent.data_or_sub & PE_RSRC_HIGH_BIT) != 0UL;
            if (is_sub != want_sub)
                return FALSE;
            *out_off = ent.data_or_sub & PE_RSRC_OFF_MASK;
            return TRUE;
        }
        return FALSE;
    }

    if (IsBadReadPtr(key, 1u))
        return FALSE;

    /* String resource name: scan named entries (UTF-16-LE counted strings). */
    pos = dir_off + (DWORD)sizeof dir;
    for (i = 0u; i < dir.num_named; i++, pos += (DWORD)sizeof ent) {
        BOOL is_sub;
        if (!rsrc_read(hFile, hdr, pos, &ent, sizeof ent))
            return FALSE;
        if (!(ent.name_or_id & PE_RSRC_HIGH_BIT))
            continue;
        if (!rsrc_name_eq(hFile, hdr, ent.name_or_id & PE_RSRC_OFF_MASK, key))
            continue;
        is_sub = (ent.data_or_sub & PE_RSRC_HIGH_BIT) != 0UL;
        if (is_sub != want_sub)
            return FALSE;
        *out_off = ent.data_or_sub & PE_RSRC_OFF_MASK;
        return TRUE;
    }
    return FALSE;
}

/*
 * Choose one leaf data entry from a PE language directory.
 *
 * UNVERIFIED: Microsoft W32SYS.DLL's exact language selection rule when a PE
 * resource has multiple language entries (e.g., PE32TWO.DLL with 0407h and
 * 0409h, ARCHITECTURE.md 20.2). Settled by comparing VRP.EXE section `size`
 * on PE32TWO.DLL with Microsoft's W32SYS.DLL versus w16's.
 *
 * Preference here: US English (0409h, Windows 3.1 US default) > any English
 * primary language (0009h) > language neutral (0) > first leaf entry.
 */
static BOOL rsrc_pick_lang(HFILE hFile, const W32S_RTABLE_HDR FAR *hdr,
                           DWORD lang_dir_off, DWORD *out_data_off)
{
    PE_RSRC_DIR dir;
    PE_RSRC_ENT ent;
    DWORD total, idx, pos;
    int best_score = -1;
    DWORD best_off = 0UL;

    if (!rsrc_read(hFile, hdr, lang_dir_off, &dir, sizeof dir))
        return FALSE;
    total = (DWORD)dir.num_named + (DWORD)dir.num_id;
    pos = lang_dir_off + (DWORD)sizeof dir;

    for (idx = 0UL; idx < total; idx++, pos += (DWORD)sizeof ent) {
        int score;
        WORD lang;
        if (!rsrc_read(hFile, hdr, pos, &ent, sizeof ent))
            return FALSE;
        if (ent.data_or_sub & PE_RSRC_HIGH_BIT)
            continue;           /* skip unexpected nested subdirectory */
        if (ent.name_or_id & PE_RSRC_HIGH_BIT) {
            score = 0;
        } else {
            lang = (WORD)(ent.name_or_id & 0xFFFFUL);
            if (lang == 0x0409u)
                score = 3;
            else if ((lang & 0x03FFu) == 0x0009u)
                score = 2;
            else if (lang == 0u)
                score = 1;
            else
                score = 0;
        }
        if (score > best_score) {
            best_score = score;
            best_off = ent.data_or_sub;
            if (best_score == 3)
                break;
        }
    }

    if (best_score < 0)
        return FALSE;
    *out_data_off = best_off;
    return TRUE;
}

static BOOL rva_to_file_off(const W32S_RTABLE_HDR FAR *hdr, DWORD rva,
                            DWORD size, DWORD *foff_out)
{
    const W32S_SEC_MAP FAR *smap =
        (const W32S_SEC_MAP FAR *)((const BYTE FAR *)hdr + sizeof(W32S_RTABLE_HDR));
    WORD i;
    WORD nsec = (WORD)hdr->num_sections;

    for (i = 0u; i < nsec; i++) {
        if (smap[i].raw_ptr != 0UL && smap[i].raw_size != 0UL &&
            rva >= smap[i].virt_addr) {
            DWORD delta = rva - smap[i].virt_addr;
            if (delta < smap[i].raw_size && size <= smap[i].raw_size - delta) {
                *foff_out = smap[i].raw_ptr + delta;
                return TRUE;
            }
        }
    }
    return FALSE;
}

/*
 * LoadPEResource (W32SYS.6): locate resource (lpType, lpName) in the PE file
 * using the locked table from GetPEResourceTable, load its bytes into a
 * moveable global block, and for RT_VERSION (type 16) convert Win32 UTF-16
 * VS_VERSIONINFO into the 16-bit ANSI VS_VERSIONINFO layout VER.DLL expects.
 *
 * Argument order observed in VER.DLL (shell/ver/ver.c, ARCHITECTURE.md 20.2):
 *   LoadPEResource(hFile, lpTable, lpName, lpType)  (name before type).
 */
HGLOBAL W32SYSAPI LoadPEResource(HFILE hFile, void FAR *lpTable,
                                 LPCSTR lpName, LPCSTR lpType)
{
    const W32S_RTABLE_HDR FAR *hdr;
    DWORD name_dir_off, lang_dir_off, data_ent_off, data_foff;
    PE_RSRC_DATA data_ent;
    HGLOBAL hRaw, hConv;
    BYTE FAR *pRaw;

    if (hFile < 0 || !lpTable || IsBadReadPtr(lpTable, sizeof(W32S_RTABLE_HDR)))
        return (HGLOBAL)0;

    hdr = (const W32S_RTABLE_HDR FAR *)lpTable;
    if (hdr->magic != W32S_RTABLE_MAGIC)
        return (HGLOBAL)0;

    if (!rsrc_find_entry(hFile, hdr, 0UL, lpType, TRUE, &name_dir_off))
        return (HGLOBAL)0;
    if (!rsrc_find_entry(hFile, hdr, name_dir_off, lpName, TRUE, &lang_dir_off))
        return (HGLOBAL)0;
    if (!rsrc_pick_lang(hFile, hdr, lang_dir_off, &data_ent_off))
        return (HGLOBAL)0;
    if (!rsrc_read(hFile, hdr, data_ent_off, &data_ent, sizeof data_ent))
        return (HGLOBAL)0;
    if (data_ent.size == 0UL)
        return (HGLOBAL)0;
    if (!rva_to_file_off(hdr, data_ent.data_rva, data_ent.size, &data_foff))
        return (HGLOBAL)0;

    hRaw = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, data_ent.size);
    if (!hRaw)
        return (HGLOBAL)0;
    pRaw = (BYTE FAR *)GlobalLock(hRaw);
    if (!pRaw) {
        GlobalFree(hRaw);
        return (HGLOBAL)0;
    }
    if (!pe_read_huge(hFile, data_foff, pRaw, data_ent.size)) {
        GlobalUnlock(hRaw);
        GlobalFree(hRaw);
        return (HGLOBAL)0;
    }

    /* For RT_VERSION (type 16), convert Win32 UTF-16 VS_VERSIONINFO into the
     * 16-bit ANSI layout VER.DLL reads (ARCHITECTURE.md 20.2).
     * UNVERIFIED: what Microsoft's W32SYS.DLL returns for a PE file carrying
     * an already-16-bit version block (PE16V.DLL in tests/ver/mkinputs.py).
     * Leaving non-UTF-16 blocks untouched lets VER.DLL validate them directly;
     * settled by VRP.EXE sections `size` and `query` on PE16V.DLL. */
    if (SELECTOROF(lpType) == 0u && OFFSETOF(lpType) == PE_RT_VERSION &&
        ver_is_utf16(pRaw, data_ent.size)) {
        hConv = ver_convert_32to16(pRaw, data_ent.size);
        GlobalUnlock(hRaw);
        GlobalFree(hRaw);
        return hConv;
    }

    GlobalUnlock(hRaw);
    return hRaw;
}
