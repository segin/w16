/**
 * @file coll.c
 * @brief The two C++ classes COMPOBJ exports and OLE2.DLL holds by value: an
 *        array of elements of any size, and a map from keys to values.
 *
 * Every method is FAR PASCAL with the object as its last argument (co.h: ARR,
 * MAP; compobj.lnk has the C++ names).
 */
#include "co.h"

/* ---- the array ---- */

/** @brief The constructor. */
LPARR API ARR_MAKE(DWORD ctx, WORD cb, LPARR t)
{
    mem_zero(t, sizeof *t);
    t->cb = cb;
    t->ctx = ctx == CTX_SAME ? COMEMCTXOF(t) : ctx;
    return t;
}

void API ARR_END(LPARR t)
{
    COMEMFREE(t->data, t->ctx);
    t->data = NULL;
}

void API ARR_ASSERT(LPARR t)
{
    (void)t;
}

int API ARR_SIZE(LPARR t)
{
    return t->n;
}

static BYTE FAR *at(LPARR t, int i)
{
    return t->data + (WORD)i * t->cb;
}

/** @brief Gives the array room for max elements. @return FALSE: no memory, all
 *         as it was */
static BOOL arr_room(LPARR t, int max)
{
    DWORD cb = (DWORD)(WORD)max * t->cb;
    BYTE FAR *p;
    WORD keep;
    if (max == t->max)
        return TRUE;
    if (cb > 0xFFFFL)
        return FALSE;
    p = COMEMALLOC(cb, t->ctx, NULL);
    if (!p)
        return FALSE;
    mem_zero(p, (WORD)cb);
    keep = (WORD)min(t->n, max) * t->cb;
    if (keep)
        mem_copy(p, t->data, keep);
    COMEMFREE(t->data, t->ctx);
    t->data = p;
    t->max = max;
    return TRUE;
}

/** @brief SetSize. @param grow how many elements to grow by from now on, -1 as
 *         before */
BOOL API ARR_SETSIZE(int n, int grow, LPARR t)
{
    if (grow != -1)
        t->grow = grow;
    if (!n) {
        COMEMFREE(t->data, t->ctx);
        t->data = NULL;
        t->n = t->max = 0;
        return TRUE;
    }
    /* (the first time exactly what is asked: 3.1) */
    if (n > t->max && !arr_room(t, t->data ? max(t->max + t->grow, n) : n))
        return FALSE;
    if (n > t->n)
        mem_zero(at(t, t->n), (WORD)(n - t->n) * t->cb);
    t->n = n;
    return TRUE;
}

void API ARR_FREEEXTRA(LPARR t)
{
    if (t->n != t->max && t->n)
        arr_room(t, t->n);
}

void FAR *API ARR_GETAT(int i, LPARR t)
{
    return at(t, i);
}

void API ARR_SETAT(int i, const void FAR *v, LPARR t)
{
    mem_copy(at(t, i), v, t->cb);
}

BOOL API ARR_SETATGROW(int i, const void FAR *v, LPARR t)
{
    if (i >= t->n && !ARR_SETSIZE(i + 1, -1, t))
        return FALSE;
    ARR_SETAT(i, v, t);
    return TRUE;
}

BOOL API ARR_INSERTAT(int i, const void FAR *v, int count, LPARR t)
{
    int was = t->n, k;
    if (!ARR_SETSIZE(i >= was ? i + count : was + count, -1, t))
        return FALSE;
    for (k = was - 1; k >= i; k--)
        mem_copy(at(t, k + count), at(t, k), t->cb);
    while (count--)
        ARR_SETAT(i++, v, t);
    return TRUE;
}

void API ARR_REMOVEAT(int i, int count, LPARR t)
{
    int left = t->n - (i + count);
    if (left > 0)
        mem_copy(at(t, i), at(t, i + count), (WORD)left * t->cb);
    t->n -= count;
}

/** @brief The first element with these bytes at an offset in it. */
int API ARR_INDEXOF(const void FAR *v, WORD cb, WORD offset, LPARR t)
{
    int i;
    for (i = 0; i < t->n; i++)
        if (!mem_cmp(at(t, i) + offset, v, cb))
            return i;
    return -1;
}

/* ---- the map ---- */

#define KEY(n)  ((KEYREF FAR *)(n)->key)

/** @brief COMPOBJ.148. */
WORD API MKVDEFAULTHASHKEY(const void FAR *key, WORD cb)
{
    const BYTE FAR *p = key;
    WORD h = 0;
    while (cb--)
        h = h * 257 + *p++;
    return h;
}

/** @brief The constructor. @param cbkey 0 for keys of any length @param block
 *         how many entries to make room for at a time */
LPMAP API MAP_MAKE(DWORD ctx, WORD cbval, WORD cbkey, int block, HASHFN hash, WORD buckets, LPMAP t)
{
    mem_zero(t, sizeof *t);
    t->cbval = cbval;
    t->cbkey = cbkey;
    t->cbin = cbkey ? cbkey : sizeof(KEYREF);
    t->buckets = buckets;
    t->hash = hash;
    t->block = block;
    t->ctx = ctx == CTX_SAME ? COMEMCTXOF(t) : ctx;
    return t;
}

void API MAP_ASSERT(LPMAP t)
{
    (void)t;
}

BOOL API MAP_INITTABLE(LPMAP t)
{
    WORD cb = t->buckets * sizeof(NODE FAR *);
    if (t->table)
        return TRUE;
    t->table = COMEMALLOC(cb, t->ctx, NULL);
    if (!t->table)
        return FALSE;
    mem_zero(t->table, cb);
    return TRUE;
}

WORD API MAP_SIZENODE(LPMAP t)
{
    return sizeof(NODE) - 1 + t->cbin + t->cbval;
}

void API MAP_FREEKEY(NODE FAR *n, LPMAP t)
{
    if (!t->cbkey)
        COMEMFREE(KEY(n)->p, t->ctx);
}

BOOL API MAP_SETKEY(NODE FAR *n, const void FAR *key, WORD cbkey, LPMAP t)
{
    if (t->cbkey) {
        mem_copy(n->key, key, t->cbkey);
        return TRUE;
    }
    KEY(n)->p = COMEMALLOC(cbkey, t->ctx, NULL);
    KEY(n)->cb = cbkey;
    if (!KEY(n)->p)
        return FALSE;
    mem_copy(KEY(n)->p, key, cbkey);
    return TRUE;
}

void API MAP_KEYPTR(NODE FAR *n, void FAR * FAR *pp, WORD FAR *cb, LPMAP t)
{
    *pp = t->cbkey ? n->key : KEY(n)->p;
    *cb = t->cbkey ? t->cbkey : KEY(n)->cb;
}

void API MAP_VALUEPTR(NODE FAR *n, void FAR * FAR *pp, LPMAP t)
{
    *pp = n->key + t->cbin;
}

void API MAP_GETVALUE(NODE FAR *n, void FAR *val, LPMAP t)
{
    mem_copy(val, n->key + t->cbin, t->cbval);
}

void API MAP_SETVALUE(NODE FAR *n, const void FAR *val, LPMAP t)
{
    if (val)
        mem_copy(n->key + t->cbin, val, t->cbval);
    else
        mem_zero(n->key + t->cbin, t->cbval);
}

BOOL API MAP_SAMEKEY(NODE FAR *n, const void FAR *key, WORD cbkey, LPMAP t)
{
    if (t->cbkey)
        return !mem_cmp(n->key, key, t->cbkey);
    return KEY(n)->cb == cbkey && !mem_cmp(KEY(n)->p, key, cbkey);
}

/** @brief A key's entry. @param bucket receives where it is, or would be */
NODE FAR *API MAP_FIND(const void FAR *key, WORD cbkey, WORD FAR *bucket, LPMAP t)
{
    NODE FAR *n;
    *bucket = t->hash(key, t->cbkey ? t->cbkey : cbkey) % t->buckets;
    if (!t->table)
        return NULL;
    for (n = t->table[*bucket]; n; n = n->next)
        if (MAP_SAMEKEY(n, key, cbkey, t))
            return n;
    return NULL;
}

/** @brief A new entry, in no bucket yet. @return NULL: no memory */
NODE FAR *API MAP_NEWNODE(WORD bucket, const void FAR *key, WORD cbkey, const void FAR *val, LPMAP t)
{
    WORD cb = MAP_SIZENODE(t);
    NODE FAR *n = t->free;
    SLAB FAR *s = t->slabs;
    if (!n && (!s || s->used == s->max)) {
        s = COMEMALLOC(sizeof(SLAB) - 1 + (DWORD)(WORD)t->block * cb, t->ctx, NULL);
        if (!s)
            return NULL;
        s->next = t->slabs;
        s->max = t->block;
        s->used = 0;
        t->slabs = s;
    }
    if (n)
        t->free = n->next;
    else
        n = (NODE FAR *)(s->data + cb * s->used++);
    if (!MAP_SETKEY(n, key, cbkey, t)) {
        n->next = t->free;
        t->free = n;
        return NULL;
    }
    n->next = NULL;
    n->bucket = bucket;
    MAP_SETVALUE(n, val, t);
    t->n++;
    return n;
}

void API MAP_FREENODE(NODE FAR *n, LPMAP t)
{
    MAP_FREEKEY(n, t);
    n->next = t->free;
    t->free = n;
    t->n--;
}

void API MAP_REMOVEALL(LPMAP t)
{
    SLAB FAR *s, FAR *next;
    NODE FAR *n;
    WORD i;
    if (t->table && !t->cbkey)
        for (i = 0; i < t->buckets; i++)
            for (n = t->table[i]; n; n = n->next)
                MAP_FREEKEY(n, t);
    COMEMFREE(t->table, t->ctx);
    for (s = t->slabs; s; s = next) {
        next = s->next;
        COMEMFREE(s, t->ctx);
    }
    t->table = NULL;
    t->slabs = NULL;
    t->free = NULL;
    t->n = 0;
}

void API MAP_END(LPMAP t)
{
    MAP_REMOVEALL(t);
}

int API MAP_COUNT(LPMAP t)
{
    return t->n;
}

DWORD API MAP_GETHKEY(const void FAR *key, WORD cbkey, LPMAP t)
{
    WORD b;
    return (DWORD)MAP_FIND(key, cbkey, &b, t);
}

/** @brief LookupHKey. A missing one's value is zeros. */
BOOL API MAP_LOOKUPHKEY(DWORD h, void FAR *val, LPMAP t)
{
    if (!h) {
        mem_zero(val, t->cbval);
        return FALSE;
    }
    MAP_GETVALUE((NODE FAR *)h, val, t);
    return TRUE;
}

BOOL API MAP_LOOKUP(const void FAR *key, WORD cbkey, void FAR *val, LPMAP t)
{
    return MAP_LOOKUPHKEY(MAP_GETHKEY(key, cbkey, t), val, t);
}

BOOL API MAP_SETATHKEY(DWORD h, const void FAR *val, LPMAP t)
{
    if (!h)
        return FALSE;
    MAP_SETVALUE((NODE FAR *)h, val, t);
    return TRUE;
}

BOOL API MAP_SETAT(const void FAR *key, WORD cbkey, const void FAR *val, LPMAP t)
{
    WORD b;
    NODE FAR *n = MAP_FIND(key, cbkey, &b, t);
    if (n) {
        MAP_SETVALUE(n, val, t);
        return TRUE;
    }
    if (!MAP_INITTABLE(t))
        return FALSE;
    n = MAP_NEWNODE(b, key, cbkey, val, t);
    if (!n)
        return FALSE;
    n->next = t->table[b];
    t->table[b] = n;
    return TRUE;
}

BOOL API MAP_LOOKUPADD(const void FAR *key, WORD cbkey, void FAR *val, LPMAP t)
{
    return MAP_LOOKUP(key, cbkey, val, t) || MAP_SETAT(key, cbkey, NULL, t);
}

BOOL API MAP_REMOVEHKEY(DWORD h, LPMAP t)
{
    NODE FAR *n = (NODE FAR *)h, FAR * FAR *pp;
    if (!n || !t->table)
        return FALSE;
    for (pp = &t->table[n->bucket]; *pp; pp = &(*pp)->next)
        if (*pp == n) {
            *pp = n->next;
            MAP_FREENODE(n, t);
            return TRUE;
        }
    return FALSE;
}

BOOL API MAP_REMOVEKEY(const void FAR *key, WORD cbkey, LPMAP t)
{
    return MAP_REMOVEHKEY(MAP_GETHKEY(key, cbkey, t), t);
}

DWORD API MAP_START(LPMAP t)
{
    return t->n ? 0xFFFFFFFFL : 0;
}

/** @brief The first entry in a bucket from b on. */
static NODE FAR *first_from(LPMAP t, WORD b)
{
    for (; b < t->buckets; b++)
        if (t->table[b])
            return t->table[b];
    return NULL;
}

/**
 * @brief GetNextAssoc. The position goes on to the next entry first, so the one
 *        given may be removed.
 * @param key receives the key; its address, for keys of any length
 */
void API MAP_NEXT(DWORD FAR *pos, void FAR *key, WORD FAR *cbkey, void FAR *val, LPMAP t)
{
    NODE FAR *n = (NODE FAR *)*pos;
    if (*pos == 0xFFFFFFFFL)
        n = first_from(t, 0);
    if (!n) {
        *pos = 0;
        return;
    }
    *pos = (DWORD)(n->next ? n->next : first_from(t, n->bucket + 1));
    if (t->cbkey)
        mem_copy(key, n->key, t->cbkey);
    else
        *(void FAR * FAR *)key = KEY(n)->p;
    if (cbkey)
        *cbkey = t->cbkey ? t->cbkey : KEY(n)->cb;
    MAP_GETVALUE(n, val, t);
}
