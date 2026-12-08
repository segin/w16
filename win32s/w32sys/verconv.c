/*
 * verconv.c - Win32 (UTF-16) VS_VERSIONINFO to Win16 (ANSI) VS_VERSIONINFO
 * converter for w16's W32SYS.DLL (LoadPEResource, ARCHITECTURE.md 20.2).
 *
 * Format facts (Windows 3.1 SDK Vol. 3/4, Win32 SDK, tools/mkver.py,
 * tools/mkpe.py):
 *
 *   Win32 (32-bit) node:
 *     +0 WORD wLength        total node size in bytes (including children)
 *     +2 WORD wValueLength   for wType==1 (text): WCHAR count (incl. NUL);
 *                            for wType==0 (binary): byte count
 *     +4 WORD wType          1 = text, 0 = binary
 *     +6 WCHAR szKey[]       UTF-16-LE NUL-terminated key
 *     pad4                   0..3 zero bytes to 4-byte boundary from root
 *     value                  wValueLength*2 bytes (text) or wValueLength bytes
 *     pad4 before each child child nodes until node_start + wLength
 *
 *   Win16 (16-bit) node:
 *     +0 WORD wLength        total node size in bytes (including children
 *                            and, as Microsoft's W32SYS.DLL writes it, the
 *                            padding to 4 after the last byte)
 *     +2 WORD wValueLength   byte count of value (for text, incl. NUL)
 *     +4 char szKey[]        ANSI NUL-terminated key
 *     pad4                   0..3 zero bytes to 4-byte boundary from root
 *     value                  wValueLength bytes
 *     pad4 before each child child nodes until node_start + wLength
 *
 * Because every header drops 2 bytes (wType) and every UTF-16 character
 * halves to 1 byte (with 4-byte alignment never expanding past the UTF-16
 * alignment), the 16-bit output is always no larger than the 32-bit input.
 *
 * Observed (Microsoft's W32SYS.DLL with VRP): code page 1200 keys stay as
 * they are ("040904B0", Translation 0409 04B0). */
#include "w32sys.h"

#define U16_RD(p)       (*(const WORD FAR *)(p))
#define U16_WR(p, v)    (*(WORD FAR *)(p) = (v))

/* a UTF-16 character as one byte: its low byte (observed: FEEFh gave EFh,
   VRP's PE16V.DLL against Microsoft's W32SYS.DLL) */
static BYTE wchar_to_ansi(WORD wc)
{
    return (BYTE)wc;
}

/* Observed with Microsoft's W32SYS.DLL (VRP sections size and query on
 * tests/ver/mkinputs.py's PE files, every byte of the result dumped;
 * ARCHITECTURE.md 12.24):
 *  - the conversion is done in place, over the Win32 data: past the 16-bit
 *    block's end the Win32 bytes stay; the padding is zeros;
 *  - each node's wLength counts its padding to 4 bytes;
 *  - a node's children are converted only for the root and for a node
 *    marked text (wType 1): a string table with wType 0 lost its strings;
 *    a child whose wType is neither 0 nor 1 ends its parent's list (a
 *    16-bit block in a PE file came out as its root alone; where 3.1
 *    puts that root's value, 4 bytes on from w16's, is not explained:
 *    no real file has such a block, and it is left as it is);
 *  - the result's handle is the Win32 data's block made the 16-bit
 *    block's size (GlobalSize then rounds it: 160 for 144 bytes). */
static BOOL out_byte(BYTE FAR *dst, WORD *pos, WORD cap, BYTE b)
{
    if (*pos >= cap)
        return FALSE;
    dst[(*pos)++] = b;
    return TRUE;
}

/* padding: zeros */
static BOOL out_pad4(BYTE FAR *dst, WORD *pos, WORD cap)
{
    while ((*pos & 3u) != 0u) {
        if (!out_byte(dst, pos, cap, 0u))
            return FALSE;
    }
    return TRUE;
}

/* Recursively convert one Win32 UTF-16 version node into Win16 ANSI layout.
 * `depth` guards the 16-bit stack against malformed self-referential sizes
 * (standard VS_VERSIONINFO trees are 4 levels deep). */
static BOOL convert_node(const BYTE FAR *src, WORD src_off, WORD src_lim,
                         BYTE FAR *dst, WORD *dst_pos, WORD dst_cap,
                         WORD depth)
{
    WORD wLen, wValLen, wType;
    DWORD end32;
    WORD node_end, p, out_start, out_vlen;

    if (depth > 16u)
        return FALSE;
    if (src_off > src_lim || (WORD)(src_lim - src_off) < 6u)
        return FALSE;

    wLen = U16_RD(src + src_off);
    wValLen = U16_RD(src + src_off + 2u);
    wType = U16_RD(src + src_off + 4u);
    if (wLen < 6u)
        return FALSE;

    end32 = (DWORD)src_off + (DWORD)wLen;
    node_end = end32 > (DWORD)src_lim ? src_lim : (WORD)end32;

    out_start = *dst_pos;
    if ((WORD)(dst_cap - out_start) < 4u)
        return FALSE;
    *dst_pos = (WORD)(out_start + 4u);

    /* Convert UTF-16-LE szKey to ANSI NUL-terminated szKey. */
    p = (WORD)(src_off + 6u);
    while (p <= node_end && (WORD)(node_end - p) >= 2u) {
        WORD wc = U16_RD(src + p);
        p = (WORD)(p + 2u);
        if (!out_byte(dst, dst_pos, dst_cap, wchar_to_ansi(wc)))
            return FALSE;
        if (wc == 0u)
            break;
    }
    if (*dst_pos == (WORD)(out_start + 4u) || dst[*dst_pos - 1u] != 0u) {
        if (!out_byte(dst, dst_pos, dst_cap, 0u))
            return FALSE;
    }

    /* Pad both source and destination to a 4-byte boundary from block start. */
    if ((p & 3u) != 0u) {
        DWORD ap = ((DWORD)p + 3UL) & ~3UL;
        p = ap > (DWORD)node_end ? node_end : (WORD)ap;
    }
    if (!out_pad4(dst, dst_pos, dst_cap))
        return FALSE;

    /* Convert or copy the node's value. */
    out_vlen = 0u;
    if (wValLen > 0u && p < node_end) {
        if (wType == 1u) {
            /* Text value: wValLen counts UTF-16 WCHARs (including NUL). */
            WORD avail_wc = (WORD)((node_end - p) >> 1);
            WORD nwc = wValLen <= avail_wc ? wValLen : avail_wc;
            WORD i;
            for (i = 0u; i < nwc; i++) {
                WORD wc = U16_RD(src + p);
                p = (WORD)(p + 2u);
                if (!out_byte(dst, dst_pos, dst_cap, wchar_to_ansi(wc)))
                    return FALSE;
            }
            out_vlen = nwc;
        } else {
            /* Binary value (VS_FIXEDFILEINFO, Translation, etc.): copy raw. */
            WORD avail = (WORD)(node_end - p);
            WORD nb = wValLen <= avail ? wValLen : avail;
            if ((WORD)(dst_cap - *dst_pos) < nb)
                return FALSE;
            w_copy(dst + *dst_pos, src + p, nb);
            *dst_pos = (WORD)(*dst_pos + nb);
            p = (WORD)(p + nb);
            out_vlen = nb;
        }
    }
    U16_WR(dst + out_start + 2u, out_vlen);

    /* Convert child nodes, each aligned to 4 bytes in both input and output:
       the root's and a text node's only (above) */
    if (depth == 0u || wType == 1u) {
        DWORD cp = ((DWORD)p + 3UL) & ~3UL;
        while (cp + 6UL <= (DWORD)node_end) {
            WORD clen = U16_RD(src + (WORD)cp);
            DWORD next_cp;
            if (clen < 6u || U16_RD(src + (WORD)cp + 4u) > 1u)
                break;
            if (!out_pad4(dst, dst_pos, dst_cap))
                return FALSE;
            if (!convert_node(src, (WORD)cp, node_end,
                              dst, dst_pos, dst_cap, (WORD)(depth + 1u)))
                break;
            next_cp = (cp + (DWORD)clen + 3UL) & ~3UL;
            if (next_cp <= cp)
                break;
            cp = next_cp;
        }
    }

    /* (the node's length with its padding) */
    if (!out_pad4(dst, dst_pos, dst_cap))
        return FALSE;
    U16_WR(dst + out_start, (WORD)(*dst_pos - out_start));
    return TRUE;
}

/* Convert the Win32 block in hRaw (len bytes) in place; the handle comes
   back made the 16-bit block's size, 0 if it is no version block. */
HGLOBAL ver_convert_32to16(HGLOBAL hRaw, DWORD len)
{
    HGLOBAL hSrc, hShrunk;
    BYTE FAR *src;
    BYTE FAR *dst;
    WORD cap, pos = 0u;
    BOOL ok;

    if (!hRaw || len < 6UL || len > 0xFFFFUL)
        return (HGLOBAL)0;
    cap = (WORD)len;
    /* the Win32 data read from a copy, the result written over it */
    hSrc = GlobalAlloc(GMEM_MOVEABLE, (DWORD)cap);
    if (!hSrc)
        return (HGLOBAL)0;
    src = (BYTE FAR *)GlobalLock(hSrc);
    dst = (BYTE FAR *)GlobalLock(hRaw);
    if (!src || !dst) {
        if (src)
            GlobalUnlock(hSrc);
        if (dst)
            GlobalUnlock(hRaw);
        GlobalFree(hSrc);
        return (HGLOBAL)0;
    }
    w_copy(src, dst, cap);
    ok = convert_node(src, 0u, cap, dst, &pos, cap, 0u) && pos != 0u;
    GlobalUnlock(hRaw);
    GlobalUnlock(hSrc);
    GlobalFree(hSrc);
    if (!ok)
        return (HGLOBAL)0;
    hShrunk = GlobalReAlloc(hRaw, (DWORD)pos, GMEM_MOVEABLE);
    return hShrunk ? hShrunk : hRaw;
}
