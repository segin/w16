/**
 * @file advapi32.c
 * @brief w16's ADVAPI32.DLL for its own Win32s: the registry, over Windows
 *        3.1's SHELL.DLL (RegOpenKey ... RegEnumKey).
 *
 * Win32s 1.30c has these 11 registry functions; RegEnumKeyEx,
 * RegQueryInfoKey, the W forms and the rest are its stubs (advapi32.spec).
 *
 * 3.1's registry is HKEY_CLASSES_ROOT alone, each key with one unnamed
 * string value:
 * - HKEY_CLASSES_ROOT (80000000h in Win32) is 1 in 16 bits; any other key
 *   is a handle SHELL gave, passed on as it is.
 * - The other roots (HKEY_CURRENT_USER ...) are not there: their opens,
 *   queries and deletes fail with ERROR_FILE_NOT_FOUND, closes succeed,
 *   enumerations find nothing (UNVERIFIED what Win32s answers).
 * - A named value is not there either: the Ex functions take the unnamed
 *   one, or fail with ERROR_FILE_NOT_FOUND.
 *
 * A key of 0 gets what Win32s gives it (W32ALL on 3.1), which differs from
 * function to function: see each.
 */
#include "thunk32.h"

void __stdcall SetLastError(u32);

typedef u32 HKEY;
typedef s32 LONG;

/** @name Win32's error codes */
/** @{ */
#define ERROR_SUCCESS               0u
#define ERROR_FILE_NOT_FOUND        2u
#define ERROR_INVALID_PARAMETER     87u     /**< 57h */
#define ERROR_MORE_DATA             234u
#define ERROR_NO_MORE_ITEMS         259u
/** @} */

/** 16-bit SHELL's own ERROR_INVALID_PARAMETER, which some answers pass on. */
#define SHELL_ERROR_INVALID_PARAMETER 7u

#define REG_SZ                      1u
#define REG_CREATED_NEW_KEY         1u
#define REG_OPENED_EXISTING_KEY     2u

#define HKEY_CLASSES_ROOT           0x80000000u
#define HKEY_LAST_ROOT              0x80000006u     /**< HKEY_DYN_DATA */
#define HKEY_CLASSES_ROOT_16        1u              /**< HKEY_CLASSES_ROOT in 16 bits */

/* ---- keys ---- */

/**
 * @brief The 16-bit key for a Win32 one.
 * @param k a Win32 key
 * @return the 16-bit key; 0 for a root 3.1 does not have, and for a key of 0
 */
static u32 key16(HKEY k)
{
    if (k == HKEY_CLASSES_ROOT)
        return HKEY_CLASSES_ROOT_16;
    if (k >= HKEY_CLASSES_ROOT && k <= HKEY_LAST_ROOT)
        return 0;
    return k;
}

/* ---- calls into SHELL ---- */

/**
 * @brief Calls a function of 16-bit SHELL.
 * @param name  the function's name (looked up once)
 * @param cache where its address is kept between calls
 * @param n     how many of the arguments are passed (at most 5)
 * @param a1    the first argument, a DWORD; and so on
 * @return the function's result
 */
static u32 shell(const char *name, u32 *cache, int n, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5)
{
    T16ARGS a;
    int i;
    u32 arg[5];
    arg[0] = a1;
    arg[1] = a2;
    arg[2] = a3;
    arg[3] = a4;
    arg[4] = a5;
    a.n = 0;
    for (i = 0; i < n && i < 5; i++)
        t32_d(&a, arg[i]);
    return t32_call(t32_procc("SHELL", name, cache), &a);
}

/* ---- opening and creating ---- */

/**
 * @brief RegOpenKey and RegCreateKey: SHELL's, the new key in @p out.
 *
 * A key of 0: @p out 0, the last error ERROR_INVALID_PARAMETER and a result
 * of 0 (W32ALL on 3.1).
 *
 * @param fn    SHELL's function, REGOPENKEY or REGCREATEKEY
 * @param cache its address, kept between calls
 * @param k     the key to open under
 * @param sub   the subkey's name
 * @param out   receives the key opened (0 when it failed)
 * @return a Win32 error code
 */
static LONG open_or_create(const char *fn, u32 *cache, HKEY k, const char *sub, HKEY *out)
{
    u32 k16 = key16(k), s, p, r;
    HKEY h = 0;
    if (!k) {
        if (out)
            *out = 0;
        SetLastError(ERROR_INVALID_PARAMETER);
        return ERROR_SUCCESS;
    }
    if (!k16)
        return ERROR_FILE_NOT_FOUND;
    s = t32_str(sub);
    p = t32_ptr(&h, sizeof h);
    r = shell(fn, cache, 3, k16, s, p, 0, 0);
    t32_free(p);
    t32_unstr(s, sub);
    if (out)
        *out = r ? 0 : h;
    return (LONG)r;
}

/**
 * @brief Opens a key.
 * @see open_or_create
 */
LONG __stdcall RegOpenKeyA(HKEY k, const char *sub, HKEY *out)
{
    static u32 fn;
    return open_or_create("REGOPENKEY", &fn, k, sub, out);
}

/**
 * @brief Opens a key, made if it is not there.
 * @see open_or_create
 */
LONG __stdcall RegCreateKeyA(HKEY k, const char *sub, HKEY *out)
{
    static u32 fn;
    return open_or_create("REGCREATEKEY", &fn, k, sub, out);
}

/**
 * @brief Opens a key; the options and access asked are 3.1's own (everything).
 * @see open_or_create
 */
LONG __stdcall RegOpenKeyExA(HKEY k, const char *sub, u32 options, u32 access, HKEY *out)
{
    (void)options, (void)access;
    return RegOpenKeyA(k, sub, out);
}

/**
 * @brief Opens a key if it is there, else makes it.
 *
 * The class, options, access and security asked are 3.1's own.
 *
 * @param disposition receives REG_OPENED_EXISTING_KEY or REG_CREATED_NEW_KEY
 * @return a Win32 error code
 * @see open_or_create
 */
LONG __stdcall RegCreateKeyExA(HKEY k, const char *sub, u32 reserved, const char *cls, u32 options, u32 access,
                               void *security, HKEY *out, u32 *disposition)
{
    LONG r;
    (void)reserved, (void)cls, (void)options, (void)access, (void)security;
    if (RegOpenKeyA(k, sub, out) == ERROR_SUCCESS) {
        if (disposition)
            *disposition = REG_OPENED_EXISTING_KEY;
        return ERROR_SUCCESS;
    }
    r = RegCreateKeyA(k, sub, out);
    if (r == ERROR_SUCCESS && disposition)
        *disposition = REG_CREATED_NEW_KEY;
    return r;
}

/* ---- closing and deleting ---- */

/**
 * @brief Closes a key.
 * @param k the key; a root 3.1 lacks has nothing to close
 * @return a Win32 error code; for a key of 0, SHELL's
 *         ERROR_INVALID_PARAMETER (3.1's Win32s)
 */
LONG __stdcall RegCloseKey(HKEY k)
{
    static u32 fn;
    u32 k16 = key16(k);
    if (!k)
        return SHELL_ERROR_INVALID_PARAMETER;
    if (!k16)
        return ERROR_SUCCESS;
    return (LONG)shell("REGCLOSEKEY", &fn, 1, k16, 0, 0, 0, 0);
}

/**
 * @brief Deletes a key and its subkeys.
 * @param k   the key the subkey is under
 * @param sub the subkey's name
 * @return a Win32 error code
 */
LONG __stdcall RegDeleteKeyA(HKEY k, const char *sub)
{
    static u32 fn;
    u32 k16 = key16(k), s, r;
    if (!k16)
        return ERROR_FILE_NOT_FOUND;
    s = t32_str(sub);
    r = shell("REGDELETEKEY", &fn, 2, k16, s, 0, 0, 0);
    t32_unstr(s, sub);
    return (LONG)r;
}

/* ---- values ---- */

/**
 * @brief Reads the unnamed value of a key.
 *
 * Without a buffer, the value's size alone (read through one of 1 KB).
 *
 * @param k   the key
 * @param sub a subkey's name, or NULL for @p k itself
 * @param buf receives the value, or NULL
 * @param cb  the buffer's size in bytes; receives the value's size
 * @return a Win32 error code
 */
LONG __stdcall RegQueryValueA(HKEY k, const char *sub, char *buf, LONG *cb)
{
    static u32 fn;
    char scratch[1024];
    LONG n;
    u32 k16 = key16(k), s, pbuf, pcb, r;
    if (!k16)
        return ERROR_FILE_NOT_FOUND;
    n = buf && cb ? *cb : (LONG)sizeof scratch;
    s = t32_str(sub);
    pbuf = t32_ptr(buf ? buf : scratch, (u32)(n > 0 ? n : 1));
    pcb = t32_ptr(&n, sizeof n);
    r = shell("REGQUERYVALUE", &fn, 4, k16, s, pbuf, pcb, 0);
    t32_free(pbuf);
    t32_free(pcb);
    t32_unstr(s, sub);
    if (cb)
        *cb = n;
    return (LONG)r;
}

/**
 * @brief Sets the unnamed value of a key.
 * @param k    the key
 * @param sub  a subkey's name, or NULL for @p k itself
 * @param type the value's type (REG_SZ)
 * @param data the string
 * @param cb   its size in bytes
 * @return a Win32 error code; for a key of 0, SHELL's
 *         ERROR_INVALID_PARAMETER (3.1's Win32s)
 */
LONG __stdcall RegSetValueA(HKEY k, const char *sub, u32 type, const char *data, u32 cb)
{
    static u32 fn;
    u32 k16 = key16(k), s, d, r;
    if (!k)
        return SHELL_ERROR_INVALID_PARAMETER;
    if (!k16)
        return ERROR_FILE_NOT_FOUND;
    s = t32_str(sub);
    d = t32_str(data);
    r = shell("REGSETVALUE", &fn, 5, k16, s, type, d, cb);
    t32_unstr(d, data);
    t32_unstr(s, sub);
    return (LONG)r;
}

/**
 * @brief Whether a value's name is the unnamed value's.
 * @param name the name, or NULL
 * @return nonzero for NULL or ""
 */
static int is_unnamed(const char *name)
{
    return !name || !name[0];
}

/**
 * @brief Reads a value: the unnamed one only, a REG_SZ.
 * @param k        the key
 * @param name     the value's name: NULL or ""
 * @param reserved unused
 * @param type     receives REG_SZ, or NULL
 * @param data     receives the value, or NULL
 * @param cb       the buffer's size in bytes; receives the value's size
 * @return a Win32 error code; ERROR_MORE_DATA when @p data is too small
 */
LONG __stdcall RegQueryValueExA(HKEY k, const char *name, u32 *reserved, u32 *type, u8 *data, u32 *cb)
{
    LONG n, r;
    (void)reserved;
    if (!is_unnamed(name))
        return ERROR_FILE_NOT_FOUND;
    n = cb ? (LONG)*cb : 0;
    r = RegQueryValueA(k, 0, (char *)data, &n);
    if (r != ERROR_SUCCESS)
        return r;
    if (type)
        *type = REG_SZ;
    if (cb) {
        u32 room = *cb;
        *cb = (u32)n;
        if (data && (u32)n > room)
            return ERROR_MORE_DATA;
    }
    return ERROR_SUCCESS;
}

/**
 * @brief Sets a value: the unnamed one only, a REG_SZ.
 * @param k        the key
 * @param name     the value's name: NULL or ""
 * @param reserved unused
 * @param type     the value's type: REG_SZ
 * @param data     the string
 * @param cb       its size in bytes
 * @return a Win32 error code; for a key of 0, ERROR_INVALID_PARAMETER
 *         (3.1's Win32s)
 */
LONG __stdcall RegSetValueExA(HKEY k, const char *name, u32 reserved, u32 type, const u8 *data, u32 cb)
{
    (void)reserved;
    if (!k)
        return ERROR_INVALID_PARAMETER;
    if (!is_unnamed(name) || type != REG_SZ)
        return ERROR_FILE_NOT_FOUND;
    return RegSetValueA(k, 0, REG_SZ, (const char *)data, cb);
}

/* ---- enumeration ---- */

/**
 * @brief Names a key's i-th subkey.
 *
 * A key of 0: a result of 0 and the last error ERROR_INVALID_PARAMETER
 * (3.1's Win32s).
 *
 * @param k   the key
 * @param i   the subkey's index, from 0
 * @param buf receives its name
 * @param cb  the buffer's size in bytes
 * @return a Win32 error code; ERROR_NO_MORE_ITEMS past the last
 */
LONG __stdcall RegEnumKeyA(HKEY k, u32 i, char *buf, u32 cb)
{
    static u32 fn;
    u32 k16 = key16(k), pbuf, r;
    if (!k) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return ERROR_SUCCESS;
    }
    if (!k16)
        return ERROR_NO_MORE_ITEMS;
    pbuf = t32_ptr(buf, cb);
    r = shell("REGENUMKEY", &fn, 4, k16, i, pbuf, cb, 0);
    t32_free(pbuf);
    return (LONG)r;
}

/* ---- the entry ---- */

/**
 * @brief The DLL's entry: the thunks made ready when a process attaches.
 * @param inst     the DLL's instance
 * @param reason   1 (DLL_PROCESS_ATTACH), or another
 * @param reserved unused
 * @return nonzero to go on loading
 */
u32 __stdcall advapi32_entry(u32 inst, u32 reason, u32 reserved)
{
    (void)inst, (void)reserved;
    if (reason == 1)                    /* DLL_PROCESS_ATTACH */
        return t32_init();
    return 1;
}
