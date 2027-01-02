/**
 * @file desc.c
 * @brief The arguments of a call to another task, by a description of them
 *        (ARCHITECTURE.md 16.14, stage 2): LrpcCall at the caller's end,
 *        LrpcDispatch at the object's. OLE2PROX.DLL has a description for
 *        each method of OLE's interfaces.
 *
 * A description is a list of codes: what an argument is, and in the two
 * highest bits which way it goes. Four times the list is gone through: the
 * caller's arguments into the packet, out of it into a frame for the method,
 * the results back into the packet, and out of that to the caller. Each has
 * a fixed place in the packet; texts, buffers and interfaces lie behind.
 */
#include "co.h"

#pragma pack(push, 1)
typedef struct DESC {
    WORD  flags;
    RGUID iid;
    int   method;
    WORD  cbstack, cbfixed, cbmore;
    const BYTE FAR *codes;
} DESC;
#pragma pack(pop)
typedef char desc_is_18[sizeof(DESC) == 18 ? 1 : -1];
#define F_PASCAL        0x01
#define F_VTABLE        0x08
#define F_SEND          0x10
#define F_NOWAIT        0x20

#define IN              0x40
#define OUT             0x80
#define WAY             0xC0
#define NONE            0xFFFFFFFFL     /* where a pointer is, but nothing behind it yet */

/* codes that are not just so many bytes */
#define C_NOTHING       0x01
#define C_INT           0x03
#define C_UINT          0x04
#define C_BOOL          0x09
#define C_TEXT          0x0A
#define C_TEXT2         0x0B
#define C_PTEXT         0x0C
#define C_PTEXT2        0x0D
#define C_BUFFER        0x0E
#define C_WPARAM        0x0F
#define C_POINT         0x16
#define C_SIZE          0x17
#define C_RECT          0x18
#define C_MSG           0x19
#define C_IID           0x1F
#define C_STATREST      0x22
#define C_VERB          0x27
#define C_DEVICE        0x28
#define C_MEDIUM        0x29
#define C_FORMAT        0x2A
#define C_STATDATA      0x2B
#define C_IFACE         0x2C
#define C_FRAMEINFO     0x31
#define C_PALETTE       0x33
#define C_COUNT         0x34
#define C_STRUCT        0x35
#define C_TURN          0x36
#define C_LAST          0x36

#define RPC_E_CLIENT_CANTMARSHAL        0x8001000BL
#define RPC_E_CLIENT_CANTUNMARSHAL      0x8001000CL
#define RPC_E_SERVER_CANTMARSHAL        0x8001000DL
#define RPC_E_SERVER_CANTUNMARSHAL      0x8001000EL
#define RPC_E_INVALID_DATAPACKET        0x80010009L

/* how many bytes each code has, in the packet and in memory; 0: see below */
static const BYTE FAR on_wire[C_LAST + 1] = {
    0, 0, 0, 4, 4, 4, 4, 2, 4, 4, 8, 8, 8, 8, 8, 4,
    4, 2, 2, 2, 2, 0, 8, 8, 16, 26, 8, 8, 16, 4, 16, 16,
    2, 4, 76, 2, 2, 4, 4, 20, 8, 20, 22, 38, 8, 24, 2, 2,
    2, 16, 16, 8, 4, 0, 0
};
static const BYTE FAR in_memory[C_LAST + 1] = {
    0, 0, 0, 2, 2, 4, 4, 2, 4, 2, 4, 4, 4, 4, 4, 2,
    4, 2, 2, 2, 2, 0, 4, 4, 8, 18, 8, 8, 16, 4, 16, 16,
    2, 4, 68, 2, 2, 4, 4, 16, 4, 12, 18, 30, 4, 24, 2, 2,
    2, 10, 16, 4, 0, 0, 0
};
/* those that are made of others */
static const BYTE FAR of_point[] = { C_INT, C_INT, 0 };
static const BYTE FAR of_rect[] = { C_INT, C_INT, C_INT, C_INT, 0 };
static const BYTE FAR of_msg[] = { 0x12, C_UINT, C_WPARAM, 0x10, 0x08, C_INT, C_INT, 0 };
static const BYTE FAR of_verb[] = { 0x05, C_TEXT2, 0x08, 0x08, 0 };
static const BYTE FAR of_format[] = { 0x24, C_DEVICE, 0x25, 0x05, 0x26, 0 };
static const BYTE FAR of_statdata[] = { 0x24, C_DEVICE, 0x25, 0x05, 0x26, 0x08, C_IFACE, 0x0B, 0x08, 0 };
static const BYTE FAR of_frameinfo[] = { C_UINT, C_BOOL, 0x12, 0x30, C_UINT, 0 };

/**
 * @brief The list of codes a structure is made of.
 * @param code the structure's code, C_POINT for example
 * @return the list, ending with 0, or NULL when the code is a simple thing
 */
static const BYTE FAR *parts(WORD code)
{
    switch (code) {
    case C_POINT: case C_SIZE: return of_point;
    case C_RECT: return of_rect;
    case C_MSG: return of_msg;
    case C_VERB: return of_verb;
    case C_FORMAT: return of_format;
    case C_STATDATA: return of_statdata;
    case C_FRAMEINFO: return of_frameinfo;
    }
    return NULL;
}

/** @brief The interface an index behind C_IFACE names; the rest is as all of OLE's. */
static const WORD FAR ifaces[] = { 0, 0, 0x000, 0x00F, 0x00B, 0x10E, 0x10D, 0x112, 0x113, 0x118, 0x119, 0x10F, 0x11A,
    0x11B, 0x11C, 0x00E, 0x105, 0x00D, 0x103, 0x101, 0x104, 0x102, 0x114, 0x115, 0x116, 0x117, 0x00C, 0x100 };

/** @brief One way through a list. */
typedef struct WALK {
    LPSTM s;
    LPPKT p;
    WORD  at;                           /* the next fixed place */
    WORD  out;                          /* where what has no fixed size goes */
    BYTE FAR *arg;                      /* the next argument */
    const BYTE FAR *code;
    RGUID iid;                          /* C_IID's */
    WORD  count;                        /* C_COUNT's */
    HRES  hr;                           /* the method's, on the way back */
} WALK;

#define AT(w, i)        ((w)->p->data + (i))
#define DW(x)           (*(DWORD FAR *)(x))

/**
 * @brief Makes sure that the packet is long enough. What is new in it is 0. The
 * packet may be somewhere else afterwards: w->p is brought up to date.
 * @param w the walk
 * @param upto the bytes the packet's data must have
 * @return TRUE, or FALSE when there is no memory or it would be more than 60 KB
 */
static BOOL reserve(WALK FAR *w, DWORD upto)
{
    DWORD was;
    if (upto > 0xF000L)
        return FALSE;
    was = w->p->len;
    if (upto <= was)
        return TRUE;
    /* (SetSize, which zeroes) */
    if (((HRES (CALLEE *)(LPSTM, DWORD, DWORD))((FARPROC FAR *)w->s->v)[6])(w->s, upto, 0) != S_OK)
        return FALSE;
    w->p = stream_pkt(w->s);
    return TRUE;
}

/**
 * @brief Checks a place and a length that the other task has written into the
 * packet.
 * @param w the walk
 * @param off the place in the packet's data
 * @param n the bytes there
 * @return TRUE when all of them lie in the packet
 */
static BOOL within(WALK FAR *w, DWORD off, DWORD n)
{
    return off <= w->p->len && n <= w->p->len - off;
}

/**
 * @brief The identifier of the interface that the byte behind C_IFACE names.
 * @param w the walk; its iid is meant by index 1, as given by an earlier
 *         argument
 * @param index the byte
 * @param g receives the identifier
 */
static void iid_of(WALK FAR *w, BYTE index, GUID FAR *g)
{
    if (index == 1 && w->iid) {
        *g = *w->iid;
        return;
    }
    mem_zero(g, sizeof *g);
    g->d1 = index < sizeof ifaces / sizeof *ifaces ? ifaces[index] : 0;
    g->d4[0] = 0xC0;
    g->d4[7] = 0x46;
}

/**
 * @brief Sets the position of a stream.
 * @param s the stream
 * @param at the position, from its start
 */
static void stream_to(LPSTM s, DWORD at)
{
    ((HRES (CALLEE *)(LPSTM, DWORD, DWORD, DWORD, DWORD FAR *))((FARPROC FAR *)s->v)[5])(s, at, 0, 0, NULL);
}

/* ---- what lies behind: bytes, texts, interfaces ---- */

/**
 * @brief Copies bytes into the packet behind all fixed places, and writes into
 * the fixed place where they are and how many.
 * @param w the walk; its out goes on
 * @param slot the fixed place, 8 bytes
 * @param from the bytes, or NULL for none: then the place has two zeros
 * @param n how many
 * @return TRUE, or FALSE when they do not fit
 */
static BOOL put_bytes(WALK FAR *w, WORD slot, const void FAR *from, DWORD n)
{
    if (!from) {
        DW(AT(w, slot)) = 0;
        DW(AT(w, slot) + 4) = 0;
        return TRUE;
    }
    if (n > 0xF000L || !reserve(w, w->out + n))
        return FALSE;
    DW(AT(w, slot)) = w->out;
    DW(AT(w, slot) + 4) = n;
    mem_copy(AT(w, w->out), from, (WORD)n);
    w->out += (WORD)n;
    return TRUE;
}

/**
 * @brief Finds the bytes a fixed place tells of.
 * @param w the walk
 * @param slot the fixed place
 * @param n receives how many there are
 * @param ok set to FALSE when they are not in the packet; else left as it is
 * @return the bytes, in the packet, or NULL when there are none
 */
static BYTE FAR *behind(WALK FAR *w, WORD slot, DWORD FAR *n, BOOL FAR *ok)
{
    DWORD off = DW(AT(w, slot));
    *n = DW(AT(w, slot) + 4);
    if (!off || !*n || off == NONE)
        return NULL;
    if (within(w, off, *n))
        return AT(w, (WORD)off);
    *ok = FALSE;
    return NULL;
}

/**
 * @brief Copies the bytes a fixed place tells of into new memory of the running
 * task's.
 * @param w the walk
 * @param slot the fixed place
 * @param text TRUE when they must end with a NUL
 * @param pp receives the copy, which the caller frees, or NULL when there are
 *         no bytes
 * @return TRUE, or FALSE when the packet is wrong or there is no memory
 */
static BOOL copy_of(WALK FAR *w, WORD slot, BOOL text, void FAR * FAR *pp)
{
    DWORD n;
    BOOL ok = TRUE;
    BYTE FAR *b = behind(w, slot, &n, &ok);
    *pp = NULL;
    if (!b)
        return ok;
    if (text && b[(WORD)n - 1])
        return FALSE;
    *pp = COMEMALLOC(n, CTX_TASK, NULL);
    if (!*pp)
        return FALSE;
    mem_copy(*pp, b, (WORD)n);
    return TRUE;
}

/**
 * @brief Marshals an interface into the packet behind all fixed places.
 * @param w the walk; its out goes on
 * @param slot the fixed place that tells where
 * @param iid the interface's identifier
 * @param u the interface, or NULL
 * @return TRUE, or FALSE when it cannot be marshalled
 */
static BOOL put_iface(WALK FAR *w, WORD slot, RGUID iid, LPUNK u)
{
    WORD from = w->out;
    DWORD now[2];
    DW(AT(w, slot)) = NONE;
    DW(AT(w, slot) + 4) = 0;
    if (!u)
        return TRUE;
    if (!reserve(w, from + 24))
        return FALSE;
    stream_to(w->s, from);
    if (COMARSHALINTERFACE(w->s, iid, u, 0, NULL, 0) != S_OK)
        return FALSE;
    w->p = stream_pkt(w->s);
    ((HRES (CALLEE *)(LPSTM, DWORD, DWORD, DWORD, DWORD FAR *))((FARPROC FAR *)w->s->v)[5])(w->s, 0, 0, 1, now);
    DW(AT(w, slot)) = from;
    DW(AT(w, slot) + 4) = now[0] - from;
    w->out = (WORD)now[0];
    return TRUE;
}

/**
 * @brief Gets an interface out of the packet.
 * @param w the walk
 * @param slot the fixed place that tells where it is
 * @param iid the interface's identifier
 * @param pp receives the interface, counted for the caller, or NULL when there
 *         is none
 * @return TRUE, or FALSE when the packet is wrong or it cannot be unmarshalled
 */
static BOOL get_iface(WALK FAR *w, WORD slot, RGUID iid, void FAR * FAR *pp)
{
    DWORD off = DW(AT(w, slot)), n = DW(AT(w, slot) + 4);
    *pp = NULL;
    if (!n || off == NONE)
        return TRUE;
    if (!within(w, off, n))
        return FALSE;
    stream_to(w->s, off);
    return COUNMARSHALINTERFACE(w->s, iid, pp) == S_OK;
}

/**
 * @brief Makes a global block one that several tasks can use, so that it does
 * not go with the task that made it.
 * @param h the block's handle, may be 0
 */
static void share(HGLOBAL h)
{
    if (h)
        GlobalReAlloc(h, 0, GMEM_MODIFY | GMEM_DDESHARE);
}

/* ---- one thing from memory into the packet, and back ---- */

static BOOL put_parts(WALK FAR *w, WORD at, const BYTE FAR *c, const BYTE FAR *m, BOOL done);
static BOOL get_parts(WALK FAR *w, WORD at, const BYTE FAR *c, BYTE FAR *m, BOOL own);

/**
 * @brief Puts a STGMEDIUM into the packet. What it holds goes by its first
 * word: a handle, a file's name, a stream or a storage; then the interface that
 * is to release it.
 * @param w the walk
 * @param at its fixed place in the packet
 * @param m the STGMEDIUM
 * @param done TRUE when it came from the method: its name and interfaces are
 *         given up then
 * @return TRUE, or FALSE for a kind that is not known or when something does
 *         not fit
 */
static BOOL put_medium(WALK FAR *w, WORD at, const BYTE FAR *m, BOOL done)
{
    DWORD kind = DW(m), held = DW(m + 4);
    GUID g;
    BOOL ok = TRUE;
    DW(AT(w, at)) = kind;
    DW(AT(w, at) + 4) = 0;
    DW(AT(w, at) + 8) = 0;
    switch ((WORD)kind) {
    case 0:
        break;
    case 1: case 16: case 32:           /* memory, a GDI object, a metafile picture */
        if (kind == 32 && LOWORD(held)) {       /* (the picture's metafile as well) */
            METAFILEPICT FAR *pict = (METAFILEPICT FAR *)GlobalLock((HGLOBAL)LOWORD(held));
            if (pict) {
                share(pict->hMF);
                GlobalUnlock((HGLOBAL)LOWORD(held));
            }
        }
        if (kind != 16)
            share((HGLOBAL)LOWORD(held));
        DW(AT(w, at) + 4) = LOWORD(held);
        break;
    case 2:                             /* a file's name */
        ok = put_bytes(w, at + 4, (void FAR *)held, held ? lstrlen((LPSTR)held) + 1 : 0);
        if (done && held)
            COMEMFREE((void FAR *)held, CTX_TASK);
        break;
    case 4: case 8:                     /* a stream, a storage */
        iid_of(w, kind == 4 ? 0x1A : 0x04, &g);
        ok = put_iface(w, at + 4, &g, (LPUNK)held);
        if (done && held)
            RELEASE((LPUNK)held);
        break;
    default:
        return FALSE;
    }
    iid_of(w, 2, &g);
    ok = ok && put_iface(w, at + 12, &g, *(LPUNK FAR *)(m + 8));
    if (done && *(LPUNK FAR *)(m + 8))
        RELEASE(*(LPUNK FAR *)(m + 8));
    return ok;
}

/**
 * @brief Gets a STGMEDIUM out of the packet.
 * @param w the walk
 * @param at its fixed place in the packet
 * @param m receives the STGMEDIUM
 * @param own TRUE to copy a file's name for the caller; FALSE to leave it in
 *         the packet, for the method
 * @return TRUE, or FALSE when the packet is wrong
 */
static BOOL get_medium(WALK FAR *w, WORD at, BYTE FAR *m, BOOL own)
{
    DWORD kind = DW(AT(w, at)), n;
    GUID g;
    BOOL ok = TRUE;
    DW(m) = kind;
    DW(m + 4) = DW(m + 8) = 0;
    switch ((WORD)kind) {
    case 0:
        break;
    case 1: case 16: case 32:
        DW(m + 4) = LOWORD(DW(AT(w, at) + 4));
        break;
    case 2:
        if (own)
            ok = copy_of(w, at + 4, TRUE, (void FAR * FAR *)(m + 4));
        else
            DW(m + 4) = (DWORD)behind(w, at + 4, &n, &ok);
        break;
    case 4: case 8:
        iid_of(w, kind == 4 ? 0x1A : 0x04, &g);
        ok = get_iface(w, at + 4, &g, (void FAR * FAR *)(m + 4));
        break;
    default:
        return FALSE;
    }
    iid_of(w, 2, &g);
    return ok && get_iface(w, at + 12, &g, (void FAR * FAR *)(m + 8));
}

/**
 * @brief Puts one thing into the packet, by its code.
 * @param w the walk
 * @param at its fixed place in the packet
 * @param code what it is
 * @param index the byte behind C_IFACE, which interface
 * @param m the thing in memory
 * @param done TRUE when it came from the method: texts and interfaces in it are
 *         given up then
 * @return TRUE, or FALSE when it cannot be done
 */
static BOOL put(WALK FAR *w, WORD at, WORD code, BYTE index, const BYTE FAR *m, BOOL done)
{
    const BYTE FAR *c = parts(code);
    void FAR *q;
    GUID g;
    BOOL ok;
    if (c)
        return put_parts(w, at, c, m, done);
    switch (code) {
    case C_INT: case C_BOOL:
        DW(AT(w, at)) = (DWORD)(long)*(int FAR *)m;
        return TRUE;
    case C_UINT: case C_WPARAM:
        DW(AT(w, at)) = *(WORD FAR *)m;
        return TRUE;
    case C_TEXT: case C_TEXT2:
        q = *(void FAR * FAR *)m;
        ok = put_bytes(w, at, q, q ? lstrlen(q) + 1 : 0);
        if (done && q)
            COMEMFREE(q, CTX_TASK);
        return ok;
    case C_DEVICE: case C_PALETTE:
        q = *(void FAR * FAR *)m;
        if (q && code == C_DEVICE && !DW(q))
            return FALSE;
        ok = put_bytes(w, at, q, !q ? 0 : code == C_DEVICE ? DW(q) : (((WORD FAR *)q)[1] + 1L) * 4);
        if (done && q)
            COMEMFREE(q, CTX_TASK);
        return ok;
    case C_IFACE:
        iid_of(w, index, &g);
        ok = put_iface(w, at, &g, *(LPUNK FAR *)m);
        if (done && *(LPUNK FAR *)m)
            RELEASE(*(LPUNK FAR *)m);
        return ok;
    case C_MEDIUM:
        return put_medium(w, at, m, done);
    }
    if (code > C_LAST || !in_memory[code])
        return FALSE;
    mem_copy(AT(w, at), m, in_memory[code]);
    return TRUE;
}

/**
 * @brief Gets one thing out of the packet, by its code.
 * @param w the walk
 * @param at its fixed place in the packet
 * @param code what it is
 * @param index the byte behind C_IFACE, which interface
 * @param m receives the thing
 * @param own TRUE to copy texts into new memory, for the caller; FALSE to leave
 *         them in the packet, for the method
 * @return TRUE, or FALSE when the packet is wrong
 */
static BOOL get(WALK FAR *w, WORD at, WORD code, BYTE index, BYTE FAR *m, BOOL own)
{
    const BYTE FAR *c = parts(code);
    BYTE FAR *b;
    GUID g;
    DWORD n;
    BOOL ok = TRUE;
    if (c)
        return get_parts(w, at, c, m, own);
    switch (code) {
    case C_INT: case C_BOOL: case C_UINT: case C_WPARAM:
        *(WORD FAR *)m = *(WORD FAR *)AT(w, at);
        return TRUE;
    case C_TEXT: case C_TEXT2: case C_DEVICE: case C_PALETTE:
        if (own)
            return copy_of(w, at, code <= C_TEXT2, (void FAR * FAR *)m);
        b = behind(w, at, &n, &ok);
        if (b && code <= C_TEXT2 && b[(WORD)n - 1])
            return FALSE;
        *(BYTE FAR * FAR *)m = b;
        return ok;
    case C_IFACE:
        iid_of(w, index, &g);
        return get_iface(w, at, &g, (void FAR * FAR *)m);
    case C_MEDIUM:
        return get_medium(w, at, m, own);
    }
    if (code > C_LAST || !in_memory[code])
        return FALSE;
    mem_copy(m, AT(w, at), in_memory[code]);
    return TRUE;
}

/**
 * @brief Reads the next code of a structure's list.
 * @param c the place in the list, which goes on
 * @param index receives the byte behind C_IFACE, else 0
 * @return the code without its direction, or 0 at the end
 */
static WORD next_part(const BYTE FAR * FAR *c, BYTE FAR *index)
{
    WORD code;
    while (**c == C_TURN)
        ++*c;
    code = **c & ~WAY;
    if (!**c)
        return 0;
    ++*c;
    *index = code == C_IFACE ? *(*c)++ : 0;
    return code;
}

/**
 * @brief Adds up how large a structure is.
 * @param c its list of codes
 * @param wire receives its bytes in the packet
 * @param mem receives its bytes in memory
 */
static void sizes(const BYTE FAR *c, WORD FAR *wire, WORD FAR *mem)
{
    WORD code;
    BYTE index;
    *wire = *mem = 0;
    while ((code = next_part(&c, &index)) != 0 && code <= C_LAST) {
        *wire += on_wire[code];
        *mem += in_memory[code];
    }
}

/**
 * @brief Puts a structure into the packet, part by part.
 * @param w the walk
 * @param at its fixed place in the packet
 * @param c its list of codes
 * @param m the structure in memory
 * @param done TRUE when it came from the method: what it owns is given up then
 * @return TRUE, or FALSE when a part cannot be done; the others are gone
 *         through all the same
 */
static BOOL put_parts(WALK FAR *w, WORD at, const BYTE FAR *c, const BYTE FAR *m, BOOL done)
{
    WORD code;
    BYTE index;
    BOOL ok = TRUE;
    while ((code = next_part(&c, &index)) != 0) {
        if (code > C_LAST)
            return FALSE;
        ok &= put(w, at, code, index, m, done);
        at += on_wire[code];
        m += in_memory[code];
    }
    return ok;
}

/**
 * @brief Gets a structure out of the packet, part by part.
 * @param w the walk
 * @param at its fixed place in the packet
 * @param c its list of codes
 * @param m receives the structure
 * @param own TRUE to copy texts for the caller
 * @return TRUE, or FALSE at the first part that is wrong
 */
static BOOL get_parts(WALK FAR *w, WORD at, const BYTE FAR *c, BYTE FAR *m, BOOL own)
{
    WORD code;
    BYTE index;
    while ((code = next_part(&c, &index)) != 0) {
        if (code > C_LAST || !get(w, at, code, index, m, own))
            return FALSE;
        at += on_wire[code];
        m += in_memory[code];
    }
    return TRUE;
}

/**
 * @brief Releases the interfaces in a structure that was lent to the method.
 * @param code what the structure is; only STGMEDIUM and STATDATA have any
 * @param m the structure
 */
static void give_back(WORD code, const BYTE FAR *m)
{
    LPUNK u;
    if (code == C_MEDIUM) {
        u = *(LPUNK FAR *)(m + 4);
        if ((DW(m) == 4 || DW(m) == 8) && u)
            RELEASE(u);
        u = *(LPUNK FAR *)(m + 8);
        if (u)
            RELEASE(u);
    } else if (code == C_STATDATA) {
        u = *(LPUNK FAR *)(m + 22);
        if (u)
            RELEASE(u);
    }
}

/* ---- the four ways ---- */

#define CALLER_IN       0
#define SERVER_IN       1
#define SERVER_OUT      2
#define CALLER_OUT      3

/**
 * @brief Must the thing an argument points to be built in memory for the
 * method, or can the method use it where it lies in the packet?
 * @param code what it is
 * @return TRUE when it must be built, as it has parts of other sizes in the
 *         packet
 */
static BOOL made_anew(WORD code)
{
    return parts(code) || code == C_MEDIUM;
}

/**
 * @brief Does one of the four ways for an argument that points to one thing. In
 * the packet, 4 bytes say whether the pointer is one; then follows what it
 * points to.
 * @param w the walk; its arg is the argument, and its at goes on
 * @param how which way: CALLER_IN, SERVER_IN, SERVER_OUT or CALLER_OUT
 * @param code what it points to
 * @param way which direction that goes, IN, OUT or both
 * @return TRUE, or FALSE when it cannot be done
 */
static BOOL pointer(WALK FAR *w, int how, WORD code, WORD way)
{
    BYTE FAR *m = *(BYTE FAR * FAR *)w->arg;
    WORD at = w->at + 4, n = on_wire[code];
    BOOL ok = TRUE;
    if (how == CALLER_IN) {
        DW(AT(w, w->at)) = m ? NONE : 0;
        w->at += 4;
        if (!m)
            return TRUE;
        if (way & IN)
            ok = put(w, at, code, 0, m, FALSE);
        w->at += n;
        return ok;
    }
    if (!DW(AT(w, w->at))) {
        if (how == SERVER_IN)
            *(void FAR * FAR *)w->arg = NULL;
        w->at += 4;
        return TRUE;
    }
    w->at += 4 + n;
    switch (how) {
    case SERVER_IN:
        if (!made_anew(code)) {         /* (it is used where it lies) */
            *(BYTE FAR * FAR *)w->arg = AT(w, at);
            return TRUE;
        }
        m = COMEMALLOC(in_memory[code], CTX_TASK, NULL);
        *(BYTE FAR * FAR *)w->arg = m;
        if (!m)
            return FALSE;
        mem_zero(m, in_memory[code]);
        return !(way & IN) || get(w, at, code, 0, m, FALSE);
    case SERVER_OUT:
        if (made_anew(code)) {
            if (way & OUT)
                ok = put(w, at, code, 0, m, way == OUT);
            else
                give_back(code, m);
            COMEMFREE(m, CTX_TASK);
        } else if ((way & OUT) && (code == C_INT || code == C_BOOL))
            DW(AT(w, at)) = (DWORD)(long)*(int FAR *)AT(w, at);
        return ok;
    case CALLER_OUT:
        return !(way & OUT) || get(w, at, code, 0, m, TRUE);
    }
    return FALSE;
}

/**
 * @brief Does one of the four ways for an argument that points to several
 * structures (C_STRUCT); w->count says how many.
 * @param w the walk; its arg is the argument, and its at goes on
 * @param how which way: CALLER_IN, SERVER_IN, SERVER_OUT or CALLER_OUT
 * @param sub the structures' description: its codes begin at the third byte
 * @return TRUE, or FALSE when it cannot be done
 */
static BOOL structs(WALK FAR *w, int how, const BYTE FAR *sub)
{
    BYTE FAR *m = *(BYTE FAR * FAR *)w->arg;
    WORD at = w->at + 8, wire, mem, n = w->count, i;
    DWORD all;
    BOOL ok = TRUE;
    w->count = 1;
    sizes(sub + 2, &wire, &mem);
    if (how == CALLER_IN) {
        all = m ? (DWORD)wire * n : 0;
        if (all > 0xE000L || !reserve(w, at + all))
            return FALSE;
        DW(AT(w, w->at)) = m ? NONE : 0;
        DW(AT(w, w->at) + 4) = all;
        w->at += 8 + (WORD)all;
        if (w->out < w->at)             /* (so many that they reach behind the fixed part) */
            w->out = w->at;
        return TRUE;
    }
    all = DW(AT(w, w->at) + 4);
    if (!within(w, at, all) || wire && all % wire)
        return FALSE;
    w->at += 8 + (WORD)all;
    if (!DW(AT(w, at - 8)))
        m = NULL;
    i = wire ? (WORD)(all / wire) : 0;  /* there is room for */
    if (n > i)
        n = i;
    switch (how) {
    case SERVER_IN:
        *(BYTE FAR * FAR *)w->arg = NULL;
        if (!m && !DW(AT(w, at - 8)))
            return TRUE;
        m = COMEMALLOC((DWORD)mem * i + 2, CTX_TASK, NULL);
        *(BYTE FAR * FAR *)w->arg = m;
        if (!m)
            return FALSE;
        mem_zero(m, mem * i);
        return TRUE;
    case SERVER_OUT:
        if (!m)
            return TRUE;
        for (i = 0; i < n; i++)
            ok &= put_parts(w, at + i * wire, sub + 2, m + i * mem, TRUE);
        COMEMFREE(m, CTX_TASK);
        return ok;
    case CALLER_OUT:
        if (!m)
            return TRUE;
        for (i = 0; i < n && ok; i++)
            ok = get_parts(w, at + i * wire, sub + 2, m + i * mem, TRUE);
        return ok;
    }
    return FALSE;
}

/**
 * @brief Goes through a method's list of arguments in one of the four ways. On
 * the way back from the method all arguments are gone through also after an
 * error, as what the method was given must be given up.
 * @param w the walk, with the list, the arguments and the packet
 * @param how which way: CALLER_IN the caller's arguments into the packet,
 *         SERVER_IN out of it for the method, SERVER_OUT the method's results
 *         into it, CALLER_OUT out of it to the caller
 * @return TRUE, or FALSE when something could not be done
 */
static BOOL walk(WALK FAR *w, int how)
{
    WORD code, way, n;
    BYTE FAR *arg;
    BYTE FAR *b;
    void FAR *q;
    const BYTE FAR *sub;
    DWORD len;
    BOOL ok = TRUE, fine;
    BYTE index;
    GUID g;
    w->at = 4;
    w->count = 1;
    w->iid = NULL;
    for (;;) {
        way = *w->code & WAY;
        code = *w->code & ~WAY;
        if (!*w->code)
            return ok;
        w->code++;
        if (code > C_LAST || code == 2 || code == 0x15)
            return FALSE;
        if (code == C_NOTHING)
            continue;
        if (w->at > 0xE000 || !within(w, w->at, 8) && !reserve(w, w->at + 128L))
            return FALSE;
        if (!within(w, w->at, on_wire[code] + 8L) && !reserve(w, w->at + on_wire[code] + 8L))
            return FALSE;
        arg = w->arg;
        fine = TRUE;
        switch (code) {
        case C_TEXT: case C_TEXT2:
        case C_DEVICE: case C_PALETTE:
            if (how == CALLER_IN)
                fine = put(w, w->at, code, 0, arg, FALSE);
            else if (how == SERVER_IN)
                fine = get(w, w->at, code, 0, arg, FALSE);
            else if (how == SERVER_OUT && code <= C_TEXT2 && DW(AT(w, w->at) + 4)) {
                /* (3.1's leaves room for a text in the answer too) */
                len = DW(AT(w, w->at) + 4);
                fine = reserve(w, w->out + len);
                if (fine) {
                    DW(AT(w, w->at)) = w->out;
                    w->out += (WORD)len;
                }
            }
            w->at += 8;
            w->arg += 4;
            break;
        case C_PTEXT: case C_PTEXT2:
            q = *(void FAR * FAR *)arg;
            b = AT(w, w->at);
            if (how == CALLER_IN) {
                DW(b) = q ? NONE : 0;
                DW(b + 4) = 0;
            } else if (how == SERVER_IN) {
                *(BYTE FAR * FAR *)arg = DW(b) ? b : NULL;
                DW(b) = 0;
            } else if (how == SERVER_OUT) {
                if (q) {
                    q = *(void FAR * FAR *)b;
                    DW(b) = DW(b + 4) = 0;
                    fine = put_bytes(w, w->at, q, q ? lstrlen(q) + 1 : 0);
                    if (q)
                        COMEMFREE(q, CTX_TASK);
                }
            } else if (q)
                fine = copy_of(w, w->at, TRUE, q);
            w->at += 8;
            w->arg += 4;
            break;
        case C_BUFFER:
            q = *(void FAR * FAR *)arg;
            len = DW(arg + 4);          /* (the next argument) */
            if (how == CALLER_IN) {
                if (!q)
                    len = 0;
                if (len > 0xE000L || !reserve(w, w->out + len))
                    return FALSE;
                DW(AT(w, w->at)) = len ? w->out : 0;
                DW(AT(w, w->at) + 4) = len;
                if ((way & IN) && len)
                    mem_copy(AT(w, w->out), q, (WORD)len);
                w->out += (WORD)len;
            } else if (how == SERVER_IN)
                *(BYTE FAR * FAR *)arg = behind(w, w->at, &len, &fine);
            else if (how == CALLER_OUT && (way & OUT) && q) {
                b = behind(w, w->at, &len, &fine);
                if (b)
                    mem_copy(q, b, (WORD)len);
            }
            w->at += 8;
            w->arg += 4;
            break;
        case C_IFACE:
            index = *w->code++;
            iid_of(w, index, &g);
            b = AT(w, w->at);
            q = *(void FAR * FAR *)arg;
            if (way & OUT) {
                if (how == CALLER_IN) {
                    DW(b) = q ? NONE : 0;
                    DW(b + 4) = 0;
                } else if (how == SERVER_IN) {
                    *(BYTE FAR * FAR *)arg = DW(b) ? b : NULL;
                    DW(b) = 0;
                } else if (how == SERVER_OUT) {
                    if (q) {
                        q = *(void FAR * FAR *)b;
                        if (!SUCCEEDED(w->hr))
                            q = NULL;   /* (it may be anything) */
                        fine = put_iface(w, w->at, &g, q);
                        if (q)
                            RELEASE((LPUNK)q);
                    }
                } else if (q)
                    fine = get_iface(w, w->at, &g, q);
            } else if (how == CALLER_IN)
                fine = put_iface(w, w->at, &g, q);
            else if (how == SERVER_IN)
                fine = get_iface(w, w->at, &g, (void FAR * FAR *)arg);
            else if (how == SERVER_OUT && q)
                RELEASE((LPUNK)q);
            w->at += 8;
            w->arg += 4;
            break;
        case C_COUNT:                   /* of the structs that follow: the argument before them */
            if (how == CALLER_IN)
                DW(AT(w, w->at)) = DW(arg - 4);
            else if (how == SERVER_OUT) {
                q = *(void FAR * FAR *)(arg + 4);
                len = !SUCCEEDED(w->hr) ? 0 : q ? DW(q) : w->hr == S_OK ? DW(arg - 4) : 0;
                DW(AT(w, w->at)) = len > DW(arg - 4) ? DW(arg - 4) : len;
            }
            if (DW(AT(w, w->at)) > 0x4000L)
                return FALSE;
            w->count = (WORD)DW(AT(w, w->at));
            w->at += 4;
            break;
        case C_STRUCT:
            sub = *(const BYTE FAR * FAR *)w->code;
            w->code += 4;
            if (!structs(w, how, sub))
                fine = FALSE;
            w->arg += 4;
            break;
        default:
            if (way) {
                fine = pointer(w, how, code, way);
                if (code == C_IID)
                    w->iid = *(RGUID FAR *)arg;
                w->arg += 4;
            } else {
                n = in_memory[code];
                if (how == CALLER_IN)
                    fine = put(w, w->at, code, 0, arg, FALSE);
                else if (how == SERVER_IN)
                    fine = get(w, w->at, code, 0, arg, FALSE);
                w->at += on_wire[code];
                w->arg += n;
            }
        }
        /* on the way back everything is gone through all the same: what the
         * method was given must be given up */
        if (!fine) {
            if (how != SERVER_OUT)
                return FALSE;
            ok = FALSE;
        }
    }
}

/**
 * @brief Is a method's description one that can be carried out?
 * @param d the description
 * @return TRUE when it has a list, is a method's, and its sizes are in bounds
 */
static BOOL good(const DESC FAR *d)
{
    return d->codes && !(d->flags & F_PASCAL) && (d->flags & F_VTABLE) && d->cbstack <= 128 && d->cbfixed >= 8;
}

/**
 * @brief COMPOBJ.88, LrpcCall: calls a method of an object in another task.
 * Proxies end here: the arguments go into a packet, the call is made, and the
 * results come back out of it.
 * @param c the channel to the object
 * @param d the method's description
 * @param args the arguments on the caller's stack, behind "this"
 * @return the method's own result, or an RPC_E_ error when the call did not
 *         come about
 */
HRES API LRPCCALL(LPCHAN c, const DESC FAR *d, void FAR *args)
{
    WALK w;
    HRES r, h;
    if (!c)
        return RPC_E_CONNECTION_TERMINATED;
    if (c->cut)
        return RPC_E_CONNECTION_TERMINATED;
    r = c->v->ServerAlive(c);
    if (r != S_OK)
        return r;
    if (!good(d))
        return RPC_E_CLIENT_CANTMARSHAL;
    r = c->v->GetStream(c, d->iid, d->method, (d->flags & F_SEND) && !(d->flags & F_NOWAIT), (d->flags & F_NOWAIT) != 0,
                        (DWORD)d->cbfixed + d->cbmore, &w.s);
    if (r != S_OK)
        return r;
    w.p = stream_pkt(w.s);
    w.hr = S_OK;
    w.out = d->cbfixed;
    w.arg = args;
    w.code = d->codes;
    if (!reserve(&w, (DWORD)d->cbfixed + d->cbmore) || !walk(&w, CALLER_IN)) {
        w.s->v->Release(w.s);
        return RPC_E_CLIENT_CANTMARSHAL;
    }
    r = c->v->Call(c, w.s);
    if (r == S_OK && !(d->flags & F_NOWAIT)) {
        w.p = stream_pkt(w.s);
        h = DW(w.p->data);
        w.hr = h;
        w.arg = args;
        w.code = d->codes;
        r = walk(&w, CALLER_OUT) ? h : RPC_E_CLIENT_CANTUNMARSHAL;
    }
    w.s->v->Release(w.s);
    return r;
}

/**
 * @brief COMPOBJ.89, LrpcDispatch: calls the method a packet has come for.
 * Stubs end here.
 * @param s the packet, as a stream; the results are in it afterwards
 * @param d the method's description
 * @param obj the object, by the interface the method is of
 * @return S_OK when the method was called, whatever it returned: that is in the
 *         packet; else RPC_E_SERVER_CANTUNMARSHAL or RPC_E_SERVER_CANTMARSHAL
 */
HRES API LRPCDISPATCH(LPSTM s, const DESC FAR *d, LPUNK obj)
{
    BYTE frame[132];
    WALK w;
    BOOL ok;
    if (!good(d))
        return RPC_E_SERVER_CANTUNMARSHAL;
    w.s = s;
    w.p = stream_pkt(s);
    w.hr = S_OK;
    if (w.p->len < d->cbfixed)
        return RPC_E_SERVER_CANTUNMARSHAL;
    mem_zero(frame, sizeof frame);
    w.out = d->cbfixed;
    w.arg = frame;
    w.code = d->codes;
    if (!walk(&w, SERVER_IN))
        return RPC_E_SERVER_CANTUNMARSHAL;
    w.hr = call_method(((FARPROC FAR *)obj->v)[d->method], obj, frame, d->cbstack);
    w.p = stream_pkt(s);
    w.out = (WORD)w.p->len;
    w.arg = frame;
    w.code = d->codes;
    ok = walk(&w, SERVER_OUT);
    w.p = stream_pkt(s);
    DW(w.p->data) = d->flags & F_NOWAIT ? S_OK : w.hr & SCODE_BITS;
    return ok ? S_OK : RPC_E_SERVER_CANTMARSHAL;
}
