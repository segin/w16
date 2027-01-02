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

/**
 * @brief COMPOBJ.100, the array's constructor: an empty array.
 * @param ctx the context its elements' memory is from; CTX_SAME for that of the
 *         object itself
 * @param cb the bytes of one element
 * @param t the array object, whose memory is there already
 * @return t
 */
LPARR API ARR_MAKE(DWORD ctx, WORD cb, LPARR t)
{
    mem_zero(t, sizeof *t);
    t->cb = cb;
    t->ctx = ctx == CTX_SAME ? COMEMCTXOF(t) : ctx;
    return t;
}

/**
 * @brief COMPOBJ.101, the array's destructor: frees the elements, not the
 * object.
 * @param t the array
 */
void API ARR_END(LPARR t)
{
    COMEMFREE(t->data, t->ctx);
    t->data = NULL;
}

/**
 * @brief COMPOBJ.102, AssertValid: a check of the debug version's. It does
 * nothing.
 * @param t the array, not used
 */
void API ARR_ASSERT(LPARR t)
{
    (void)t;
}

/**
 * @brief COMPOBJ.105, GetSize.
 * @param t the array
 * @return how many elements it has
 */
int API ARR_SIZE(LPARR t)
{
    return t->n;
}

/**
 * @brief Where an element is. The index is not checked.
 * @param t the array
 * @param i the element's index
 * @return its address
 */
static BYTE FAR *at(LPARR t, int i)
{
    return t->data + (WORD)i * t->cb;
}

/**
 * @brief Changes how many elements there is memory for. Those that are there
 * are kept as far as they fit.
 * @param t the array
 * @param max the elements there is to be room for
 * @return TRUE, or FALSE when there is no memory: then all is as it was
 */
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

/**
 * @brief COMPOBJ.114, SetSize: makes the array longer or shorter. New elements
 * are zeros.
 * @param n how many elements it is to have; 0 frees all its memory
 * @param grow how many elements to make room for at a time from now on, -1 as
 *         before
 * @param t the array
 * @return TRUE, or FALSE when there is no memory: then its size is as it was
 */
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

/**
 * @brief COMPOBJ.103, FreeExtra: gives back the memory no element is in.
 * @param t the array
 */
void API ARR_FREEEXTRA(LPARR t)
{
    if (t->n != t->max && t->n)
        arr_room(t, t->n);
}

/**
 * @brief COMPOBJ.104, GetAt. The index is not checked.
 * @param i the element's index
 * @param t the array
 * @return the element's address; good until the array changes its size
 */
void FAR *API ARR_GETAT(int i, LPARR t)
{
    return at(t, i);
}

/**
 * @brief COMPOBJ.112, SetAt: copies a value into an element that is there.
 * @param i the element's index
 * @param v the value, as many bytes as an element has
 * @param t the array
 */
void API ARR_SETAT(int i, const void FAR *v, LPARR t)
{
    mem_copy(at(t, i), v, t->cb);
}

/**
 * @brief COMPOBJ.113, SetAtGrow: the same, and the array is made longer when it
 * is too short.
 * @param i the element's index
 * @param v the value
 * @param t the array
 * @return TRUE, or FALSE when there is no memory
 */
BOOL API ARR_SETATGROW(int i, const void FAR *v, LPARR t)
{
    if (i >= t->n && !ARR_SETSIZE(i + 1, -1, t))
        return FALSE;
    ARR_SETAT(i, v, t);
    return TRUE;
}

/**
 * @brief COMPOBJ.109, InsertAt: puts a value into the array once or several
 * times; what is behind it moves up.
 * @param i the index it is to have; behind the end, the array is made that long
 * @param v the value
 * @param count how often
 * @param t the array
 * @return TRUE, or FALSE when there is no memory
 */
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

/**
 * @brief COMPOBJ.111, RemoveAt: takes elements out; what is behind them moves
 * down. The memory is kept.
 * @param i the first one's index
 * @param count how many
 * @param t the array
 */
void API ARR_REMOVEAT(int i, int count, LPARR t)
{
    int left = t->n - (i + count);
    if (left > 0)
        mem_copy(at(t, i), at(t, i + count), (WORD)left * t->cb);
    t->n -= count;
}

/**
 * @brief COMPOBJ.108, IndexOf: looks for the first element that has certain
 * bytes in a certain place.
 * @param v the bytes
 * @param cb how many
 * @param offset where in an element they are to be
 * @param t the array
 * @return the element's index, or -1 when there is none
 */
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

/**
 * @brief COMPOBJ.148, the hash most maps use: each byte added to 257 times the
 * value before.
 * @param key the bytes
 * @param cb how many
 * @return the hash value
 */
WORD API MKVDEFAULTHASHKEY(const void FAR *key, WORD cb)
{
    const BYTE FAR *p = key;
    WORD h = 0;
    while (cb--)
        h = h * 257 + *p++;
    return h;
}

/**
 * @brief COMPOBJ.144, the map's constructor: an empty map. Its table is made
 * with the first entry.
 * @param ctx the context its memory is from; CTX_SAME for that of the object
 *         itself
 * @param cbval the bytes of a value
 * @param cbkey the bytes of a key, 0 for keys of any length
 * @param block how many entries to make room for at a time
 * @param hash the hash function
 * @param buckets the size of the table
 * @param t the map object, whose memory is there already
 * @return t
 */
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

/**
 * @brief COMPOBJ.141, AssertValid: a check of the debug version's. It does
 * nothing.
 * @param t the map, not used
 */
void API MAP_ASSERT(LPMAP t)
{
    (void)t;
}

/**
 * @brief COMPOBJ.145, InitHashTable: makes the map's table, if it has none yet.
 * @param t the map
 * @return TRUE, or FALSE when there is no memory
 */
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

/**
 * @brief COMPOBJ.125, SizeAssoc: how large an entry is, with its key and value.
 * @param t the map
 * @return the bytes
 */
WORD API MAP_SIZENODE(LPMAP t)
{
    return sizeof(NODE) - 1 + t->cbin + t->cbval;
}

/**
 * @brief COMPOBJ.138, FreeAssocKey: frees an entry's key. Only keys of any
 * length have memory of their own.
 * @param n the entry
 * @param t the map
 */
void API MAP_FREEKEY(NODE FAR *n, LPMAP t)
{
    if (!t->cbkey)
        COMEMFREE(KEY(n)->p, t->ctx);
}

/**
 * @brief COMPOBJ.121, SetAssocKey: copies a key into a new entry.
 * @param n the entry
 * @param key the key
 * @param cbkey its bytes, for keys of any length
 * @param t the map
 * @return TRUE, or FALSE when there is no memory for it
 */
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

/**
 * @brief COMPOBJ.123, GetAssocKeyPtr: where an entry's key is.
 * @param n the entry
 * @param pp receives the key's address
 * @param cb receives its bytes
 * @param t the map
 */
void API MAP_KEYPTR(NODE FAR *n, void FAR * FAR *pp, WORD FAR *cb, LPMAP t)
{
    *pp = t->cbkey ? n->key : KEY(n)->p;
    *cb = t->cbkey ? t->cbkey : KEY(n)->cb;
}

/**
 * @brief COMPOBJ.146, GetAssocValuePtr: where an entry's value is.
 * @param n the entry
 * @param pp receives the value's address
 * @param t the map
 */
void API MAP_VALUEPTR(NODE FAR *n, void FAR * FAR *pp, LPMAP t)
{
    *pp = n->key + t->cbin;
}

/**
 * @brief COMPOBJ.134, GetAssocValue: copies an entry's value out of the map.
 * @param n the entry
 * @param val receives the value
 * @param t the map
 */
void API MAP_GETVALUE(NODE FAR *n, void FAR *val, LPMAP t)
{
    mem_copy(val, n->key + t->cbin, t->cbval);
}

/**
 * @brief COMPOBJ.142, SetAssocValue: copies a value into an entry.
 * @param n the entry
 * @param val the value, or NULL for zeros
 * @param t the map
 */
void API MAP_SETVALUE(NODE FAR *n, const void FAR *val, LPMAP t)
{
    if (val)
        mem_copy(n->key + t->cbin, val, t->cbval);
    else
        mem_zero(n->key + t->cbin, t->cbval);
}

/**
 * @brief COMPOBJ.129, CompareAssocKey: has an entry this key?
 * @param n the entry
 * @param key the key
 * @param cbkey its bytes, for keys of any length
 * @param t the map
 * @return TRUE when it has
 */
BOOL API MAP_SAMEKEY(NODE FAR *n, const void FAR *key, WORD cbkey, LPMAP t)
{
    if (t->cbkey)
        return !mem_cmp(n->key, key, t->cbkey);
    return KEY(n)->cb == cbkey && !mem_cmp(KEY(n)->p, key, cbkey);
}

/**
 * @brief COMPOBJ.120, GetAssocAt: looks for a key's entry.
 * @param key the key
 * @param cbkey its bytes, for keys of any length
 * @param bucket receives the place in the table where the entry is, or would be
 * @param t the map
 * @return the entry, or NULL when the key is not there
 */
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

/**
 * @brief COMPOBJ.124, NewAssoc: makes an entry with a key and a value. The
 * caller puts it into its bucket.
 * @param bucket the place in the table it will be in
 * @param key the key
 * @param cbkey its bytes, for keys of any length
 * @param val the value, or NULL for zeros
 * @param t the map
 * @return the entry, or NULL when there is no memory
 */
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

/**
 * @brief COMPOBJ.126, FreeAssoc: an entry that is out of its bucket can be used
 * again.
 * @param n the entry
 * @param t the map
 */
void API MAP_FREENODE(NODE FAR *n, LPMAP t)
{
    MAP_FREEKEY(n, t);
    n->next = t->free;
    t->free = n;
    t->n--;
}

/**
 * @brief COMPOBJ.136, RemoveAll: takes all entries out and frees all memory but
 * the object's.
 * @param t the map
 */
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

/**
 * @brief COMPOBJ.122, the map's destructor: as RemoveAll. The object's memory
 * is the caller's.
 * @param t the map
 */
void API MAP_END(LPMAP t)
{
    MAP_REMOVEALL(t);
}

/**
 * @brief COMPOBJ.132, GetCount.
 * @param t the map
 * @return how many entries it has
 */
int API MAP_COUNT(LPMAP t)
{
    return t->n;
}

/**
 * @brief COMPOBJ.131, GetHKey: a handle for a key that is there, for those
 * functions that take one.
 * @param key the key
 * @param cbkey its bytes, for keys of any length
 * @param t the map
 * @return the handle, good until the entry is removed, or 0 when the key is not
 *         there
 */
DWORD API MAP_GETHKEY(const void FAR *key, WORD cbkey, LPMAP t)
{
    WORD b;
    return (DWORD)MAP_FIND(key, cbkey, &b, t);
}

/**
 * @brief COMPOBJ.140, LookupHKey: the value of an entry.
 * @param h the entry's handle, or 0
 * @param val receives the value, zeros for handle 0
 * @param t the map
 * @return TRUE, or FALSE for handle 0
 */
BOOL API MAP_LOOKUPHKEY(DWORD h, void FAR *val, LPMAP t)
{
    if (!h) {
        mem_zero(val, t->cbval);
        return FALSE;
    }
    MAP_GETVALUE((NODE FAR *)h, val, t);
    return TRUE;
}

/**
 * @brief COMPOBJ.133, Lookup: the value that belongs to a key.
 * @param key the key
 * @param cbkey its bytes, for keys of any length
 * @param val receives the value, zeros when the key is not there
 * @param t the map
 * @return TRUE when the key is there
 */
BOOL API MAP_LOOKUP(const void FAR *key, WORD cbkey, void FAR *val, LPMAP t)
{
    return MAP_LOOKUPHKEY(MAP_GETHKEY(key, cbkey, t), val, t);
}

/**
 * @brief COMPOBJ.143, SetAtHKey: gives an entry another value.
 * @param h the entry's handle, or 0
 * @param val the value, or NULL for zeros
 * @param t the map
 * @return TRUE, or FALSE for handle 0
 */
BOOL API MAP_SETATHKEY(DWORD h, const void FAR *val, LPMAP t)
{
    if (!h)
        return FALSE;
    MAP_SETVALUE((NODE FAR *)h, val, t);
    return TRUE;
}

/**
 * @brief COMPOBJ.139, SetAt: gives a key a value, with a new entry when the key
 * is not there.
 * @param key the key
 * @param cbkey its bytes, for keys of any length
 * @param val the value, or NULL for zeros
 * @param t the map
 * @return TRUE, or FALSE when there is no memory
 */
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

/**
 * @brief COMPOBJ.147, LookupAdd: the value that belongs to a key, which is
 * added with a value of zeros when it is not there.
 * @param key the key
 * @param cbkey its bytes, for keys of any length
 * @param val receives the value
 * @param t the map
 * @return TRUE, or FALSE when it was not there and there is no memory
 */
BOOL API MAP_LOOKUPADD(const void FAR *key, WORD cbkey, void FAR *val, LPMAP t)
{
    return MAP_LOOKUP(key, cbkey, val, t) || MAP_SETAT(key, cbkey, NULL, t);
}

/**
 * @brief COMPOBJ.130, RemoveHKey: takes an entry out.
 * @param h the entry's handle, or 0
 * @param t the map
 * @return TRUE when it was there
 */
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

/**
 * @brief COMPOBJ.135, RemoveKey: takes a key out, with its value.
 * @param key the key
 * @param cbkey its bytes, for keys of any length
 * @param t the map
 * @return TRUE when it was there
 */
BOOL API MAP_REMOVEKEY(const void FAR *key, WORD cbkey, LPMAP t)
{
    return MAP_REMOVEHKEY(MAP_GETHKEY(key, cbkey, t), t);
}

/**
 * @brief COMPOBJ.127, GetStartPosition: where to begin to go through all
 * entries with GetNextAssoc.
 * @param t the map
 * @return the position, 0 when the map is empty
 */
DWORD API MAP_START(LPMAP t)
{
    return t->n ? 0xFFFFFFFFL : 0;
}

/**
 * @brief Looks for the next entry in the table.
 * @param t the map
 * @param b the bucket to begin with
 * @return the first entry in that bucket or a later one, or NULL when there is
 *         none
 */
static NODE FAR *first_from(LPMAP t, WORD b)
{
    for (; b < t->buckets; b++)
        if (t->table[b])
            return t->table[b];
    return NULL;
}

/**
 * @brief COMPOBJ.128, GetNextAssoc: gives an entry and goes on. The position is
 * set to the next entry first, so the one given may be removed.
 * @param pos the position, which goes on; 0 behind the last entry
 * @param key receives the key; for keys of any length, its address
 * @param cbkey receives the key's bytes, may be NULL
 * @param val receives the value
 * @param t the map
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
