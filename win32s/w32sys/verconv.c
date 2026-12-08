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
 *     +0 WORD wLength        total node size in bytes (including children,
 *                            excluding trailing padding after the last byte)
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
 * UNVERIFIED: whether Microsoft's W32SYS.DLL preserves Unicode code-page
 * keys/entries (040904B0 / code page 1200) verbatim or rewrites 04B0 to
 * 04E4 (1252), and how it maps non-ASCII UTF-16 characters above U+00FF.
 * Settled by running VRP.EXE sections `size` and `query` on PE32.DLL against
 * Microsoft's W32SYS.DLL.
 */
#include "w32sys.h"

#define U16_RD(p)       (*(const WORD FAR *)(p))
#define U16_WR(p, v)    (*(WORD FAR *)(p) = (v))

static BYTE wchar_to_ansi(WORD wc)
{
    if (wc == 0u)
        return 0u;
    if (wc < 0x0100u)
        return (BYTE)wc;
    return (BYTE)'?';
}

/* Return TRUE if `raw` begins with a Win32 UTF-16 VS_VERSION_INFO root node
 * (wType 0 or 1 at +4, UTF-16-LE "VS_VERSION_INFO\0" at +6..+37). */
BOOL ver_is_utf16(const BYTE FAR *raw, DWORD len)
{
    static const char key[] = "VS_VERSION_INFO";
    WORD i;

    if (!raw || len < 40UL || len > 0xFFFFUL)
        return FALSE;
    if (U16_RD(raw) < 40u || U16_RD(raw + 4) > 1u)
        return FALSE;
    for (i = 0u; i < 16u; i++) {
        if (U16_RD(raw + 6u + (i << 1)) != (WORD)(BYTE)key[i])
            return FALSE;
    }
    return TRUE;
}

static BOOL out_byte(BYTE FAR *dst, WORD *pos, WORD cap, BYTE b)
{
    if (*pos >= cap)
        return FALSE;
    dst[(*pos)++] = b;
    return TRUE;
}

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

    /* Convert child nodes, each aligned to 4 bytes in both input and output. */
    {
        DWORD cp = ((DWORD)p + 3UL) & ~3UL;
        while (cp + 6UL <= (DWORD)node_end) {
            WORD clen = U16_RD(src + (WORD)cp);
            DWORD next_cp;
            if (clen < 6u)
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

    U16_WR(dst + out_start, (WORD)(*dst_pos - out_start));
    return TRUE;
}

HGLOBAL ver_convert_32to16(const BYTE FAR *raw, DWORD len)
{
    HGLOBAL hOut, hShrunk;
    BYTE FAR *dst;
    WORD cap, pos = 0u;

    if (!raw || len < 40UL || len > 0xFFFFUL)
        return (HGLOBAL)0;

    cap = (WORD)len;
    hOut = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (DWORD)cap);
    if (!hOut)
        return (HGLOBAL)0;
    dst = (BYTE FAR *)GlobalLock(hOut);
    if (!dst) {
        GlobalFree(hOut);
        return (HGLOBAL)0;
    }

    if (!convert_node(raw, 0u, cap, dst, &pos, cap, 0u) || pos == 0u) {
        GlobalUnlock(hOut);
        GlobalFree(hOut);
        return (HGLOBAL)0;
    }

    GlobalUnlock(hOut);
    /* Shrink the global block to the exact converted length so GlobalSize
     * matches the 16-bit VS_VERSIONINFO closely (VER.DLL uses GlobalSize
     * for GetFileResourceSize and checks root wLength <= GlobalSize). */
    hShrunk = GlobalReAlloc(hOut, (DWORD)pos, GMEM_MOVEABLE);
    return hShrunk ? hShrunk : hOut;
}
