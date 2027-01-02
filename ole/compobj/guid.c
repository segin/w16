/**
 * @file guid.c
 * @brief Identifiers, results and checks of pointers; file times; new
 *        identifiers (CoCreateGuid).
 */
#include "co.h"

/* ---- the identifiers COMPOBJ exports ---- */

#define OLEGUID(name, n) const GUID FAR name = { n, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } }
const GUID FAR GUID_NULL = { 0, 0, 0, { 0, 0, 0, 0, 0, 0, 0, 0 } };
OLEGUID(IID_IUNKNOWN, 0x00);
OLEGUID(IID_ICLASSFACTORY, 0x01);
OLEGUID(IID_IMALLOC, 0x02);
OLEGUID(IID_IMARSHAL, 0x03);
OLEGUID(IID_IRPCCHANNEL, 0x04);
OLEGUID(IID_IRPCSTUB, 0x05);
OLEGUID(IID_ISTUBMANAGER, 0x06);
OLEGUID(IID_IRPCPROXY, 0x07);
OLEGUID(IID_IPROXYMANAGER, 0x08);
OLEGUID(IID_IPSFACTORY, 0x09);
OLEGUID(IID_ILOCKBYTES, 0x0A);
OLEGUID(IID_ISTORAGE, 0x0B);
OLEGUID(IID_ISTREAM, 0x0C);
OLEGUID(IID_IENUMSTATSTG, 0x0D);
OLEGUID(IID_IBINDCTX, 0x0E);
OLEGUID(IID_IMONIKER, 0x0F);
OLEGUID(IID_IRUNNINGOBJECTTABLE, 0x10);
OLEGUID(IID_IINTERNALMONIKER, 0x11);
OLEGUID(IID_IROOTSTORAGE, 0x12);
OLEGUID(IID_IDFRESERVED1, 0x13);
OLEGUID(IID_IDFRESERVED2, 0x14);
OLEGUID(IID_IDFRESERVED3, 0x15);
OLEGUID(IID_IMESSAGEFILTER, 0x16);
OLEGUID(CLSID_STDMARSHAL, 0x17);
OLEGUID(IID_ISTDMARSHALINFO, 0x18);
OLEGUID(IID_IEXTERNALCONNECTION, 0x19);

/**
 * @brief Compares two pieces of memory byte by byte.
 * @param a the one
 * @param b the other
 * @param n how many bytes
 * @return 0 when they are the same, else -1 or 1 as the first byte that differs
 *         is less or more in a
 */
int mem_cmp(const void FAR *a, const void FAR *b, WORD n)
{
    const BYTE FAR *p = a, FAR *q = b;
    for (; n; n--, p++, q++)
        if (*p != *q)
            return *p < *q ? -1 : 1;
    return 0;
}

/**
 * @brief COMPOBJ.18, IsEqualGUID: compares two identifiers.
 * @param a the one
 * @param b the other
 * @return TRUE when they are the same
 */
BOOL API ISEQUALGUID(RGUID a, RGUID b)
{
    return !mem_cmp(a, b, sizeof(GUID));
}

/* ---- as text: {8-4-4-4-12} ---- */

/**
 * @brief Writes a byte as two hexadecimal digits, in capitals, without a NUL.
 * @param s where to
 * @param b the byte
 * @return the place behind the digits
 */
static LPSTR put_hex(LPSTR s, BYTE b)
{
    static const char hex[] = "0123456789ABCDEF";
    *s++ = hex[b >> 4];
    *s++ = hex[b & 15];
    return s;
}

/** The order the sixteen bytes are written in; 16 is a dash. */
static const BYTE text_order[] = { 3, 2, 1, 0, 16, 5, 4, 16, 7, 6, 16, 8, 9, 16, 10, 11, 12, 13, 14, 15 };

/**
 * @brief COMPOBJ.76, StringFromGUID2: an identifier as text,
 * {xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}.
 * @param g the identifier
 * @param s receives the text and a NUL
 * @param max the bytes s has room for
 * @return GUID_TEXT, the bytes written with the NUL, or 0 when max is less:
 *         then nothing is written
 */
int API STRINGFROMGUID2(RGUID g, LPSTR s, int max)
{
    WORD i;
    if (max < GUID_TEXT)
        return 0;
    *s++ = '{';
    for (i = 0; i < sizeof text_order; i++)
        if (text_order[i] == 16)
            *s++ = '-';
        else
            s = put_hex(s, ((const BYTE FAR *)g)[text_order[i]]);
    *s++ = '}';
    *s = 0;
    return GUID_TEXT;
}

/**
 * @brief The value of a hexadecimal digit.
 * @param c the character, capital or small
 * @return 0 to 15, or -1 when it is none
 */
static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    c |= 0x20;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/**
 * @brief COMPOBJ.81, reads an identifier from its text. What follows the
 * closing brace does not matter.
 * @param s the text, beginning with {
 * @param g receives the identifier; can be half written when the text turns out
 *         to be wrong
 * @return TRUE when the text was right
 */
BOOL API GUIDFROMSTRING(LPCSTR s, GUID FAR *g)
{
    WORD i;
    int a, b;
    if (*s++ != '{')
        return FALSE;
    for (i = 0; i < sizeof text_order; i++) {
        if (text_order[i] == 16) {
            if (*s++ != '-')
                return FALSE;
            continue;
        }
        a = hex_value(s[0]);
        b = a < 0 ? -1 : hex_value(s[1]);
        if (b < 0)
            return FALSE;
        ((BYTE FAR *)g)[text_order[i]] = (BYTE)(a << 4 | b);
        s += 2;
    }
    return *s == '}';
}

/**
 * @brief COMPOBJ.19, StringFromCLSID: an identifier's text in new memory.
 * @param g the identifier
 * @param pp receives the text, in the running task's memory, which the caller
 *         frees, or NULL
 * @return S_OK, E_OUTOFMEMORY, or E_INVALIDARG for a bad pointer
 */
HRES API STRINGFROMCLSID(RGUID g, LPSTR FAR *pp)
{
    LPSTR s;
    if (IsBadWritePtr(pp, sizeof *pp))
        return E_INVALIDARG;
    *pp = NULL;
    if (IsBadReadPtr(g, sizeof *g))
        return E_INVALIDARG;
    s = COMEMALLOC(GUID_TEXT, CTX_TASK, NULL);
    if (!s)
        return E_OUTOFMEMORY;
    STRINGFROMGUID2(g, s, GUID_TEXT);
    *pp = s;
    return S_OK;
}

/**
 * @brief COMPOBJ.14, StringFromIID: the same as StringFromCLSID.
 * @param g the identifier
 * @param pp receives the text, which the caller frees, or NULL
 * @return as StringFromCLSID
 */
HRES API STRINGFROMIID(RGUID g, LPSTR FAR *pp)
{
    return STRINGFROMCLSID(g, pp);
}

/**
 * @brief COMPOBJ.69, IIDFromString: reads an interface's identifier from its
 * text.
 * @param s the text, or NULL for the identifier of zeros
 * @param g receives the identifier
 * @return S_OK, CO_E_IIDSTRING when the text is wrong, or E_INVALIDARG for a
 *         bad pointer
 */
HRES API IIDFROMSTRING(LPCSTR s, GUID FAR *g)
{
    if (IsBadWritePtr(g, sizeof *g))
        return E_INVALIDARG;
    if (!s) {
        *g = GUID_NULL;
        return S_OK;
    }
    if (IsBadReadPtr(s, 4))
        return E_INVALIDARG;
    return GUIDFROMSTRING(s, g) ? S_OK : CO_E_IIDSTRING;
}

/* ---- checks ---- */

/**
 * @brief COMPOBJ.21, IsValidPtrIn: may memory be read?
 * @param p the memory
 * @param cb how many bytes
 * @return TRUE when it may
 */
BOOL API ISVALIDPTRIN(const void FAR *p, WORD cb)
{
    return !IsBadReadPtr(p, cb);
}

/**
 * @brief COMPOBJ.22, IsValidPtrOut: may memory be written to?
 * @param p the memory
 * @param cb how many bytes
 * @return TRUE when it may
 */
BOOL API ISVALIDPTROUT(void FAR *p, WORD cb)
{
    return !IsBadWritePtr(p, cb);
}

/**
 * @brief COMPOBJ.23, IsValidInterface: looks whether a pointer leads to an
 * object: its table of methods and the first method's code are there. It calls
 * nothing.
 * @param p the pointer
 * @return TRUE when it seems to be an interface
 */
BOOL API ISVALIDINTERFACE(const void FAR *p)
{
    FARPROC FAR *table;
    if (IsBadReadPtr(p, 4))
        return FALSE;
    table = *(FARPROC FAR * FAR *)p;
    return !IsBadReadPtr(table, 4) && !IsBadCodePtr(*table) && !IsBadReadPtr((void FAR *)*table, 9);
}

/**
 * @brief COMPOBJ.24, IsValidIid: any identifier will do.
 * @param g the identifier, not used
 * @return TRUE
 */
BOOL API ISVALIDIID(RGUID g)
{
    (void)g;
    return TRUE;
}

/* ---- results ---- */

/**
 * @brief COMPOBJ.25, ResultFromScode: a status code as an HRESULT.
 * @param sc the status code
 * @return the HRESULT: the same without its propagation count
 */
HRES API RESULTFROMSCODE(DWORD sc)
{
    return sc & SCODE_BITS;
}

/**
 * @brief COMPOBJ.26, GetScode: an HRESULT's status code.
 * @param hr the HRESULT
 * @return the status code: the same without its propagation count
 */
DWORD API GETSCODE(HRES hr)
{
    return hr & SCODE_BITS;
}

/**
 * @brief COMPOBJ.68, PropagateResult: a result passed on with another code. Its
 * count of how often that happened goes up by one.
 * @param was the result that came
 * @param sc the code that goes on
 * @return the new result
 */
HRES API PROPAGATERESULT(HRES was, DWORD sc)
{
    return (was + 0x00100000L & 0x7FF00000L) | (sc & SCODE_BITS);
}

/**
 * @brief COMPOBJ.172, changes one of the common 16-bit errors into the value it
 * has in Win32, for OLE2THK.DLL.
 * @param hr the 16-bit result
 * @param channel not NULL when it goes to another 16-bit task: then nothing is
 *         changed
 * @return the Win32 value; other results as they are
 */
HRES API TRANSLATE1632HRESULT(HRES hr, LPUNK channel)
{
    static const DWORD to[] = { 0x80004001L, 0x8007000EL, 0x80070057L, 0x80004002L, 0x80004003L,
                                0x80070006L, 0x80004004L, 0x80004005L, 0x80070005L };
    if (channel || hr < 0x80000001L || hr > 0x80000009L)
        return hr;                      /* (a channel's other side is 16-bit: remote.c) */
    return to[(WORD)(hr - 0x80000001L)];
}

/**
 * @brief COMPOBJ.32, CoMarshalHresult: writes a result into a stream, 4 bytes.
 * @param s the stream
 * @param hr the result
 * @return S_OK, E_INVALIDARG when s is no interface, or the stream's error
 */
HRES API COMARSHALHRESULT(LPSTM s, HRES hr)
{
    DWORD sc = GETSCODE(hr);
    if (!ISVALIDINTERFACE(s))
        return E_INVALIDARG;
    return s->v->Write(s, &sc, sizeof sc, NULL);
}

/**
 * @brief COMPOBJ.33, CoUnmarshalHresult: reads a result from a stream.
 * @param s the stream
 * @param hr receives the result that was read
 * @return S_OK when one was read, whatever it says; E_UNEXPECTED when the
 *         stream is too short, E_INVALIDARG, or the stream's error
 */
HRES API COUNMARSHALHRESULT(LPSTM s, HRES FAR *hr)
{
    DWORD sc, got = 0;
    HRES r;
    if (!ISVALIDINTERFACE(s) || IsBadWritePtr(hr, sizeof *hr))
        return E_INVALIDARG;
    r = s->v->Read(s, &sc, sizeof sc, &got);
    if (r != S_OK || got != sizeof sc)
        return SUCCEEDED(r) ? E_UNEXPECTED : r;
    *hr = sc;
    return S_OK;
}

/**
 * @brief COMPOBJ.75, FnAssert: what a debug version would say when something is
 * not as it should be. Here it does nothing.
 * @param what the condition that failed
 * @param msg a remark
 * @param file the source file
 * @param line its line
 * @return S_OK
 */
HRES API FNASSERT(LPSTR what, LPSTR msg, LPSTR file, WORD line)
{
    (void)what, (void)msg, (void)file, (void)line;
    return S_OK;
}

/* ---- file times: 100 ns since 1601, in 64 bits; DOS's since 1980 ---- */

typedef struct FTIME { DWORD lo, hi; } FTIME;

/** 1980 as 3.1's COMPOBJ has it, 0.551 ms late: files with 3.1's times keep them
 *  there and back. */
#define EPOCH_LO 0xE1D59586L
#define EPOCH_HI 0x01A8E79FL
#define PER_SECOND 10000000L

/**
 * @brief Adds a product to a 64-bit time.
 * @param t the time, to which a times b is added
 * @param a the one factor
 * @param b the other
 */
static void ft_add(FTIME FAR *t, DWORD a, DWORD b)
{
    DWORD al = LOWORD(a), ah = HIWORD(a), bl = LOWORD(b), bh = HIWORD(b);
    DWORD lo = al * bl, mid = ah * bl, mid2 = al * bh, hi = ah * bh, w;
    hi += HIWORD(mid) + (DWORD)HIWORD(mid2);
    w = lo + (mid << 16);
    hi += w < lo;
    lo = w;
    w = lo + (mid2 << 16);
    hi += w < lo;
    lo = w;
    t->lo += lo;
    t->hi += hi + (t->lo < lo);
}

/**
 * @brief Divides a 64-bit time by the ten million units of a second.
 * @param t the time
 * @param out receives the whole seconds
 * @return TRUE, or FALSE when they do not fit in 32 bits
 */
static BOOL ft_seconds(const FTIME FAR *t, DWORD FAR *out)
{
    DWORD rem = 0, q = 0;
    int i;
    for (i = 63; i >= 0; i--) {
        rem = rem << 1 | ((i >= 32 ? t->hi >> (i - 32) : t->lo >> i) & 1);
        if (q & 0x80000000L)
            return FALSE;
        q <<= 1;
        if (rem >= PER_SECOND) {
            rem -= PER_SECOND;
            q |= 1;
        }
    }
    *out = q;
    return TRUE;
}

static const WORD month_days[] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365 };

/**
 * @brief Counts the days from 1 January 1980 to the first of a month. Every
 * fourth year is a leap year, which is right until 2099.
 * @param y years since 1980
 * @param m the month, 0 for January to 12 for the next January
 * @return the days
 */
static WORD days_to(WORD y, WORD m)
{
    return y * 365 + (y + 3) / 4 + month_days[m] + (m > 1 && !(y & 3));
}

/**
 * @brief COMPOBJ.31, CoDosDateTimeToFileTime: DOS's date and time as a
 * FILETIME.
 * @param date DOS's date
 * @param time DOS's time
 * @param ft receives the FILETIME
 * @return TRUE, or FALSE when there is no such date or time, or ft is NULL
 */
BOOL API CODOSDATETIMETOFILETIME(WORD date, WORD time, FTIME FAR *ft)
{
    WORD y = date >> 9, m = (date >> 5 & 15) - 1, d = (date & 31) - 1;
    WORD h = time >> 11, min = time >> 5 & 63, s = (time & 31) * 2;
    if (!ft || m > 11 || d > 30 || h > 23 || min > 59 || s > 59 || y > 2099 - 1980)
        return FALSE;
    ft->lo = EPOCH_LO;
    ft->hi = EPOCH_HI;
    ft_add(ft, (DWORD)(days_to(y, m) + d) * 86400L + h * 3600L + min * 60L + s, PER_SECOND);
    return TRUE;
}

/**
 * @brief COMPOBJ.30, CoFileTimeToDosDateTime: a FILETIME as DOS's date and
 * time, rounded down to 2 seconds.
 * @param ft the FILETIME
 * @param date receives DOS's date
 * @param time receives DOS's time
 * @return TRUE, or FALSE for a time before 1980 or after 2099, or a NULL
 *         pointer
 */
BOOL API COFILETIMETODOSDATETIME(const FTIME FAR *ft, WORD FAR *date, WORD FAR *time)
{
    FTIME t;
    DWORD sec;
    WORD days, y, m;
    if (!ft || !date || !time || ft->hi < EPOCH_HI || (ft->hi == EPOCH_HI && ft->lo < EPOCH_LO))
        return FALSE;
    t.lo = ft->lo - EPOCH_LO;
    t.hi = ft->hi - EPOCH_HI - (ft->lo < EPOCH_LO);
    if (!ft_seconds(&t, &sec) || sec / 86400L >= days_to(2100 - 1980, 0))
        return FALSE;
    days = (WORD)(sec / 86400L);
    sec %= 86400L;
    y = (WORD)(days / 366);
    while (days_to(y + 1, 0) <= days)
        y++;
    m = 0;
    while (m < 11 && days_to(y, m + 1) <= days)
        m++;
    *date = y << 9 | m + 1 << 5 | days - days_to(y, m) + 1;
    *time = (WORD)(sec / 3600) << 11 | (WORD)(sec / 60 % 60) << 5 | (WORD)(sec % 60) / 2;
    return TRUE;
}

/**
 * @brief COMPOBJ.82, CoFileTimeNow: what DOS's clock says now.
 * @param ft receives the time
 * @return S_OK, E_INVALIDARG when ft cannot be written to, or E_FAIL when DOS's
 *         date is none
 */
HRES API COFILETIMENOW(FTIME FAR *ft)
{
    WORD w[4], sec;
    FTIME t;
    if (IsBadWritePtr(ft, sizeof *ft))
        return E_INVALIDARG;
    dos_now(w);
    sec = HIBYTE(w[3]);
    if (!CODOSDATETIMETOFILETIME((w[0] - 1980) << 9 | HIBYTE(w[1]) << 5 | LOBYTE(w[1]),
                                 (WORD)HIBYTE(w[2]) << 11 | LOBYTE(w[2]) << 5 | sec / 2, &t))
        return E_FAIL;
    /* (3.1 adds a tenth of this) */
    ft_add(&t, (sec & 1) * 100L + LOBYTE(w[3]), PER_SECOND / 100);
    *ft = t;
    return S_OK;
}

/* ---- new identifiers ----
   A time-based one (DCE's version 1): the time in 100 ns since 1582, a sequence
   number that changes with each start of the library, and a number for this
   computer, made once. The last two are kept in COMPOBJ.INI. */

static const char ini[] = "compobj.ini", section[] = "CoCreateGuid";
static const char key_node[] = "NodeId", key_seq[] = "PreviousClockSequence";
static BOOL guid_ready;
static BYTE node[6];
static WORD clock_seq;
static FTIME last_time;

/**
 * @brief Makes up the number that stands for this computer in new identifiers:
 * what differs from one computer to the next, stirred. The lowest bit of its
 * first byte says that it is no network card's. It is left in node.
 */
static void make_node(void)
{
    DWORD in[6], h = 0x811C9DC5L;
    FTIME t;
    POINT pt;
    WORD i, k;
    COFILETIMENOW((FTIME FAR *)&t);
    GetCursorPos(&pt);
    in[0] = t.lo;
    in[1] = t.hi;
    in[2] = GetTickCount();
    in[3] = GetFreeSpace(0);
    in[4] = MAKELONG(pt.x, pt.y);
    in[5] = MAKELONG(GetCurrentTask(), GetNumTasks());
    for (k = 0; k < sizeof node; k++) {
        for (i = 0; i < sizeof in; i++)
            h = (h ^ ((const BYTE FAR *)in)[i]) * 16777619L;
        h ^= h >> 15;
        node[k] = (BYTE)(h ^ k);
    }
    node[0] |= 1;
}

/**
 * @brief Gets ready for new identifiers: reads this computer's number and the
 * last sequence number from COMPOBJ.INI, makes them up when they are not there,
 * and writes the next ones back.
 */
static void guid_setup(void)
{
    char t[16];
    WORD i;
    LPSTR s = t;
    BOOL known = GetPrivateProfileString(section, key_node, "", t, sizeof t, ini) == 12;
    for (i = 0; known && i < 6; i++) {
        int a = hex_value(t[2 * i]), b = hex_value(t[2 * i + 1]);
        known = a >= 0 && b >= 0;
        node[i] = (BYTE)(a << 4 | b);
    }
    if (!known) {
        make_node();
        for (i = 0; i < 6; i++)
            s = put_hex(s, node[i]);
        *s = 0;
        WritePrivateProfileString(section, key_node, t, ini);
        clock_seq = (WORD)GetTickCount();
    } else
        clock_seq = GetPrivateProfileInt(section, key_seq, (int)GetTickCount(), ini) + 1;
    clock_seq &= 0x3FFF;
    wsprintf(t, "%u", clock_seq);
    WritePrivateProfileString(section, key_seq, t, ini);
    guid_ready = TRUE;
}

/**
 * @brief COMPOBJ.73, CoCreateGuid: a new identifier that no other has, from the
 * time, a sequence number and this computer's number.
 * @param g receives the identifier
 * @return S_OK, E_INVALIDARG when g cannot be written to, or E_FAIL before
 *         CoInitialize
 */
HRES API COCREATEGUID(GUID FAR *g)
{
    FTIME t;
    WORD i;
    if (IsBadWritePtr(g, sizeof *g))
        return E_INVALIDARG;
    if (!task_rec())
        return E_FAIL;
    if (!guid_ready)
        guid_setup();
    COFILETIMENOW(&t);
    /* from 1601 back to 15 October 1582 */
    t.lo += 0x3E42C000L;
    t.hi += 0x00146BF3L + (t.lo < 0x3E42C000L);
    /* (DOS's clock stands still for 55 ms) */
    if (t.hi < last_time.hi || (t.hi == last_time.hi && t.lo <= last_time.lo)) {
        t = last_time;
        if (!++t.lo)
            t.hi++;
    }
    last_time = t;
    g->d1 = t.lo;
    g->d2 = LOWORD(t.hi);
    g->d3 = (HIWORD(t.hi) & 0x0FFF) | 0x1000;
    g->d4[0] = (BYTE)(clock_seq >> 8 | 0x80);
    g->d4[1] = (BYTE)clock_seq;
    for (i = 0; i < 6; i++)
        g->d4[2 + i] = node[i];
    return S_OK;
}
