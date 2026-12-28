/**
 * @file comm.c
 * @brief The communications functions (USER.200-215, 245: OpenComm ...
 *        FlushComm, EnableCommNotification) over the communications driver,
 *        COMM.DRV (its interface: the Windows 3.1 DDK; w16's driver and how
 *        it was measured: drivers/comm/README.md).
 *
 * Everything here is as Windows 3.1's USER does it, observed with probe
 * CM2 (tests/apps/cm2.c, run by tests/commusr.sh) and COMMREC
 * (tests/apps/commrec.c), a recording stand-in in front of the driver
 * that logs every call USER makes to it (its arguments' values only):
 *   - which driver entry each function calls, with what: most pass their
 *     arguments straight on, the application's pointers included
 *     (GetCommError's COMSTAT, SetCommState's DCB, ReadComm's and
 *     WriteComm's buffers); ReadComm and WriteComm call the driver's
 *     ReadCommString and CommWriteString (ordinals 20 and 19, which USER
 *     finds at run time), EnableCommNotification its ordinal 100;
 *   - what USER checks itself: an id below 0 (every function fails
 *     without a call: -1, or 0 for GetCommError, GetCommEventMask and
 *     EnableCommNotification, a null pointer for SetCommEventMask);
 *     a port it has not opened (GetCommState and SetCommState IE_NOPEN,
 *     ReadComm 0, WriteComm, CloseComm and UngetCommChar -1; the others
 *     go to the driver, which answers for itself); a window handle that
 *     is no window (EnableCommNotification 0);
 *   - OpenComm: the names COM1-COM9, AUX, LPT1-LPT3 and PRN, any case,
 *     with or without a colon and nothing else (IE_BADID, no call); a
 *     port open already IE_OPEN; for a COM port, either queue size 0
 *     IE_MEMORY; then setque (its result not looked at) and inicom with
 *     a DCB of USER's own on the stack: 9600 baud, 7 data bits, even
 *     parity, 1 stop bit, binary, XON 11h, XOFF 13h, both limits 10,
 *     everything else 0, whatever WIN.INI [ports] says (a parallel
 *     port's: the Id, the rest left as it was on USER's stack); inicom's
 *     error is the result, else the id (COM n is n - 1, LPT n 80h + n - 1);
 *     an LPT port gets no queues;
 *   - CloseComm: trmcom, its result;
 *   - GetCommState: getdcb, the 25 bytes copied;
 *   - WriteComm: CommWriteString's count, negative when not all of it
 *     went (20 asked, 12 taken: -12);
 *   - ReadComm: a byte put back (UngetCommChar, one at a time) goes into
 *     the buffer's first byte and ReadCommString reads the full count
 *     after it, and the result is ReadCommString's (so the buffer gets
 *     one byte more than asked for, and the byte put back is not
 *     counted: 3.1's own); 0 bytes asked: 0, no call; FlushComm leaves a
 *     byte put back alone;
 *   - BuildCommDCB: no driver call (its own comment below).
 * Not known: what 3.1 does with a port still open when its task ends
 * (here nothing; the queues are USER's, GMEM_SHARE, so the driver never
 * writes into freed memory).
 */
#include "user.h"

/* COMM.DRV's entries 1-15, imported */
extern int FAR PASCAL C_INICOM(BYTE FAR *dcb);
extern int FAR PASCAL C_SETCOM(const BYTE FAR *dcb);
extern int FAR PASCAL C_SETQUE(int cid, BYTE FAR *qdb);
extern int FAR PASCAL C_RECCOM(int cid);
extern int FAR PASCAL C_SNDCOM(int cid, int ch);
extern int FAR PASCAL C_CTX(int cid, int ch);
extern int FAR PASCAL C_TRMCOM(int cid);
extern int FAR PASCAL C_STACOM(int cid, COMSTAT FAR *cs);
extern LONG FAR PASCAL C_CEXTFCN(int cid, int fcn);
extern int FAR PASCAL C_CFLUSH(int cid, int q);
extern UINT FAR * FAR PASCAL C_CEVT(int cid, UINT mask);
extern UINT FAR PASCAL C_CEVTGET(int cid, UINT mask);
extern int FAR PASCAL C_CSETBRK(int cid);
extern int FAR PASCAL C_CCLRBRK(int cid);
extern BYTE FAR * FAR PASCAL C_GETDCB(int cid);

/** Its entries that are looked up at run time, as 3.1's USER does. */
#define ORD_WRITESTRING 19      /* CommWriteString */
#define ORD_READSTRING  20      /* ReadCommString */
#define ORD_NOTIFY      100     /* EnableNotification */
typedef int (FAR PASCAL *STRFN)(int, LPSTR, int);
typedef BOOL (FAR PASCAL *NOTEFN)(int, HWND, int, int);

/** The ports: COM1-COM9 are ids 0-8, LPT1-LPT3 80h-82h. */
#define NCOM     9
#define NLPT     3
#define LPT_ID   0x80

/** The queue block given to setque (DDK: QInAddr, QInSize, QOutAddr,
 *  QOutSize, then the driver's own counts and places). */
#pragma pack(push, 1)
typedef struct {
    LPSTR in;
    WORD  insize;
    LPSTR out;
    WORD  outsize;
    WORD  drv[6];
} QDB;
#pragma pack(pop)

/** The driver's structures have these sizes (does not compile otherwise). */
typedef char check_dcb[sizeof(DCB) == 25 ? 1 : -1];
typedef char check_qdb[sizeof(QDB) == 24 ? 1 : -1];

/** A port. */
typedef struct {
    BYTE    open;
    BYTE    ungot;              /* a byte put back */
    char    ungotc;
    HGLOBAL hin, hout;          /* the queues; 0 for an LPT port */
    QDB     qdb;
} PORT;

static PORT ports[NCOM + NLPT];
static STRFN pWriteString, pReadString;
static NOTEFN pNotify;

/** @brief Finds the driver's entries that are not imported, once. */
static void lookup(void)
{
    static BYTE looked;
    HMODULE m;
    if (looked)
        return;
    looked = 1;
    m = GetModuleHandle("COMM");
    if (m) {
        pWriteString = (STRFN)GetProcAddress(m, MAKEINTRESOURCE(ORD_WRITESTRING));
        pReadString = (STRFN)GetProcAddress(m, MAKEINTRESOURCE(ORD_READSTRING));
        pNotify = (NOTEFN)GetProcAddress(m, MAKEINTRESOURCE(ORD_NOTIFY));
    }
}

/** @brief An id's port. @param cid the id @return it; NULL for a bad id */
static PORT *port_of(int cid)
{
    if (cid >= 0 && cid < NCOM)
        return &ports[cid];
    if (cid >= LPT_ID && cid < LPT_ID + NLPT)
        return &ports[NCOM + cid - LPT_ID];
    return NULL;
}

/** @brief An open port. @param cid its id @return it; NULL if it isn't open */
static PORT *open_port(int cid)
{
    PORT *p = port_of(cid);
    return p && p->open ? p : NULL;
}

/* ---- port names ---- */

/** @brief An ASCII letter's capital; any other character as it is. */
static char up(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
}

/** @brief Whether s starts with the word w. @param w it, in capitals */
static BOOL starts(LPCSTR s, const char *w)
{
    while (*w)
        if (up(*s++) != *w++)
            return FALSE;
    return TRUE;
}

/**
 * @brief Reads a port's name: COMn (1-9) and AUX (COM1), LPTn (1-3) and PRN
 *        (LPT1).
 * @param s   the text it starts
 * @param len receives its length
 * @return the port's id; -1 for no name
 */
static int port_name(LPCSTR s, int *len)
{
    *len = 4;
    if (starts(s, "COM") && s[3] >= '1' && s[3] < '1' + NCOM)
        return s[3] - '1';
    if (starts(s, "LPT") && s[3] >= '1' && s[3] < '1' + NLPT)
        return LPT_ID + s[3] - '1';
    *len = 3;
    if (starts(s, "AUX"))
        return 0;
    if (starts(s, "PRN"))
        return LPT_ID;
    return -1;
}

/* ---- opening and closing ---- */

/**
 * @brief Sets a cleared DCB's rate and what goes with it in OpenComm and
 *        BuildCommDCB: binary, XON 11h, XOFF 13h, limits 10.
 */
static void dcb_defaults(DCB FAR *d, UINT rate)
{
    d->BaudRate = rate;
    d->fBinary = 1;
    d->XonChar = 0x11;
    d->XoffChar = 0x13;
    d->XonLim = d->XoffLim = 10;
}

/** @brief Frees a port's queues, if it has any. */
static void free_queues(PORT *p)
{
    if (p->hin)
        GlobalFree(p->hin);
    if (p->hout)
        GlobalFree(p->hout);
    p->hin = p->hout = 0;
}

/**
 * @brief Makes a COM port's queues and gives them to the driver.
 * @param p   the port
 * @param id  its id
 * @param in  the receive queue's size
 * @param out the transmit queue's size
 * @return FALSE if a size is 0 or there is no memory
 */
static BOOL make_queues(PORT *p, int id, UINT in, UINT out)
{
    if (!in || !out)
        return FALSE;
    p->hin = GlobalAlloc(GMEM_FIXED | GMEM_SHARE, in);
    p->hout = p->hin ? GlobalAlloc(GMEM_FIXED | GMEM_SHARE, out) : 0;
    if (!p->hout) {
        free_queues(p);
        return FALSE;
    }
    fmemset(&p->qdb, 0, sizeof p->qdb);
    p->qdb.in = (LPSTR)GlobalLock(p->hin);
    p->qdb.insize = in;
    p->qdb.out = (LPSTR)GlobalLock(p->hout);
    p->qdb.outsize = out;
    C_SETQUE(id, (BYTE FAR *)&p->qdb);
    return TRUE;
}

/**
 * @brief USER.200.
 * @param name the port's name, with or without a colon
 * @param in   the receive queue's size (a COM port's)
 * @param out  the transmit queue's size (a COM port's)
 * @return its id; -1 for a bad pointer (3.1, US27), or an IE_ error
 */
int WINAPI OpenComm(LPCSTR name, UINT in, UINT out)
{
    DCB dcb;
    int len, id, r;
    PORT *p;
    if (GP_BAD(name))
        return -1;
    id = port_name(name, &len);
    if (id < 0)
        return IE_BADID;
    name += len;
    if (*name == ':')
        name++;
    if (*name)
        return IE_BADID;
    p = port_of(id);
    if (p->open)
        return IE_OPEN;
    /* a parallel port's DCB: only its Id (3.1's has whatever its stack held
       after the Id; w16's is zeros) */
    fmemset(&dcb, 0, sizeof dcb);
    dcb.Id = (BYTE)id;
    if (id < LPT_ID) {
        if (!make_queues(p, id, in, out))
            return IE_MEMORY;
        dcb_defaults(&dcb, 9600);
        dcb.ByteSize = 7;
        dcb.Parity = EVENPARITY;
        dcb.StopBits = ONESTOPBIT;
    }
    r = C_INICOM((BYTE FAR *)&dcb);
    if (r < 0) {
        free_queues(p);
        return r;
    }
    p->open = 1;
    p->ungot = 0;
    return id;
}

/** @brief USER.207. @return the driver's answer; -1 if cid isn't open */
int WINAPI CloseComm(int cid)
{
    PORT *p = open_port(cid);
    int r;
    if (!p)
        return -1;
    r = C_TRMCOM(cid);
    free_queues(p);
    p->open = 0;
    p->ungot = 0;
    return r;
}

/* ---- state ---- */

/**
 * @brief USER.202.
 * @param cid the port
 * @param dcb receives the driver's DCB
 * @return 0; -1 or IE_NOPEN on failure
 */
int WINAPI GetCommState(int cid, DCB FAR *dcb)
{
    BYTE FAR *d;
    if (cid < 0)
        return -1;
    if (!open_port(cid))
        return IE_NOPEN;
    d = C_GETDCB(cid);
    if (!d)
        return -1;
    fmemcpy(dcb, d, sizeof *dcb);
    return 0;
}

/** @brief USER.201. @param dcb the port's id and its settings @return the
 *         driver's answer; IE_NOPEN if the port isn't open */
int WINAPI SetCommState(const DCB FAR *dcb)
{
    return open_port(dcb->Id) ? C_SETCOM((const BYTE FAR *)dcb) : IE_NOPEN;
}

/**
 * @brief USER.203.
 *
 * A byte put back counts in the receive queue (CM2: 55 after 54 and
 * UngetCommChar).
 * @param cid the port
 * @param cs  receives the queues' state; may be NULL
 * @return the driver's error bits; 0 for an id below 0
 */
int WINAPI GetCommError(int cid, COMSTAT FAR *cs)
{
    PORT *p;
    int r;
    if (cid < 0)
        return 0;
    r = C_STACOM(cid, cs);
    if (cs && (p = open_port(cid)) != NULL && p->ungot)
        cs->cbInQue++;
    return r;
}

/* ---- reading and writing ---- */

/**
 * @brief Reads with the driver's ReadCommString, or byte by byte if it has
 *        none.
 * @return how many bytes were read, or the driver's answer
 */
static int read_string(int cid, LPSTR buf, int n)
{
    int k, c;
    lookup();
    if (pReadString)
        return pReadString(cid, buf, n);
    for (k = 0; k < n && (c = C_RECCOM(cid)) >= 0; k++)
        buf[k] = (char)c;
    return k;
}

/**
 * @brief Writes with the driver's CommWriteString, or byte by byte if it has
 *        none.
 * @return how many bytes were taken
 */
static int write_string(int cid, LPCSTR buf, int n)
{
    int k;
    lookup();
    if (pWriteString)
        return pWriteString(cid, (LPSTR)buf, n);
    for (k = 0; k < n && !C_SNDCOM(cid, (BYTE)buf[k]); k++)
        ;
    return k;
}

/**
 * @brief USER.204.
 * @param cid the port
 * @param buf receives the bytes: one more than n after UngetCommChar (3.1's
 *            own, see the top)
 * @param n   how many at most
 * @return how many came, without the one put back; -1 for an id below 0
 */
int WINAPI ReadComm(int cid, void FAR *buf, int n)
{
    PORT *p = open_port(cid);
    LPSTR b = (LPSTR)buf;
    if (cid < 0)
        return -1;
    if (!p || !n)
        return 0;
    if (p->ungot) {
        p->ungot = 0;
        *b++ = p->ungotc;
    }
    return read_string(cid, b, n);
}

/** @brief USER.205. @return n; what went, negative, if not all did; -1 if cid
 *         isn't open */
int WINAPI WriteComm(int cid, const void FAR *buf, int n)
{
    int r;
    if (!open_port(cid))
        return -1;
    r = write_string(cid, (LPCSTR)buf, n);
    return r == n ? r : -r;
}

/** @brief USER.206. @return the driver's answer; -1 for an id below 0 */
int WINAPI TransmitCommChar(int cid, char c)
{
    return cid < 0 ? -1 : C_CTX(cid, (BYTE)c);
}

/** @brief USER.212. @return 0; -1 if cid isn't open or a byte is back
 *         already */
int WINAPI UngetCommChar(int cid, char c)
{
    PORT *p = open_port(cid);
    if (!p || p->ungot)
        return -1;
    p->ungot = 1;
    p->ungotc = c;
    return 0;
}

/* ---- passed straight on, but for an id below 0 ---- */

/** @brief USER.208. @return the driver's event word; NULL for an id below 0 */
UINT FAR * WINAPI SetCommEventMask(int cid, UINT mask)
{
    return cid < 0 ? NULL : C_CEVT(cid, mask);
}

/** @brief USER.209. @return the events; 0 for an id below 0 */
UINT WINAPI GetCommEventMask(int cid, int mask)
{
    return cid < 0 ? 0 : C_CEVTGET(cid, mask);
}

/** @brief USER.210. @return the driver's answer; -1 for an id below 0 */
int WINAPI SetCommBreak(int cid)
{
    return cid < 0 ? -1 : C_CSETBRK(cid);
}

/** @brief USER.211. @return the driver's answer; -1 for an id below 0 */
int WINAPI ClearCommBreak(int cid)
{
    return cid < 0 ? -1 : C_CCLRBRK(cid);
}

/** @brief USER.214. @return the driver's answer; -1 for an id below 0 */
LONG WINAPI EscapeCommFunction(int cid, int fcn)
{
    return cid < 0 ? -1L : C_CEXTFCN(cid, fcn);
}

/** @brief USER.215. @param q the queue: 0 transmit, 1 receive @return the
 *         driver's answer; -1 for an id below 0 */
int WINAPI FlushComm(int cid, int q)
{
    return cid < 0 ? -1 : C_CFLUSH(cid, q);
}

/**
 * @brief USER.245.
 * @param cid the port
 * @param h   the window for WM_COMMNOTIFY, 0 for none
 * @param in  the receive queue's threshold
 * @param out the transmit queue's
 * @return the driver's answer; FALSE for a bad id or window, or a driver
 *         without it
 */
BOOL WINAPI EnableCommNotification(int cid, HWND h, int in, int out)
{
    if (cid < 0 || (h && !IsWindow(h)))
        return FALSE;
    lookup();
    return pNotify ? pNotify(cid, h, in, out) : FALSE;
}

/* ---- BuildCommDCB ---- */

/** The fields after the rate, by their place in the string; and a field
 *  that fails when it would be stored. */
enum { F_BAD = -1, F_NONE = 0, F_PARITY = 2, F_BITS, F_STOP, F_RETRY };

/** @brief The rate a string's first two characters name; 0 for none. */
static UINT baud_of(LPCSTR s)
{
    static const struct { char a, b; WORD rate; } r[] = {
        { '1', '1', 110 }, { '1', '5', 150 }, { '3', '0', 300 }, { '6', '0', 600 },
        { '1', '2', 1200 }, { '2', '4', 2400 }, { '4', '8', 4800 }, { '9', '6', 9600 },
        { '1', '9', 19200 }
    };
    int i;
    for (i = 0; i < (int)(sizeof r / sizeof r[0]); i++)
        if (s[0] == r[i].a && s[1] == r[i].b)
            return r[i].rate;
    return 0;
}

/** @brief Where s's blanks end. */
static LPCSTR skip_blanks(LPCSTR s)
{
    while (*s == ' ')
        s++;
    return s;
}

/** @brief The next ',', blank or end from s on. */
static LPCSTR skip_value(LPCSTR s)
{
    while (*s && *s != ',' && *s != ' ')
        s++;
    return s;
}

/**
 * @brief Reads a field.
 * @param field which: F_PARITY to F_RETRY
 * @param c     its first character; ',' for an empty one, which is MODE's
 *              default
 * @param val   receives its value (F_RETRY has none)
 * @return field, or F_BAD for a bad value
 */
static int read_field(int field, char c, BYTE *val)
{
    const char *parity = "NOEMS";
    BYTE i;
    c = up(c);
    switch (field) {
    case F_PARITY:
        if (c == ',')
            c = 'E';
        for (i = 0; parity[i]; i++)
            if (parity[i] == c) {
                *val = i;
                return field;
            }
        return F_BAD;
    case F_BITS:
        if (c == ',')
            c = '7';
        *val = (BYTE)(c - '0');
        return c == '7' || c == '8' ? field : F_BAD;
    case F_STOP:
        if (c == ',')
            c = '1';
        *val = c == '2' ? TWOSTOPBITS : ONESTOPBIT;
        return c == '1' || c == '2' ? field : F_BAD;
    }
    return c == 'P' ? field : F_BAD;
}

/**
 * @brief Stores a field read_field read.
 * @param d     the DCB
 * @param field read_field's answer, or F_NONE for no field yet
 * @param val   its value
 * @return FALSE for F_BAD
 */
static BOOL store_field(DCB FAR *d, int field, BYTE val)
{
    switch (field) {
    case F_BAD:
        return FALSE;
    case F_PARITY:
        d->Parity = val;
        break;
    case F_BITS:
        d->ByteSize = val;
        break;
    case F_STOP:
        d->StopBits = val;
        break;
    case F_RETRY:
        d->RlsTimeout = d->CtsTimeout = d->DsrTimeout = 0xFFFF;
        break;
    }
    return TRUE;
}

/**
 * @brief USER.213: a DCB from a device-control string as DOS's MODE takes it.
 *
 * Measured with CM2 (part B, about 170 strings) on Windows 3.1:
 * - the DCB is cleared first; then a port name at the very start: COMn
 *   (1-9) or AUX, then ':' or a blank (nothing else, not even the end);
 *   LPTn (1-3) or PRN, and that is all (success, the Id set, the rest of
 *   the string not read). No port: -1, the DCB all zeros; a COM port's
 *   Id is set even when what follows fails;
 * - the rate, after blanks: its first two characters name it (11 110,
 *   15 150, 30 300, 60 600, 12 1200, 24 2400, 48 4800, 96 9600, 19
 *   19200; so 115200 is 110, and 38400, 14 or a single digit fail with
 *   only the Id set); with it the fields OpenComm's DCB has (binary,
 *   XON/XOFF, the limits);
 * - then up to four more fields, each after a ',' or a blank and any
 *   blanks: parity (n e o m s, any case: 0-4), data bits (7, 8), stop
 *   bits (1, 2: 1.5 is 1), and 'p' (any case: the three time-outs
 *   FFFFh, MODE's retry). Of each field only its first character
 *   counts, the rest up to the next ',' or blank is passed over. An
 *   empty field (a ',' straight away) means MODE's default: even
 *   parity, 7 data bits, 1 stop bit; an empty fifth field fails;
 * - a field's value is stored only when the string goes on after it: a
 *   ',' or blank with nothing after it drops it ("9600,n,8," leaves the
 *   data bits 0, "...,p," no time-outs), the end of the string straight
 *   after it keeps it; a bad value fails then (-1, what was stored before
 *   it kept); after the fifth field nothing more is read.
 * @param s the string
 * @param d receives the DCB
 * @return 0; -1 for a bad string
 */
int WINAPI BuildCommDCB(LPCSTR s, DCB FAR *d)
{
    int id, len, field, have = F_NONE;
    UINT rate;
    BYTE val = 0;
    fmemset(d, 0, sizeof *d);
    id = port_name(s, &len);
    if (id < 0)
        return -1;
    d->Id = (BYTE)id;
    if (id >= LPT_ID)
        return 0;
    s += len;
    if (*s != ':' && *s != ' ')
        return -1;
    s = skip_blanks(s + 1);
    if (!*s || (rate = baud_of(s)) == 0)
        return -1;
    dcb_defaults(d, rate);
    s = skip_value(s + 2);
    for (field = F_PARITY; *s; field++) {
        s = skip_blanks(s + 1);         /* past the ',' or blank */
        if (!*s)
            return 0;                   /* nothing after it: value dropped */
        if (!store_field(d, have, val))
            return -1;
        if (field > F_RETRY)
            return 0;                   /* the rest is not read */
        have = read_field(field, *s, &val);
        s = skip_value(s);
    }
    /* the end straight after a value: kept */
    return store_field(d, have, val) ? 0 : -1;
}
