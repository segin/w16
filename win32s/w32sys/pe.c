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
    }

    if (pe_off_out)
        *pe_off_out = dos.e_lfanew;
    if (coff_out)
        w_copy(coff_out, &coff, sizeof coff);
    return TRUE;
}

/**
 * @brief Is the open file a 32-bit program? As Microsoft's looks (TK104 on
 * 3.1): the MZ header, C8h bytes at the place 3Ch names, the signature
 * there; the machine, the subsystem, the optional header's magic and
 * whether it is a DLL are not looked at. The file is left after the
 * optional header (or where a read ended).
 */
BOOL pe_check(HFILE hFile)
{
    BYTE b[0xC8];
    DWORD at;
    if (!pe_read(hFile, 0UL, b, 0x40u) || *(WORD *)b != PE_MZ_MAGIC)
        return FALSE;
    at = *(DWORD *)(b + 0x3C);
    if (!pe_read(hFile, at, b, sizeof b))
        return FALSE;
    pe_seek(hFile, at + 0x18UL + *(WORD *)(b + 0x14));
    return *(DWORD *)b == PE_NT_MAGIC;
}

/**
 * @brief IsPEFormat (W32SYS.2; VER.DLL, SHELL.DLL).
 * @param lpFileName a file's name: it is opened, asked and closed, and
 *        hFile not looked at (TK104 on 3.1; "" too); NULL: hFile's
 * @param hFile an open file, its position not kept
 */
BOOL W32SYSAPI IsPEFormat(LPSTR lpFileName, HFILE hFile)
{
    BOOL ok;
    if (!lpFileName)
        return hFile != HFILE_ERROR && pe_check(hFile);
    if (IsBadReadPtr(lpFileName, 1u))
        return FALSE;
    hFile = _lopen(lpFileName, OF_READ);
    if (hFile == HFILE_ERROR)
        return FALSE;
    ok = pe_check(hFile);
    _lclose(hFile);
    return ok;
}

/**
 * @brief What reading a file's resources needs: where its .rsrc section and
 * the others are, and the start of .rsrc itself.
 * @param cache how much of .rsrc to keep at most (0: none; read as needed)
 * @return the block (W32S_RTABLE_HDR), 0 when the file has no resources
 */
static HGLOBAL rsrc_open(HFILE hFile, DWORD cache)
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
        if (max_cache > cache)
            max_cache = cache;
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

/** @brief The primary language of WIN.INI's sLanguage (the SDK's three
 *         letters); English for one not known. */
static WORD own_language(void)
{
    static const struct { char c[3]; BYTE lang; } known[] = {
        { "da", 0x06 }, { "de", 0x07 }, { "es", 0x0A }, { "fi", 0x0B }, { "fr", 0x0C }, { "is", 0x0F },
        { "it", 0x10 }, { "nl", 0x13 }, { "no", 0x14 }, { "pt", 0x16 }, { "sv", 0x1D }
    };
    char b[8];
    WORD i;
    GetProfileString("intl", "sLanguage", "enu", b, sizeof b);
    AnsiLower(b);
    for (i = 0u; i < sizeof known / sizeof known[0]; i++)
        if (b[0] == known[i].c[0] && b[1] == known[i].c[1])
            return known[i].lang;
    return 0x09u;
}

/**
 * @brief The entry of a language directory a 16-bit program gets (TK104 on
 * 3.1, an English one): the neutral one, else the last with the system's
 * primary language (0409h and 0809h: 0809h), else US English, else the
 * last.
 * @param out_data_off its data entry's place in .rsrc
 */
static BOOL rsrc_pick_lang(HFILE hFile, const W32S_RTABLE_HDR FAR *hdr,
                           DWORD lang_dir_off, WORD own, DWORD *out_data_off)
{
    PE_RSRC_DIR dir;
    PE_RSRC_ENT ent;
    WORD total, idx;
    int best = -1;
    DWORD pos;

    if (!rsrc_read(hFile, hdr, lang_dir_off, &dir, sizeof dir))
        return FALSE;
    total = (WORD)(dir.num_named + dir.num_id);
    pos = lang_dir_off + (DWORD)sizeof dir;
    for (idx = 0u; idx < total; idx++, pos += (DWORD)sizeof ent) {
        int score;
        WORD lang;
        if (!rsrc_read(hFile, hdr, pos, &ent, sizeof ent))
            return FALSE;
        if (ent.data_or_sub & PE_RSRC_HIGH_BIT)
            continue;
        lang = (WORD)ent.name_or_id;
        score = (ent.name_or_id & PE_RSRC_HIGH_BIT) ? 0 : lang == 0u ? 3 :
                (lang & 0x03FFu) == own ? 2 : lang == 0x0409u ? 1 : 0;
        if (score >= best) {
            best = score;
            *out_data_off = ent.data_or_sub;
        }
    }
    return best >= 0;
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

/** @brief A name of the resource tree as a counted string of at most 255
 *         characters. @return its bytes with the count; p NULL: only counted */
static WORD put_name(HFILE hFile, const W32S_RTABLE_HDR FAR *hdr, DWORD off, BYTE FAR *p)
{
    WORD n = 0u, i, c;
    if (!rsrc_read(hFile, hdr, off, &n, 2u))
        return 0u;
    if (n > 255u)
        n = 255u;
    if (p) {
        *p++ = (BYTE)n;
        for (i = 0u; i < n; i++) {
            if (!rsrc_read(hFile, hdr, off + 2UL + ((DWORD)i << 1), &c, 2u))
                c = '?';
            *p++ = c < 0x100u ? (BYTE)c : (BYTE)'?';
        }
    }
    return (WORD)(n + 1u);
}

/* The table 16-bit programs get: a 16-bit program file's resource table
   (the SDK's NE format), with offsets in bytes: the shift count (1), for
   each type its id (8000h set, or the place of its name), the number of
   its resources, a zero dword and for each resource 12 bytes: the place in
   this table of its dword, its size in words, 0010h, its id or name's
   place, two zero words; a zero word; four bytes; the names, counted; for
   each resource a dword, its data entry's place in .rsrc. SHELL.DLL
   counts a file's icons in it (TK104 on 3.1, byte for byte but the four
   bytes, which are any there). */
#define TAB_FLAGS   0x0010u

/**
 * @brief One walk over the resource tree.
 * @param t the table being made, NULL: only the sizes
 * @param types,names,chars how many there are and the names' bytes
 */
static BOOL tab_walk(HFILE hFile, const W32S_RTABLE_HDR FAR *hdr, BYTE FAR *t,
                     DWORD *types, DWORD *names, DWORD *chars)
{
    PE_RSRC_DIR td, nd;
    PE_RSRC_ENT te, ne;
    PE_RSRC_DATA de;
    DWORD tpos, npos, dpos;
    WORD i, k, nt, nn, own = own_language();
    WORD FAR *w = (WORD FAR *)(t + 2);
    BYTE FAR *str = t;
    WORD list = 0u;
    if (t) {
        str = t + 2u + ((WORD)*types << 3) + (WORD)*names * 12u + 6u;
        list = (WORD)((OFFSETOF(str) - OFFSETOF(t) + (WORD)*chars + 3u) & ~3u);
        *(WORD FAR *)t = 1u;
    } else
        *types = *names = *chars = 0UL;
    if (!rsrc_read(hFile, hdr, 0UL, &td, sizeof td))
        return FALSE;
    nt = (WORD)(td.num_named + td.num_id);
    for (i = 0u, tpos = sizeof td; i < nt; i++, tpos += sizeof te) {
        if (!rsrc_read(hFile, hdr, tpos, &te, sizeof te) || !(te.data_or_sub & PE_RSRC_HIGH_BIT) ||
            !rsrc_read(hFile, hdr, te.data_or_sub & PE_RSRC_OFF_MASK, &nd, sizeof nd))
            return FALSE;
        nn = (WORD)(nd.num_named + nd.num_id);
        if (t) {
            if (te.name_or_id & PE_RSRC_HIGH_BIT) {
                w[0] = (WORD)(OFFSETOF(str) - OFFSETOF(t));
                str += put_name(hFile, hdr, te.name_or_id & PE_RSRC_OFF_MASK, str);
            } else
                w[0] = (WORD)te.name_or_id | 0x8000u;
            w[1] = nn;
            w[2] = w[3] = 0u;
            w += 4;
        } else {
            ++*types;
            if (te.name_or_id & PE_RSRC_HIGH_BIT)
                *chars += put_name(hFile, hdr, te.name_or_id & PE_RSRC_OFF_MASK, NULL);
        }
        npos = (te.data_or_sub & PE_RSRC_OFF_MASK) + sizeof nd;
        for (k = 0u; k < nn; k++, npos += sizeof ne) {
            if (!rsrc_read(hFile, hdr, npos, &ne, sizeof ne))
                return FALSE;
            if (!t) {
                ++*names;
                if (ne.name_or_id & PE_RSRC_HIGH_BIT)
                    *chars += put_name(hFile, hdr, ne.name_or_id & PE_RSRC_OFF_MASK, NULL);
                continue;
            }
            dpos = 0UL;
            de.size = 0UL;
            if ((ne.data_or_sub & PE_RSRC_HIGH_BIT) &&
                rsrc_pick_lang(hFile, hdr, ne.data_or_sub & PE_RSRC_OFF_MASK, own, &dpos))
                rsrc_read(hFile, hdr, dpos, &de, sizeof de);
            *(DWORD FAR *)(t + list) = dpos;
            w[0] = list;
            list += 4u;
            w[1] = (WORD)((de.size + 1UL) >> 1);
            w[2] = TAB_FLAGS;
            if (ne.name_or_id & PE_RSRC_HIGH_BIT) {
                w[3] = (WORD)(OFFSETOF(str) - OFFSETOF(t));
                str += put_name(hFile, hdr, ne.name_or_id & PE_RSRC_OFF_MASK, str);
            } else
                w[3] = (WORD)ne.name_or_id | 0x8000u;
            w[4] = w[5] = 0u;
            w += 6;
        }
    }
    return TRUE;
}

/**
 * @brief GetPEResourceTable (W32SYS.7): the file's resources as a 16-bit
 * program's resource table, in a moveable block of the caller's; 0 without.
 */
HGLOBAL W32SYSAPI GetPEResourceTable(HFILE hFile)
{
    HGLOBAL hc, ht = 0;
    const W32S_RTABLE_HDR FAR *hdr;
    DWORD types, names, chars, size;
    BYTE FAR *t;
    if (hFile == HFILE_ERROR || !pe_check(hFile) || (hc = rsrc_open(hFile, 0x8000UL)) == 0)
        return 0;
    hdr = (const W32S_RTABLE_HDR FAR *)GlobalLock(hc);
    if (tab_walk(hFile, hdr, NULL, &types, &names, &chars)) {
        size = 8UL + (types << 3) + (names << 3) + (names << 2) + ((chars + 3UL) & ~3UL) + (names << 2);
        if (size < 0xFFF0UL && (ht = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size)) != 0) {
            BOOL ok;
            t = (BYTE FAR *)GlobalLock(ht);
            ok = tab_walk(hFile, hdr, t, &types, &names, &chars);
            GlobalUnlock(ht);
            if (!ok) {
                GlobalFree(ht);
                ht = 0;
            }
        }
    }
    GlobalUnlock(hc);
    GlobalFree(hc);
    return ht;
}

/** @brief Is this id of the table (an id or a name's place) the one asked for? */
static BOOL same_id(const BYTE FAR *t, WORD id, LPCSTR key)
{
    const BYTE FAR *n = t + id;
    WORD i;
    if (SELECTOROF(key) == 0u)
        return id == (OFFSETOF(key) | 0x8000u);
    if ((id & 0x8000u) || w_slen(key) != *n)
        return FALSE;
    for (i = 0u; i < *n; i++)
        if (w_upper(key[i]) != w_upper((char)n[i + 1u]))
            return FALSE;
    return TRUE;
}

/**
 * @brief LoadPEResource (W32SYS.6): a resource's bytes in a moveable block
 * of the caller's, 0 without. Menus, dialogs and accelerators are not given
 * (their 32-bit forms are of no use to a 16-bit program; TK104 on 3.1), nor
 * the resources of a type with a name; a version resource is made the
 * 16-bit one (verconv.c; ARCHITECTURE.md 12.24).
 * @param lpTable GetPEResourceTable's block, locked
 */
HGLOBAL W32SYSAPI LoadPEResource(HFILE hFile, void FAR *lpTable,
                                 LPCSTR lpName, LPCSTR lpType)
{
    const BYTE FAR *t = (const BYTE FAR *)lpTable;
    const WORD FAR *w;
    WORD type = OFFSETOF(lpType), k;
    DWORD at = 0UL, foff;
    PE_RSRC_DATA de;
    HGLOBAL hc, h = 0;
    const W32S_RTABLE_HDR FAR *hdr;
    BYTE FAR *p;

    if (hFile == HFILE_ERROR || !lpTable || IsBadReadPtr(lpTable, 4u) || SELECTOROF(lpType) != 0u)
        return 0;
    if (SELECTOROF(lpName) != 0u && IsBadReadPtr(lpName, 1u))
        return 0;
    if (type == 4u || type == 5u || type == 9u)
        return 0;
    for (w = (const WORD FAR *)(t + 2); w[0] && !at; w += 4u + w[1] * 6u) {
        if (!same_id(t, w[0], lpType))
            continue;
        for (k = 0u; k < w[1]; k++)
            if (same_id(t, w[4u + k * 6u + 3u], lpName)) {
                at = *(const DWORD FAR *)(t + w[4u + k * 6u]);
                break;
            }
        break;
    }
    if (!at || (hc = rsrc_open(hFile, 0UL)) == 0)
        return 0;
    hdr = (const W32S_RTABLE_HDR FAR *)GlobalLock(hc);
    if (rsrc_read(hFile, hdr, at, &de, sizeof de) && de.size != 0UL &&
        rva_to_file_off(hdr, de.data_rva, de.size, &foff) &&
        (h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, de.size)) != 0) {
        p = (BYTE FAR *)GlobalLock(h);
        if (!pe_read_huge(hFile, foff, p, de.size)) {
            GlobalUnlock(h);
            GlobalFree(h);
            h = 0;
        } else {
            GlobalUnlock(h);
            if (type == PE_RT_VERSION) {
                HGLOBAL v = ver_convert_32to16(h, de.size);
                if (!v)
                    GlobalFree(h);
                h = v;
            }
        }
    }
    GlobalUnlock(hc);
    GlobalFree(hc);
    return h;
}
