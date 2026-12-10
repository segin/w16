/*
 * util.c - OLESVR's memory, string, list and DDE data helpers, and the
 * parser of DDE EXECUTE command strings (ARCHITECTURE.md 16.2).
 */
#include "olesvr.h"

HINSTANCE svr_inst;
SRV FARP *svr_list;
WORD cf_native, cf_ownerlink, cf_objectlink, cf_binary;

/* ---- memory (each server's is freed when it is revoked) ---- */

/* Small blocks come from the library's local heap, as Windows 3.1's
   OLESVR keeps its own (it imports LocalAlloc): the global heap, whose
   free blocks clients' DDE blocks reuse, then looks as it does with 3.1's.
   What does not fit there goes to a shared global block: no limit. */
void FARP *mem_alloc(DWORD n)
{
    HGLOBAL h;
    if (n < 0x1000) {
        HLOCAL l = LocalAlloc(LMEM_FIXED | LMEM_ZEROINIT, (UINT)(n ? n : 1));
        if (l)
            return MAKELP(SELECTOROF((void FAR *)&svr_inst), (WORD)l);
    }
    h = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT | GMEM_SHARE, n ? n : 1);
    return h ? GlobalLock(h) : NULL;
}

void mem_free(void FARP *p)
{
    if (!p)
        return;
    if (SELECTOROF(p) == SELECTOROF((void FAR *)&svr_inst)) {
        LocalFree((HLOCAL)OFFSETOF(p));
    } else {
        HGLOBAL h = (HGLOBAL)LOWORD(GlobalHandle(SELECTOROF(p)));
        GlobalUnlock(h);
        GlobalFree(h);
    }
}

/* A command's working copy: in the library's local heap (as a plain
   copy would not disturb the global heap, whose layout clients' blocks
   inherit), in a global block when it does not fit there. */
char FARP *tmp_dup(const char FARP *s)
{
    return tmp_dup_n(s, STR_MAX);
}

/* the same for a string in a block of max bytes: one with no NUL in its
   block is refused (a client's unterminated WM_DDE_EXECUTE would be read
   past the block's end) */
char FARP *tmp_dup_n(const char FARP *s, DWORD max)
{
    DWORD n = 0;
    HLOCAL h;
    char FARP *d;
    if (max > STR_MAX)
        max = STR_MAX;
    while (n < max && s[(WORD)n])
        n++;
    if (n >= max)
        return NULL;                    /* no NUL: refused */
    n++;
    h = n < 0x4000 ? LocalAlloc(LMEM_FIXED, (UINT)n) : NULL;
    if (h) {
        d = (char FARP *)MAKELP(SELECTOROF((void FAR *)&svr_inst), (WORD)h);
        str_cpy(d, s);
        return d;
    }
    return str_dup(s);
}

void tmp_free(char FARP *p)
{
    if (!p)
        return;
    if (SELECTOROF(p) == SELECTOROF((void FAR *)&svr_inst))
        LocalFree((HLOCAL)OFFSETOF(p));
    else
        mem_free(p);
}

/* the length, unsigned; STR_MAX when no NUL ends the first 64K - 1 */
WORD str_len(const char FARP *s)
{
    WORD n = 0;
    if (s)
        while (n < STR_MAX && s[n])
            n++;
    return n;
}

void str_cpy(char FARP *d, const char FARP *s)
{
    if (s)
        while (*s)
            *d++ = *s++;
    *d = 0;
}

char FARP *str_dup(const char FARP *s)
{
    DWORD n = (DWORD)str_len(s) + 1;
    char FARP *d = n <= STR_MAX ? mem_alloc(n) : NULL;
    if (d)
        str_cpy(d, s);
    return d;
}

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
}

BOOL str_ieq(const char FARP *a, const char FARP *b)
{
    if (!a)
        a = "";
    if (!b)
        b = "";
    while (*a && upper(*a) == upper(*b)) {
        a++;
        b++;
    }
    return upper(*a) == upper(*b);
}

/* ---- conversations ---- */

CONV FARP *conv_find(CONV FARP *l, HWND client)
{
    for (; l; l = l->next)
        if (l->client == client)
            return l;
    return NULL;
}

CONV FARP *conv_add(CONV FARP **l, HWND client)
{
    CONV FARP *c = conv_find(*l, client), FARP *FARP *pp;
    if (c)
        return c;
    c = mem_alloc(sizeof *c);
    if (!c)
        return NULL;
    c->client = client;
    for (pp = l; *pp; pp = &(*pp)->next)      /* keep the order of arrival */
        ;
    *pp = c;
    return c;
}

/* Windows 3.1's OLESVR keeps each client of a server or document window
   as a property of that window too (observed: named "@" and the client's
   handle as four "hex" digits made as '0' + nibble, so 117Ch is "@117<";
   the value is the handle). w16 does the same: the properties take the
   same room in USER's heap, and programs may look at them. */
void conv_propname(HWND client, char *n)
{
    int i;
    n[0] = '@';
    for (i = 0; i < 4; i++)
        n[1 + i] = (char)('0' + (((WORD)client >> (12 - 4 * i)) & 15));
    n[5] = 0;
}

CONV FARP *conv_link(HWND w, CONV FARP **l, HWND client)
{
    CONV FARP *c = conv_find(*l, client);
    char n[6];
    if (c)
        return c;
    c = conv_add(l, client);
    if (c && w && IsWindow(w)) {
        conv_propname(client, n);
        SetProp(w, n, (HANDLE)client);
    }
    return c;
}

void conv_unlink(HWND w, CONV FARP **l, HWND client)
{
    char n[6];
    if (w && IsWindow(w) && conv_find(*l, client)) {
        conv_propname(client, n);
        RemoveProp(w, n);
    }
    conv_remove(l, client);
}

/* a revoke meets conversations whose client has already sent TERMINATE
   (it is being handled): they get theirs and end at once */
void conv_close_now(HWND w, CONV FARP **l)
{
    CONV FARP *c = *l, FARP *n;
    for (; c; c = n) {
        n = c->next;
        if (c->closing) {
            if (!c->term_posted) {
                c->term_posted = TRUE;
                PostMessage(c->client, WM_DDE_TERMINATE, (WPARAM)w, 0);
            }
            conv_unlink(w, l, c->client);
        }
    }
}

void conv_remove(CONV FARP **l, HWND client)
{
    CONV FARP *FARP *pp;
    for (pp = l; *pp; pp = &(*pp)->next)
        if ((*pp)->client == client) {
            CONV FARP *c = *pp;
            *pp = c->next;
            mem_free(c);
            return;
        }
}

/* ---- DDE data ---- */

extern WORD __cdecl svr_ahincr;

/* copies n bytes between blocks that may be larger than 64K */
void huge_copy(void FAR *dst, const void FAR *src, DWORD n)
{
    BYTE FAR *d = dst;
    const BYTE FAR *s = src;
    while (n) {
        DWORD rd = 0x10000L - OFFSETOF(d), rs = 0x10000L - OFFSETOF(s), k = n;
        if (k > rd)
            k = rd;
        if (k > rs)
            k = rs;
        if (k > 0x8000L)
            k = 0x8000L;
        hmemcpy(d, s, (long)k);
        n -= k;
        /* nothing left: the next segment's selector may not exist (the
           compiler may load the pointer into ES) */
        if (!n)
            break;
        if (k == rd)
            d = (BYTE FAR *)MAKELP(SELECTOROF(d) + svr_ahincr, 0);
        else
            d += (WORD)k;
        if (k == rs)
            s = (const BYTE FAR *)MAKELP(SELECTOROF(s) + svr_ahincr, 0);
        else
            s += (WORD)k;
    }
}

/* formats whose DDE value is a handle rather than the bytes */
BOOL by_handle(WORD cf)
{
    return cf == CF_METAFILEPICT || cf == CF_BITMAP || cf == CF_DIB || cf == CF_PALETTE;
}

/* A WM_DDE_DATA block for the data h the server handed over: flags, cf,
   then the bytes of h (GlobalSize of them, as Windows 3.1's OLESVR: its
   blocks are 4 bytes more than the server's) or, for the picture
   formats, the handle itself. The server's block is freed; when the
   block cannot be made, h is left to the caller (data_free). */
HGLOBAL data_block(WORD flags, WORD cf, HGLOBAL h)
{
    DWORD n = by_handle(cf) ? 2 : (h ? GlobalSize(h) : 0);
    /* zero-filled: Windows 3.1's are (the rounding of the block) */
    HGLOBAL b = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, n + 4);
    BYTE FAR *p = b ? (BYTE FAR *)GlobalLock(b) : NULL;
    if (!p) {
        if (b)
            GlobalFree(b);
        return NULL;
    }
    ((WORD FAR *)p)[0] = flags;
    ((WORD FAR *)p)[1] = cf;
    if (by_handle(cf))
        ((WORD FAR *)p)[2] = (WORD)h;
    else if (h) {
        const BYTE FAR *s = (const BYTE FAR *)GlobalLock(h);
        if (s) {
            huge_copy(p + 4, s, n);
            GlobalUnlock(h);
        }
        GlobalFree(h);
    }
    GlobalUnlock(b);
    return b;
}

/* Frees data of format cf that no client will get: the bytes, or the
   picture a handle format names (a METAFILEPICT's metafile too). */
void data_free(WORD cf, HANDLE h)
{
    if (!h)
        return;
    if (cf == CF_BITMAP || cf == CF_PALETTE) {
        DeleteObject((HGDIOBJ)h);
        return;
    }
    if (cf == CF_METAFILEPICT) {
        METAFILEPICT FAR *m = (METAFILEPICT FAR *)GlobalLock(h);
        if (m) {
            if (m->hMF)
                DeleteMetaFile(m->hMF);
            GlobalUnlock(h);
        }
    }
    GlobalFree(h);
}

/* Frees a WM_DDE_DATA block whose post failed (the data is still ours
   then), with the picture a handle format carries. */
void data_block_free(HGLOBAL b, WORD cf)
{
    if (!b)
        return;
    if (by_handle(cf)) {
        const WORD FAR *p = (const WORD FAR *)GlobalLock(b);
        if (p) {
            data_free(cf, (HANDLE)p[2]);
            GlobalUnlock(b);
        }
    }
    GlobalFree(b);
}

/* The value of a POKE or DATA block as a block of its own, what
   SetData gets: a copy of the bytes after the 4-byte header (GlobalSize
   less 4, as observed), or the handle the block carries. */
HGLOBAL data_value(HGLOBAL block, WORD cf)
{
    const BYTE FAR *p = (const BYTE FAR *)GlobalLock(block);
    DWORD n = GlobalSize(block);
    HGLOBAL h;
    BYTE FAR *d;
    if (!p)
        return NULL;
    if (by_handle(cf)) {
        h = n >= 6 ? (HGLOBAL)((const WORD FAR *)p)[2] : NULL;
        GlobalUnlock(block);
        return h;
    }
    n = n > 4 ? n - 4 : 0;
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, n ? n : 1);
    d = h ? (BYTE FAR *)GlobalLock(h) : NULL;
    if (d) {
        huge_copy(d, p + 4, n);
        GlobalUnlock(h);
    }
    GlobalUnlock(block);
    return h;
}

/* FALSE when it could not be posted: what the client frees on getting
   the ACK (the item atom, the command or data block) is then the
   caller's to free (ack_lost) */
BOOL ack(HWND to, HWND from, WORD status, WORD hi)
{
    return PostMessage(to, WM_DDE_ACK, (WPARAM)from, MAKELPARAM(status, hi));
}

/* After an ACK that never reached the client: the atom and the block it
   would have freed. A block that is no longer one (its owner gone) is
   left alone. */
void ack_lost(ATOM atom, HGLOBAL block)
{
    if (atom)
        GlobalDeleteAtom(atom);
    if (block && GlobalSize(block))
        GlobalFree(block);
}

