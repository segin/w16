/*
 * modtab.c - 16-bit NE module tables for Win32 DLLs, resource handlers, and
 * per-process WIN32S.EXE module-table rewriting (ARCHITECTURE.md 12.20, 12.23).
 *
 * Observed on Windows 3.1 (TK83, tests/apps/tk83.c; kernel/module.c
 * module_of_exe):
 *   - For each Win32 DLL, WIN32S16 constructs a 16-bit module table in memory
 *     without KERNEL's loader: a moveable block starting "NE", usage 1, flags
 *     8000h (NEF_LIBRARY), 0 segments, 8 bytes of Win32s private data at
 *     40h..47h, a resource table at 48h whose types point to Win32s's resource
 *     handler, a resident name, an empty entry table, a load-file OFSTRUCT
 *     record, and expected Windows version 030Ah (critical: USER's LoadBitmap
 *     checks GetExpWinVer and treats < 3.0 as Windows 2.x bitmaps).
 *   - The block is made its own owner via FarSetOwner(modsel, modsel) and is
 *     NOT linked into KERNEL's module list (offset 06h = 0).
 *   - A second moveable block of 80h bytes, owned by modsel via
 *     FarSetOwner(inst, modsel), serves as the Win32 DLL's 16-bit hInstance.
 *   - For WIN32S.EXE's own module (W32SXXXX), Win32s rewrites the load-file
 *     path in the module table's OFSTRUCT (offset 0Ah) to the Win32 program's
 *     path so each Win32 program gets a separate 16-bit module (and separate
 *     USER window-class namespace; TK87), and installs a resource handler on
 *     icons that fills an AllocResource block and chains to the replaced
 *     handler (USER's LoadDIBIconHandler -> KERNEL's DefResourceHandler; TK81).
 */
#include "win32s16.h"

#define NE_OFF_RSRC     0x0048u         /* 64-byte NE header + 8 private bytes */
#define RSRC_SHIFT      4u              /* 16-byte resource granularity (TK83) */

typedef HGLOBAL (FAR PASCAL *RSRC_PROC)(HGLOBAL hMem, HINSTANCE hInst, HRSRC hRsrc);

/* Tracked Win32 resource entry belonging to a synthetic 16-bit module */
typedef struct W32S_RSRC_ITEM {
    WORD  type_id;                      /* 0x8000|id, or 0 if named */
    WORD  hrsrc;                        /* offset of ne_rsrc_name in mod_sel */
    DWORD w32_data_addr;                /* Win32 address of resource data */
    DWORD data_size;                    /* byte length of resource data */
} W32S_RSRC_ITEM;

/* Dynamic list node for one synthetic Win32 DLL 16-bit module (no fixed cap) */
typedef struct W32S_MOD {
    struct W32S_MOD FAR *next;
    HGLOBAL self_hnd;
    HGLOBAL mod_hnd;                    /* moveable handle of "NE" table */
    WORD    mod_sel;                    /* locked selector of "NE" table */
    HGLOBAL inst_hnd;                   /* 80h-byte 16-bit hInstance block */
    DWORD   w32_base;                   /* Win32 HMODULE / image base */
    WORD    rsrc_count;
    HGLOBAL rsrc_hnd;                   /* array of W32S_RSRC_ITEM */
    W32S_RSRC_ITEM FAR *rsrc;
} W32S_MOD;

/* Dynamic list node for a hooked resource type on a loaded WIN32S.EXE module */
typedef struct W32S_EXE_HOOK {
    struct W32S_EXE_HOOK FAR *next;
    HGLOBAL self_hnd;
    WORD    hmod;                       /* hModule of WIN32S.EXE instance */
    WORD    rsrc_type;                  /* integer RT_* (e.g. RT_ICON = 3) */
    RSRC_PROC prev;                     /* replaced handler (e.g. USER's DIB handler) */
    DWORD   w32_data_addr;              /* Win32 address of replacement payload */
    DWORD   data_size;
} W32S_EXE_HOOK;

static W32S_MOD FAR *mod_head;
static W32S_EXE_HOOK FAR *exe_hook_head;

/* ---- small helpers ---- */

static BOOL str_ieq(LPCSTR a, LPCSTR b)
{
    if (!a || !b)
        return a == b;
    while (*a && *b) {
        if (w32s_upper(*a) != w32s_upper(*b))
            return FALSE;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static BOOL same_type(const W32S_RSRC_DESC FAR *a, const W32S_RSRC_DESC FAR *b)
{
    if (a->type_id || b->type_id)
        return a->type_id == b->type_id;
    return str_ieq(a->type_name, b->type_name);
}

static WORD put_pstr_upper(BYTE FAR *dst, LPCSTR s, WORD max_len)
{
    WORD n = 0;
    if (s) {
        while (s[n] && n < max_len) {
            dst[1 + n] = (BYTE)w32s_upper(s[n]);
            n++;
        }
    }
    dst[0] = (BYTE)n;
    return (WORD)(1u + n);
}

/* Copy `len` bytes from Win32 flat memory into a locked 16-bit HGLOBAL
 * (handles blocks larger than 64 KB via __AHINCR). */
static BOOL copy_flat_to_hglobal(DWORD w32_addr, HGLOBAL h, DWORD len)
{
    BYTE FAR *p;
    WORD sel, off;
    DWORD done = 0;

    if (!len)
        return TRUE;
    if (!w32s_flat_ds)
        return FALSE;
    p = (BYTE FAR *)GlobalLock(h);
    if (!p)
        return FALSE;
    sel = SELECTOROF(p);
    off = OFFSETOF(p);
    while (done < len) {
        WORD chunk = off ? (WORD)(0x10000UL - (DWORD)off) : 0x8000u;
        if (chunk > 0x8000u)
            chunk = 0x8000u;
        if ((DWORD)chunk > (len - done))
            chunk = (WORD)(len - done);
        w32s_flat_read(w32s_flat_ds, w32_addr + done, MAKELP(sel, off), chunk);
        done += (DWORD)chunk;
        if ((DWORD)off + (DWORD)chunk >= 0x10000UL) {
            sel = (WORD)(sel + w32s_ahincr);
            off = 0;
        } else {
            off = (WORD)(off + chunk);
        }
    }
    GlobalUnlock(h);
    return TRUE;
}

/* Chain to USER's DIB converter for RT_CURSOR (1) or RT_ICON (3) when USER
 * is loaded (USER.356 LoadDIBCursorHandler, USER.357 LoadDIBIconHandler;
 * kernel/resource.c, ARCHITECTURE.md 12.20). */
static HGLOBAL maybe_user_dib_convert(WORD type_id, HGLOBAL hBlock,
                                      HINSTANCE hInst, HRSRC hRsrc)
{
    WORD ord;
    HMODULE hu;
    RSRC_PROC proc;

    if (type_id == (0x8000u | 1u))
        ord = 356u;
    else if (type_id == (0x8000u | 3u))
        ord = 357u;
    else
        return hBlock;

    hu = GetModuleHandle("USER");
    if (!hu)
        return hBlock;
    proc = (RSRC_PROC)GetProcAddress(hu, MAKEINTRESOURCE(ord));
    if (!proc)
        return hBlock;
    return proc(hBlock, hInst, hRsrc);
}

/* ---- Resource handlers ---- */

/* Resource handler placed into every ne_rsrc_type of a synthetic Win32 DLL
 * 16-bit module table (TK83). */
HGLOBAL W32S16API W32S_RsrcHandler(HGLOBAL hMem, HINSTANCE hInst, HRSRC hRsrc)
{
    WORD mod_sel;
    W32S_MOD FAR *m;
    W32S_RSRC_ITEM FAR *it = NULL;
    WORD i;
    HGLOBAL g;

    if (hMem && !(GlobalFlags(hMem) & GMEM_DISCARDED))
        return hMem;

    mod_sel = K_GETEXEPTR((WORD)hInst);
    if (!mod_sel)
        return 0;
    for (m = mod_head; m; m = m->next)
        if ((m->mod_sel | 3u) == (mod_sel | 3u))
            break;
    if (!m || !m->rsrc)
        return 0;

    for (i = 0; i < m->rsrc_count; i++)
        if (m->rsrc[i].hrsrc == (WORD)hRsrc) {
            it = &m->rsrc[i];
            break;
        }
    if (!it)
        return 0;

    if (hMem)
        g = GlobalReAlloc(hMem, it->data_size ? it->data_size : 1UL, 0);
    else
        g = AllocResource(hInst, hRsrc, it->data_size ? it->data_size : 1UL);
    if (!g)
        return 0;

    if (it->data_size && !copy_flat_to_hglobal(it->w32_data_addr, g, it->data_size)) {
        if (!hMem)
            GlobalFree(g);
        return 0;
    }

    return maybe_user_dib_convert(it->type_id, g, hInst, hRsrc);
}

/* Resolve integer RT_* type of hRsrc from the NE resource table at hmod,
 * or 0 if not found / string-named. */
static WORD find_rsrc_type(WORD hmod, HRSRC hRsrc)
{
    DWORD lim = w32s_lsl32(hmod);
    BYTE FAR *t;
    WORD o_rsrc, pos, target = (WORD)hRsrc;

    if (lim < 0x3FUL)
        return 0;
    t = (BYTE FAR *)MAKELP(hmod, 0);
    if (*(WORD FAR *)t != 0x454Eu)
        return 0;
    o_rsrc = *(WORD FAR *)(t + 0x24);
    if (!o_rsrc || (DWORD)o_rsrc + 4UL > lim + 1UL)
        return 0;

    pos = (WORD)(o_rsrc + 2u);
    while ((DWORD)pos + 2UL <= lim + 1UL) {
        WORD tid = *(WORD FAR *)(t + pos);
        WORD cnt;
        DWORD end_pos;
        if (!tid)
            break;
        if ((DWORD)pos + 8UL > lim + 1UL)
            break;
        cnt = *(WORD FAR *)(t + pos + 2u);
        end_pos = (DWORD)pos + 8UL + ((DWORD)cnt << 3) + ((DWORD)cnt << 2);
        if (end_pos > lim + 1UL)
            break;
        if ((DWORD)target >= (DWORD)pos + 8UL && (DWORD)target < end_pos)
            return (tid & 0x8000u) ? (WORD)(tid & 0x7FFFu) : 0u;
        pos = (WORD)end_pos;
    }
    return 0;
}

/* Resource handler installed via SetResourceHandler on WIN32S.EXE's module
 * for a Win32 program's icons/cursors (ARCHITECTURE.md 12.20, TK81): fills
 * an AllocResource block with the Win32 data and calls the replaced handler
 * (USER's LoadDIBIconHandler, which calls KERNEL's DefResourceHandler). */
HGLOBAL W32S16API W32S_ExeRsrcHandler(HGLOBAL hMem, HINSTANCE hInst, HRSRC hRsrc)
{
    WORD hmod, rtype;
    W32S_EXE_HOOK FAR *hk;
    HGLOBAL g;

    if (hMem && !(GlobalFlags(hMem) & GMEM_DISCARDED))
        return hMem;

    hmod = K_GETEXEPTR((WORD)hInst);
    if (!hmod)
        return 0;
    rtype = find_rsrc_type(hmod, hRsrc);

    /* Find matching hook by module and resource type */
    for (hk = exe_hook_head; hk; hk = hk->next) {
        if ((hk->hmod | 3u) != (hmod | 3u))
            continue;
        if (rtype && hk->rsrc_type != rtype)
            continue;
        if (hk->w32_data_addr && hk->data_size) {
            if (hMem)
                g = GlobalReAlloc(hMem, hk->data_size, 0);
            else
                g = AllocResource(hInst, hRsrc, hk->data_size);
            if (!g)
                return 0;
            if (!copy_flat_to_hglobal(hk->w32_data_addr, g, hk->data_size)) {
                if (!hMem)
                    GlobalFree(g);
                return 0;
            }
            if (hk->prev)
                return hk->prev(g, hInst, hRsrc);
            return g;
        }
        if (hk->prev)
            return hk->prev(hMem, hInst, hRsrc);
    }
    return 0;
}

/* ---- Synthetic 16-bit NE module table creation and teardown ---- */

/*
 * Build a 16-bit NE module table and 80h-byte hInstance block for a Win32 DLL
 * (ARCHITECTURE.md 12.20, TK83). Returns the 16-bit hInstance, or 0 on failure.
 */
HINSTANCE modtab_create(LPCSTR modname, LPCSTR filepath, DWORD w32_base,
                        const W32S_RSRC_DESC FAR *rsrcs, WORD nrsrcs)
{
    HGLOBAL grp_hnd = 0, node_hnd = 0, rsrc_hnd = 0, mod_hnd = 0, inst_hnd = 0;
    WORD FAR *grp = NULL;
    W32S_MOD FAR *m = NULL;
    W32S_RSRC_ITEM FAR *items = NULL;
    BYTE FAR *b = NULL;
    WORD ntypes = 0, i, t, mod_sel;
    DWORD rsrc_table_bytes, str_bytes = 0, total;
    WORD rn_len, lf_len, path_len;
    WORD o_rsrc, o_str, o_rn, o_end, o_lf, pos;

    /* 1. Group resources by type dynamically (no fixed type-count limit). */
    if (nrsrcs && rsrcs) {
        grp_hnd = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, (DWORD)nrsrcs << 1);
        if (!grp_hnd)
            return 0;
        grp = (WORD FAR *)GlobalLock(grp_hnd);
        if (!grp) {
            GlobalFree(grp_hnd);
            return 0;
        }
        for (i = 0; i < nrsrcs; i++) {
            WORD found = 0xFFFFu;
            for (t = 0; t < i; t++) {
                if (same_type(&rsrcs[i], &rsrcs[t])) {
                    found = grp[t];
                    break;
                }
            }
            if (found == 0xFFFFu) {
                grp[i] = ntypes++;
                if (!rsrcs[i].type_id && rsrcs[i].type_name) {
                    WORD n = w32s_slen(rsrcs[i].type_name);
                    if (n > 255u)
                        n = 255u;
                    str_bytes += 1UL + (DWORD)n;
                }
            } else {
                grp[i] = found;
            }
            if (!rsrcs[i].name_id && rsrcs[i].res_name) {
                WORD n = w32s_slen(rsrcs[i].res_name);
                if (n > 255u)
                    n = 255u;
                str_bytes += 1UL + (DWORD)n;
            }
        }
    } else {
        nrsrcs = 0;
    }

    /* 2. Compute exact block size (NE architectural limit is 64 KB). */
    o_rsrc = NE_OFF_RSRC;
    /* shift(2) + ntypes*8 + nrsrcs*12 + end_zero(2) + strings + str_end(1) */
    rsrc_table_bytes = 2UL + ((DWORD)ntypes << 3) + ((DWORD)nrsrcs << 3) +
                       ((DWORD)nrsrcs << 2) + 2UL;
    rn_len = modname ? w32s_slen(modname) : 0;
    if (rn_len > 8u)
        rn_len = 8u;
    path_len = filepath ? w32s_slen(filepath) : 0;
    if (path_len > 127u)
        path_len = 127u;
    lf_len = (WORD)(8u + path_len + 1u);

    total = (DWORD)o_rsrc + rsrc_table_bytes + str_bytes + 1UL +
            (DWORD)(1u + rn_len + 3u) + 6UL + (DWORD)lf_len;
    if (total > 0xFFF0UL)
        goto fail;

    /* 3. Allocate tracking node, resource item array, NE block, hInstance. */
    node_hnd = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, sizeof(W32S_MOD));
    if (!node_hnd)
        goto fail;
    m = (W32S_MOD FAR *)GlobalLock(node_hnd);
    if (!m)
        goto fail;

    if (nrsrcs) {
        rsrc_hnd = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE,
                               ((DWORD)nrsrcs << 3) + ((DWORD)nrsrcs << 2));
        if (!rsrc_hnd)
            goto fail;
        items = (W32S_RSRC_ITEM FAR *)GlobalLock(rsrc_hnd);
        if (!items)
            goto fail;
    }

    mod_hnd = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, total);
    if (!mod_hnd)
        goto fail;
    b = (BYTE FAR *)GlobalLock(mod_hnd);
    if (!b)
        goto fail;
    mod_sel = SELECTOROF(b);

    inst_hnd = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, 0x80UL);
    if (!inst_hnd)
        goto fail;

    /* 4. Populate NE module table in the layout KERNEL expects (TK83, 12.20). */
    o_str = (WORD)(o_rsrc + (WORD)rsrc_table_bytes);
    o_rn  = (WORD)(o_str + (WORD)str_bytes + 1u);
    o_end = (WORD)(o_rn + 1u + rn_len + 3u);
    o_lf  = (WORD)(o_end + 6u);

    *(WORD FAR *)(b + 0x00) = 0x454Eu;  /* "NE" */
    *(WORD FAR *)(b + 0x02) = 1u;       /* usage count */
    *(WORD FAR *)(b + 0x04) = o_end;    /* empty entry table */
    *(WORD FAR *)(b + 0x06) = 0u;       /* not linked into KERNEL module list */
    *(WORD FAR *)(b + 0x08) = 0u;       /* no DGROUP segment */
    *(WORD FAR *)(b + 0x0A) = o_lf;     /* load-file OFSTRUCT */
    *(WORD FAR *)(b + 0x0C) = 0x8000u;  /* NEF_LIBRARY */
    *(WORD FAR *)(b + 0x1C) = 0u;       /* seg_count = 0 */
    *(WORD FAR *)(b + 0x22) = o_rsrc;   /* seg_off = rsrc_off */
    *(WORD FAR *)(b + 0x24) = o_rsrc;   /* rsrc_off */
    *(WORD FAR *)(b + 0x26) = o_rn;     /* resname_off */
    *(WORD FAR *)(b + 0x28) = o_end;    /* modref_off */
    *(WORD FAR *)(b + 0x2A) = o_end;    /* impname_off */
    *(WORD FAR *)(b + 0x3E) = 0x030Au;  /* expected Windows 3.10 (GetExpWinVer) */

    /* 8 bytes of private Win32s data at 40h..47h (observed position in TK83).
     * UNVERIFIED: Microsoft's layout of these 8 bytes is not observed; here
     * we store the Win32 image base and a far pointer to our W32S_MOD node. */
    *(DWORD FAR *)(b + 0x40) = w32_base;
    *(DWORD FAR *)(b + 0x44) = (DWORD)m;

    /* Resource table at 48h */
    *(WORD FAR *)(b + o_rsrc) = RSRC_SHIFT;
    pos = (WORD)(o_rsrc + 2u);
    {
        WORD str_pos = o_str;
        WORD item_idx = 0;

        for (t = 0; t < ntypes; t++) {
            WORD count = 0;
            WORD first_idx = 0;
            WORD tid;

            for (i = 0; i < nrsrcs; i++) {
                if (grp[i] == t) {
                    if (!count)
                        first_idx = i;
                    count++;
                }
            }
            if (rsrcs[first_idx].type_id) {
                tid = (WORD)(rsrcs[first_idx].type_id | 0x8000u);
            } else {
                tid = (WORD)(str_pos - o_rsrc);
                str_pos = (WORD)(str_pos + put_pstr_upper(b + str_pos,
                                                          rsrcs[first_idx].type_name, 255u));
            }

            *(WORD FAR *)(b + pos + 0) = tid;
            *(WORD FAR *)(b + pos + 2) = count;
            *(FARPROC FAR *)(b + pos + 4) = (FARPROC)W32S_RsrcHandler;
            pos = (WORD)(pos + 8u);

            for (i = 0; i < nrsrcs; i++) {
                DWORD units;
                WORD nid;
                if (grp[i] != t)
                    continue;
                if (rsrcs[i].name_id) {
                    nid = (WORD)(rsrcs[i].name_id | 0x8000u);
                } else {
                    nid = (WORD)(str_pos - o_rsrc);
                    str_pos = (WORD)(str_pos + put_pstr_upper(b + str_pos,
                                                              rsrcs[i].res_name, 255u));
                }
                units = (rsrcs[i].data_size + ((1UL << RSRC_SHIFT) - 1UL)) >> RSRC_SHIFT;
                if (units > 0xFFFFUL)
                    units = 0xFFFFUL;

                *(WORD FAR *)(b + pos + 0)  = (WORD)(item_idx + 1u);
                *(WORD FAR *)(b + pos + 2)  = (WORD)units;
                *(WORD FAR *)(b + pos + 4)  = 0x0010u;  /* moveable (TK83) */
                *(WORD FAR *)(b + pos + 6)  = nid;
                *(WORD FAR *)(b + pos + 8)  = 0u;       /* handle */
                *(WORD FAR *)(b + pos + 10) = 0u;       /* usage */

                items[item_idx].type_id       = tid;
                items[item_idx].hrsrc         = pos;
                items[item_idx].w32_data_addr = rsrcs[i].w32_data_addr;
                items[item_idx].data_size     = rsrcs[i].data_size;
                item_idx++;
                pos = (WORD)(pos + 12u);
            }
        }
    }
    *(WORD FAR *)(b + pos) = 0u;        /* end of resource types */

    /* Resident name table */
    put_pstr_upper(b + o_rn, modname ? modname : "W32DLL", 8u);

    /* Load-file OFSTRUCT (kernel/mdb.c: length byte, fixed=1, 6 zero bytes, path) */
    b[o_lf] = (BYTE)(lf_len - 1u);
    b[o_lf + 1] = 1u;
    if (filepath && path_len) {
        WORD k;
        for (k = 0; k < path_len; k++)
            b[o_lf + 8u + k] = (BYTE)w32s_upper(filepath[k]);
        b[o_lf + 8u + path_len] = 0;
    }

    /* Ownership as observed in TK83 / kernel/module.c:
     * mod_sel owns itself, and mod_sel owns the 80h-byte hInstance block. */
    K_FARSETOWNER(mod_sel, mod_sel);
    K_FARSETOWNER((WORD)inst_hnd, mod_sel);

    m->self_hnd   = node_hnd;
    m->mod_hnd    = mod_hnd;
    m->mod_sel    = mod_sel;
    m->inst_hnd   = inst_hnd;
    m->w32_base   = w32_base;
    m->rsrc_count = nrsrcs;
    m->rsrc_hnd   = rsrc_hnd;
    m->rsrc       = items;
    m->next       = mod_head;
    mod_head      = m;

    if (grp_hnd) {
        GlobalUnlock(grp_hnd);
        GlobalFree(grp_hnd);
    }
    return (HINSTANCE)inst_hnd;

fail:
    if (inst_hnd)
        GlobalFree(inst_hnd);
    if (mod_hnd) {
        if (b)
            GlobalUnlock(mod_hnd);
        GlobalFree(mod_hnd);
    }
    if (rsrc_hnd) {
        if (items)
            GlobalUnlock(rsrc_hnd);
        GlobalFree(rsrc_hnd);
    }
    if (node_hnd) {
        if (m)
            GlobalUnlock(node_hnd);
        GlobalFree(node_hnd);
    }
    if (grp_hnd) {
        if (grp)
            GlobalUnlock(grp_hnd);
        GlobalFree(grp_hnd);
    }
    return 0;
}

static void free_mod_node(W32S_MOD FAR *m)
{
    WORD i;
    HGLOBAL nh;

    /* Free any loaded resource blocks recorded in the NE table */
    if (m->mod_sel && m->rsrc) {
        for (i = 0; i < m->rsrc_count; i++) {
            WORD h = *(WORD FAR *)MAKELP(m->mod_sel, m->rsrc[i].hrsrc + 8u);
            if (h) {
                GlobalFree((HGLOBAL)h);
                *(WORD FAR *)MAKELP(m->mod_sel, m->rsrc[i].hrsrc + 8u) = 0;
            }
        }
    }
    if (m->inst_hnd)
        GlobalFree(m->inst_hnd);
    if (m->mod_hnd) {
        /* Clear "NE" signature before freeing so KERNEL drops its foreign entry */
        *(WORD FAR *)MAKELP(m->mod_sel, 0) = 0;
        GlobalUnlock(m->mod_hnd);
        GlobalFree(m->mod_hnd);
    }
    if (m->rsrc_hnd) {
        GlobalUnlock(m->rsrc_hnd);
        GlobalFree(m->rsrc_hnd);
    }
    nh = m->self_hnd;
    GlobalUnlock(nh);
    GlobalFree(nh);
}

BOOL modtab_destroy(HINSTANCE hInst)
{
    W32S_MOD FAR *m, FAR *prev = NULL;
    for (m = mod_head; m; prev = m, m = m->next) {
        if ((WORD)m->inst_hnd == (WORD)hInst ||
            (m->mod_sel | 3u) == ((WORD)hInst | 3u)) {
            if (prev)
                prev->next = m->next;
            else
                mod_head = m->next;
            free_mod_node(m);
            return TRUE;
        }
    }
    return FALSE;
}

void modtab_destroy_all(void)
{
    while (mod_head) {
        W32S_MOD FAR *m = mod_head;
        mod_head = m->next;
        free_mod_node(m);
    }
}

/* ---- Hooking a loaded WIN32S.EXE module's resource type (TK81) ---- */

BOOL modtab_hook_exe_rsrc(HINSTANCE hExeInst, WORD rsrc_type,
                          DWORD w32_data_addr, DWORD data_size)
{
    WORD hmod = K_GETEXEPTR((WORD)hExeInst);
    W32S_EXE_HOOK FAR *hk;
    HGLOBAL hh;
    FARPROC prev;

    if (!hmod || !rsrc_type)
        return FALSE;

    for (hk = exe_hook_head; hk; hk = hk->next) {
        if ((hk->hmod | 3u) == (hmod | 3u) && hk->rsrc_type == rsrc_type) {
            hk->w32_data_addr = w32_data_addr;
            hk->data_size = data_size;
            return TRUE;
        }
    }

    hh = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, sizeof(W32S_EXE_HOOK));
    if (!hh)
        return FALSE;
    hk = (W32S_EXE_HOOK FAR *)GlobalLock(hh);
    if (!hk) {
        GlobalFree(hh);
        return FALSE;
    }

    prev = SetResourceHandler(hExeInst, MAKEINTRESOURCE(rsrc_type),
                              (FARPROC)W32S_ExeRsrcHandler);
    if (!prev) {
        GlobalUnlock(hh);
        GlobalFree(hh);
        return FALSE;
    }

    hk->self_hnd      = hh;
    hk->hmod          = hmod;
    hk->rsrc_type     = rsrc_type;
    hk->prev          = (RSRC_PROC)prev;
    hk->w32_data_addr = w32_data_addr;
    hk->data_size     = data_size;
    hk->next          = exe_hook_head;
    exe_hook_head     = hk;
    return TRUE;
}

void modtab_unhook_exe_all(void)
{
    while (exe_hook_head) {
        W32S_EXE_HOOK FAR *hk = exe_hook_head;
        HGLOBAL hh = hk->self_hnd;
        exe_hook_head = hk->next;
        if (hk->hmod && hk->prev)
            SetResourceHandler((HINSTANCE)hk->hmod,
                               MAKEINTRESOURCE(hk->rsrc_type),
                               (FARPROC)hk->prev);
        GlobalUnlock(hh);
        GlobalFree(hh);
    }
}

/* ---- Per-process WIN32S.EXE module-table path rewrite (TK87, 12.20) ---- */

/*
 * Rewrite the load-file path inside WIN32S.EXE's module table OFSTRUCT
 * (offset 0Ah) to the Win32 program's path, so KERNEL's FindExeFile does not
 * reuse this module for the next Win32 program (ARCHITECTURE.md 12.20,
 * kernel/module.c).
 * UNVERIFIED: how Microsoft's WIN32S16 handles a Win32 path longer than
 * WIN32S.EXE's original OFSTRUCT room in the module table (here we grow the
 * module block with GlobalReAlloc when needed, since KERNEL places the
 * load-file OFSTRUCT at the end of the module table: kernel/mdb.c).
 */
BOOL modtab_patch_exe_path(HINSTANCE hExeInst, LPCSTR win32_path)
{
    WORD hmod, o_lf, plen, need, i;
    DWORD lim;
    BYTE FAR *t;

    if (!hExeInst || !win32_path || !win32_path[0])
        return FALSE;
    hmod = K_GETEXEPTR((WORD)hExeInst);
    if (!hmod)
        return FALSE;

    lim = w32s_lsl32(hmod);
    if (lim < 0x3FUL)
        return FALSE;
    t = (BYTE FAR *)MAKELP(hmod, 0);
    if (*(WORD FAR *)t != 0x454Eu)      /* "NE" */
        return FALSE;

    o_lf = *(WORD FAR *)(t + 0x0A);     /* MDB_LOADFILE */
    if (!o_lf || (DWORD)o_lf + 8UL > lim + 1UL)
        return FALSE;

    plen = w32s_slen(win32_path);
    if (plen > 127u)
        plen = 127u;
    need = (WORD)(o_lf + 8u + plen + 1u);
    if ((DWORD)need > lim + 1UL) {
        HGLOBAL h = (HGLOBAL)LOWORD(GlobalHandle(hmod));
        if (!h || !GlobalReAlloc(h, (DWORD)need, GMEM_MOVEABLE))
            return FALSE;
        lim = w32s_lsl32(hmod);
        if ((DWORD)need > lim + 1UL)
            return FALSE;
        t = (BYTE FAR *)MAKELP(hmod, 0);
    }

    t[o_lf] = (BYTE)(7u + plen + 1u);   /* OFSTRUCT length byte */
    /* upper case, with forward slashes (3.1 with Win32s 1.30c, TK87:
       "C:/WIN32APP/FREECELL/FREECELL.EXE") */
    for (i = 0; i < plen; i++)
        t[o_lf + 8u + i] = win32_path[i] == '\\' ? (BYTE)'/'
                                                  : (BYTE)w32s_upper(win32_path[i]);
    t[o_lf + 8u + plen] = 0;
    return TRUE;
}
