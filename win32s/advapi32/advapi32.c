/*
 * advapi32.c - w16's ADVAPI32.DLL for its own Win32s: the registry,
 * through Windows 3.1's SHELL.DLL (REGOPENKEY ... REGENUMKEY). 3.1's
 * registry is HKEY_CLASSES_ROOT alone (1 in 16 bits; 80000000h in Win32),
 * with an unnamed string value for each key: the Ex functions take what
 * fits (UNVERIFIED Win32s's answers for the other roots and for named
 * values: here ERROR_FILE_NOT_FOUND).
 */
#include "thunk32.h"

#define ERROR_FILE_NOT_FOUND    2u
#define ERROR_MORE_DATA         234u
#define ERROR_NO_MORE_ITEMS     259u

static u32 sproc(const char *name, u32 *cache)
{
    return t32_procc("SHELL", name, cache);
}

/* a Win32 HKEY as 3.1's (0: none) */
static u32 key16(u32 k)
{
    if (k == 0x80000000u)               /* HKEY_CLASSES_ROOT */
        return 1;
    if (k >= 0x80000000u && k <= 0x80000006u)
        return 0;                       /* the other roots: not in 3.1 */
    return k;
}

static u32 open_create(const char *name, u32 *cache, u32 k, const char *sub, u32 *out)
{
    T16ARGS a;
    u32 s, p, r, h = 0;
    u32 k16 = key16(k);
    if (!k16)
        return ERROR_FILE_NOT_FOUND;
    s = t32_str(sub);
    p = t32_ptr(&h, 4);
    a.n = 0;
    t32_d(&a, k16);
    t32_d(&a, s);
    t32_d(&a, p);
    r = t32_call(sproc(name, cache), &a);
    t32_free(p);
    t32_unstr(s, sub);
    if (out)
        *out = r ? 0 : h;
    return r;
}

u32 __stdcall RegOpenKeyA(u32 k, const char *sub, u32 *out)
{
    static u32 f;
    return open_create("REGOPENKEY", &f, k, sub, out);
}

u32 __stdcall RegCreateKeyA(u32 k, const char *sub, u32 *out)
{
    static u32 f;
    return open_create("REGCREATEKEY", &f, k, sub, out);
}

u32 __stdcall RegOpenKeyExA(u32 k, const char *sub, u32 opts, u32 sam, u32 *out)
{
    (void)opts, (void)sam;
    return RegOpenKeyA(k, sub, out);
}

u32 __stdcall RegCreateKeyExA(u32 k, const char *sub, u32 res, const char *cls, u32 opts,
                              u32 sam, void *sa, u32 *out, u32 *disp)
{
    u32 r;
    (void)res, (void)cls, (void)opts, (void)sam, (void)sa;
    if (RegOpenKeyA(k, sub, out) == 0) {
        if (disp)
            *disp = 2;                  /* REG_OPENED_EXISTING_KEY */
        return 0;
    }
    r = RegCreateKeyA(k, sub, out);
    if (!r && disp)
        *disp = 1;                      /* REG_CREATED_NEW_KEY */
    return r;
}

u32 __stdcall RegCloseKey(u32 k)
{
    static u32 f;
    T16ARGS a;
    u32 k16 = key16(k);
    if (!k16)
        return 0;
    a.n = 0;
    t32_d(&a, k16);
    return t32_call(sproc("REGCLOSEKEY", &f), &a);
}

u32 __stdcall RegDeleteKeyA(u32 k, const char *sub)
{
    static u32 f;
    T16ARGS a;
    u32 s, r, k16 = key16(k);
    if (!k16)
        return ERROR_FILE_NOT_FOUND;
    s = t32_str(sub);
    a.n = 0;
    t32_d(&a, k16);
    t32_d(&a, s);
    r = t32_call(sproc("REGDELETEKEY", &f), &a);
    t32_unstr(s, sub);
    return r;
}

u32 __stdcall RegQueryValueA(u32 k, const char *sub, char *buf, s32 *cb)
{
    static u32 f;
    T16ARGS a;
    char tmp[1024];
    s32 n;
    u32 s, pb, pc, r, k16 = key16(k);
    if (!k16)
        return ERROR_FILE_NOT_FOUND;
    n = buf && cb ? *cb : (s32)sizeof tmp;
    s = t32_str(sub);
    pb = t32_ptr(buf ? buf : tmp, (u32)(n > 0 ? n : 1));
    pc = t32_ptr(&n, 4);
    a.n = 0;
    t32_d(&a, k16);
    t32_d(&a, s);
    t32_d(&a, pb);
    t32_d(&a, pc);
    r = t32_call(sproc("REGQUERYVALUE", &f), &a);
    t32_free(pb);
    t32_free(pc);
    t32_unstr(s, sub);
    if (cb)
        *cb = n;
    return r;
}

u32 __stdcall RegSetValueA(u32 k, const char *sub, u32 type, const char *data, u32 cb)
{
    static u32 f;
    T16ARGS a;
    u32 s, pd, r, k16 = key16(k);
    if (!k16)
        return ERROR_FILE_NOT_FOUND;
    s = t32_str(sub);
    pd = t32_str(data);
    a.n = 0;
    t32_d(&a, k16);
    t32_d(&a, s);
    t32_d(&a, type);
    t32_d(&a, pd);
    t32_d(&a, cb);
    r = t32_call(sproc("REGSETVALUE", &f), &a);
    t32_unstr(pd, data);
    t32_unstr(s, sub);
    return r;
}

static int unnamed(const char *name)
{
    return !name || !name[0];
}

u32 __stdcall RegQueryValueExA(u32 k, const char *name, u32 *res, u32 *type, u8 *data, u32 *cb)
{
    s32 n;
    u32 r;
    (void)res;
    if (!unnamed(name))
        return ERROR_FILE_NOT_FOUND;
    n = cb ? (s32)*cb : 0;
    r = RegQueryValueA(k, 0, data ? (char *)data : 0, &n);
    if (r)
        return r;
    if (type)
        *type = 1;                      /* REG_SZ */
    if (cb) {
        if (data && (u32)n > *cb) {
            *cb = (u32)n;
            return ERROR_MORE_DATA;
        }
        *cb = (u32)n;
    }
    return 0;
}

u32 __stdcall RegSetValueExA(u32 k, const char *name, u32 res, u32 type, const u8 *data, u32 cb)
{
    (void)res;
    if (!unnamed(name) || type != 1)
        return ERROR_FILE_NOT_FOUND;
    return RegSetValueA(k, 0, 1, (const char *)data, cb);
}

u32 __stdcall RegDeleteValueA(u32 k, const char *name)
{
    if (!unnamed(name))
        return ERROR_FILE_NOT_FOUND;
    return RegSetValueA(k, 0, 1, "", 0);
}

u32 __stdcall RegEnumKeyA(u32 k, u32 i, char *buf, u32 cb)
{
    static u32 f;
    T16ARGS a;
    u32 pb, r, k16 = key16(k);
    if (!k16)
        return ERROR_NO_MORE_ITEMS;
    pb = t32_ptr(buf, cb);
    a.n = 0;
    t32_d(&a, k16);
    t32_d(&a, i);
    t32_d(&a, pb);
    t32_d(&a, cb);
    r = t32_call(sproc("REGENUMKEY", &f), &a);
    t32_free(pb);
    return r;
}

u32 __stdcall RegEnumKeyExA(u32 k, u32 i, char *name, u32 *cname, u32 *res, char *cls,
                            u32 *ccls, u32 *ft)
{
    u32 r;
    (void)res;
    if (!name || !cname)
        return 87;
    r = RegEnumKeyA(k, i, name, *cname);
    if (r)
        return r;
    *cname = t32_slen(name);
    if (cls && ccls && *ccls)
        cls[0] = 0;
    if (ccls)
        *ccls = 0;
    if (ft)
        ft[0] = ft[1] = 0;
    return 0;
}

u32 __stdcall RegEnumValueA(u32 k, u32 i, char *name, u32 *cname, u32 *res, u32 *type,
                            u8 *data, u32 *cb)
{
    (void)k, (void)i, (void)name, (void)cname, (void)res, (void)type, (void)data, (void)cb;
    return ERROR_NO_MORE_ITEMS;
}

u32 __stdcall RegQueryInfoKeyA(u32 k, char *cls, u32 *ccls, u32 *res, u32 *nsub, u32 *maxsub,
                               u32 *maxcls, u32 *nval, u32 *maxname, u32 *maxval, u32 *sd,
                               u32 *ft)
{
    char b[260];
    u32 i, longest = 0;
    (void)res;
    if (!key16(k))
        return ERROR_FILE_NOT_FOUND;
    for (i = 0; RegEnumKeyA(k, i, b, sizeof b) == 0; i++)
        if (t32_slen(b) > longest)
            longest = t32_slen(b);
    if (cls && ccls && *ccls)
        cls[0] = 0;
    if (ccls) *ccls = 0;
    if (nsub) *nsub = i;
    if (maxsub) *maxsub = longest;
    if (maxcls) *maxcls = 0;
    if (nval) *nval = 1;
    if (maxname) *maxname = 0;
    if (maxval) *maxval = 260;
    if (sd) *sd = 0;
    if (ft) ft[0] = ft[1] = 0;
    return 0;
}

u32 __stdcall RegFlushKey(u32 k)
{
    (void)k;
    return 0;
}

u32 __stdcall advapi32_entry(u32 hi, u32 reason, u32 res)
{
    (void)hi, (void)res;
    if (reason == 1)
        return t32_init();
    return 1;
}
