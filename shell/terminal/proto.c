/**
 * @file proto.c
 * @brief w16 Terminal: XMODEM (with a CRC or a checksum) and Kermit
 * (ARCHITECTURE.md 15.38), from their published descriptions, the times and
 * the offers those of Windows 3.1's Terminal.
 *
 * px_step() is given what has come and the time in milliseconds, as often
 * as there is either; it never waits.
 */
#include "proto.h"

PXSTATE px;

#define SOH 0x01
#define EOT 0x04
#define ACK 0x06
#define NAK 0x15
#define CAN 0x18
#define PAD 0x1A
#define MOSTERRORS 20

static int protocol, sending, seven;
static unsigned long since, now;        /* when the present wait began */
static int result;
static TBYTE pk[140];                   /* the packet or block coming in */
static int npk;
static TBYTE file[256];                 /* of the file: to send, or held back */
static int nfile;

static int waited(unsigned ms)
{
    return now - since >= ms;
}

static void put1(int c)
{
    TBYTE b = (TBYTE)c;
    px_send(&b, 1);
}

static void done(void) { result = PX_DONE; }

static void failed(int why)
{
    result = PX_FAILED;
    px.why = why;
}

/** @brief One more error. @return 1: too many, it is over */
static int error(int why)
{
    if (++px.retries <= MOSTERRORS)
        return 0;
    px_cancel();
    failed(why);
    return 1;
}

/* ---- XMODEM ---- */

enum { X_START, X_BLOCK, X_QUIET, X_LAST, X_READY, X_ACK, X_END };
static int xlast;                       /* X_LAST: EOT or CAN, if nothing comes behind it */
static int xstate, crc, expect, probes, first;

/** @brief CRC-16, x^16 + x^12 + x^5 + 1, from 0. */
static unsigned crc16(const TBYTE *s, int n)
{
    unsigned v = 0;
    int i;
    while (n--) {
        v ^= (unsigned)*s++ << 8;
        for (i = 0; i < 8; i++)
            v = (v & 0x8000 ? v << 1 ^ 0x1021 : v << 1) & 0xFFFF;
    }
    return v;
}

static int sum(const TBYTE *s, int n)
{
    int v = 0;
    while (n--)
        v += *s++;
    return v & 0xFF;
}

/** @brief Asks for the (first) block. */
static void x_ask(int c)
{
    put1(c);
    npk = 0;
    since = now;
}

/** @brief The block held back is written; the last one without what fills it. */
static int x_flush(int last)
{
    while (last && nfile && file[nfile - 1] == PAD)
        nfile--;
    if (nfile && !px_write(file, nfile)) {
        px_cancel();
        failed(PX_FILE);
        return 0;
    }
    px.bytes += nfile;
    nfile = 0;
    return 1;
}

/** @brief A whole block has come. */
static void x_block(void)
{
    int i, good = pk[1] + pk[2] == 0xFF
        && (crc ? crc16(pk + 3, 128) == ((unsigned)pk[131] << 8 | pk[132]) : sum(pk + 3, 128) == pk[131]);
    if (!good) {
        xstate = X_QUIET;               /* (until the line is) */
        since = now;
    } else if (pk[1] == expect) {
        if (!x_flush(0))
            return;
        for (i = 0; i < 128; i++)
            file[i] = pk[3 + i];
        nfile = 128;
        first = 0;
        expect = expect + 1 & 0xFF;
        px.retries = 0;
        xstate = X_BLOCK;
        x_ask(ACK);
    } else if (pk[1] == (expect - 1 & 0xFF) && !first)
        x_ask(ACK);                     /* (it has missed our answer) */
    else {
        px_cancel();
        failed(PX_ORDER);
    }
}

static void x_receive(const TBYTE TFAR *s, int n)
{
    for (; n && result == PX_GOING; n--, s++) {
        if (xstate == X_QUIET) {
            since = now;
            continue;
        }
        if (xstate == X_LAST) {         /* (it was a part of a block that lost its beginning) */
            xstate = X_QUIET;
            since = now;
            continue;
        }
        if (!npk) {
            if (*s == EOT || *s == CAN) {
                xlast = *s;
                xstate = X_LAST;
                since = now;
                continue;
            }
            if (*s != SOH) {
                if (xstate == X_BLOCK) {
                    xstate = X_QUIET;
                    since = now;
                }
                continue;
            }
            xstate = X_BLOCK;
        }
        pk[npk++] = *s;
        since = now;
        if (npk == (crc ? 133 : 132))
            x_block();
    }
    if (result != PX_GOING)
        return;
    switch (xstate) {
    case X_START:                       /* four times C, then ten times NAK */
        if (!waited(5000))
            break;
        if (++probes >= 14) {
            failed(PX_SILENCE);
            break;
        }
        crc = probes < 4;
        x_ask(crc ? 'C' : NAK);
        break;
    case X_BLOCK:
        if (waited(npk ? 3000 : 10000)) {
            xstate = X_QUIET;
            since = now;
        }
        break;
    case X_LAST:
        if (!waited(300))
            break;
        if (xlast == CAN)
            failed(PX_REMOTE);
        else if (x_flush(1)) {
            put1(ACK);
            done();
        }
        break;
    case X_QUIET:
        if (waited(2000) && !error(PX_ERRORS)) {
            xstate = X_BLOCK;
            x_ask(NAK);
        }
        break;
    }
}

/** @brief The block in file[] goes out (again), or what ends it all. */
static void x_out(void)
{
    TBYTE b[133];
    unsigned v;
    int i;
    since = now;
    if (!nfile) {
        put1(EOT);
        xstate = X_END;
        return;
    }
    b[0] = SOH;
    b[1] = (TBYTE)expect;
    b[2] = (TBYTE)~expect;
    for (i = 0; i < 128; i++)
        b[3 + i] = file[i];
    if (crc) {
        v = crc16(b + 3, 128);
        b[131] = (TBYTE)(v >> 8);
        b[132] = (TBYTE)v;
    } else
        b[131] = (TBYTE)sum(b + 3, 128);
    px_send(b, crc ? 133 : 132);
    xstate = X_ACK;
}

/** @brief The next block of the file. */
static void x_next(void)
{
    int n = px_read(file, 128);
    if (n < 0) {
        px_cancel();
        failed(PX_FILE);
        return;
    }
    px.bytes += n;
    for (nfile = n; nfile && nfile < 128; nfile++)
        file[nfile] = PAD;
    x_out();
}

static void x_transmit(const TBYTE TFAR *s, int n)
{
    for (; n && result == PX_GOING; n--, s++) {
        if (*s == CAN) {
            failed(PX_REMOTE);
            return;
        }
        if (xstate == X_READY) {
            if (*s == 'C' || *s == NAK) {
                crc = *s == 'C';
                expect = 1;
                x_next();
                return;                 /* (asked for more than once: the rest is the same) */
            }
        } else if (*s == ACK) {
            px.retries = 0;
            if (xstate == X_END)
                done();
            else {
                expect = expect + 1 & 0xFF;
                x_next();
            }
        } else if (*s == NAK && !error(PX_ERRORS))
            x_out();
    }
    if (result != PX_GOING)
        return;
    if (xstate == X_READY) {
        if (waited(60000))
            failed(PX_SILENCE);
    } else if (waited(10000) && !error(PX_SILENCE))
        x_out();
}

/* ---- Kermit: packets of SOH, length, number, kind, data, check, CR ---- */

#define CH(x) ((x) + 32)
#define UN(x) ((x) - 32)

static int kseq, ktype, kmax, kquote8, kctl, keol, kpad, kpadc;
static TBYTE out[100];                  /* the last packet sent, to send it again */
static int nout;
static const char *kname;
static int kend;                        /* the file has been read */
static TBYTE left[4];                   /* a character that did not fit into the last packet */
static int nleft;

static int kcheck(const TBYTE *s, int n)
{
    int v = 0;
    while (n--)
        v += *s++;
    return CH(v + ((v & 0xC0) >> 6) & 0x3F);
}

static void k_again(void)
{
    int i;
    for (i = 0; i < kpad; i++)
        put1(kpadc);
    px_send(out, nout);
    since = now;
}

/** @brief Sends a packet. */
static void k_out(int seq, int type, const TBYTE *data, int n)
{
    int i;
    out[0] = SOH;
    out[1] = (TBYTE)CH(n + 3);
    out[2] = (TBYTE)CH(seq & 63);
    out[3] = (TBYTE)type;
    for (i = 0; i < n; i++)
        out[4 + i] = data[i];
    out[4 + n] = (TBYTE)kcheck(out + 1, n + 3);
    out[5 + n] = (TBYTE)keol;
    nout = n + 6;
    k_again();
}

/** @brief What we can do: length 94, a time limit, no padding, CR, #, the
 * sign for the eighth bit, one byte of check. */
static int k_offer(TBYTE *d, int secs, int eight)
{
    d[0] = CH(94);
    d[1] = (TBYTE)CH(secs);
    d[2] = CH(0);
    d[3] = 0 ^ 64;
    d[4] = CH(13);
    d[5] = '#';
    d[6] = (TBYTE)eight;
    d[7] = '1';
    return 8;
}

/** @brief What the other side can do. @return its sign for the eighth bit, or 'Y', 'N' */
static int k_params(const TBYTE *d, int n)
{
    if (n > 0 && d[0] >= 32 + 20)
        kmax = UN(d[0]) < 94 ? UN(d[0]) : 94;
    if (n > 2 && d[2] >= 32)
        kpad = UN(d[2]);
    if (n > 3)
        kpadc = d[3] ^ 64;
    if (n > 4 && d[4] > 32)
        keol = UN(d[4]);
    if (n > 5 && d[5] > 32)
        kctl = d[5];
    return n > 6 ? d[6] : 'N';
}

static int k_sign(int c)
{
    return c > 32 && c < 63 || c > 95 && c < 127;
}

/** @brief The next data packet; at the file's end the one that says so. */
static void k_data(void)
{
    TBYTE d[94], one[4];
    int n = 0, c, k, got;
    for (k = 0; k < nleft; k++)
        d[n++] = left[k];
    nleft = 0;
    while (!kend) {
        if (nfile == 0) {
            got = px_read(file, sizeof file);
            if (got < 0) {
                px_cancel();
                failed(PX_FILE);
                return;
            }
            if (!got) {
                kend = 1;
                break;
            }
            nfile = got;
            expect = 0;                 /* (the place in file) */
        }
        c = file[expect++];
        if (expect == nfile)
            nfile = 0;
        px.bytes++;
        k = 0;
        if (kquote8 && c & 0x80) {
            one[k++] = (TBYTE)kquote8;
            c &= 0x7F;
        }
        if ((c & 0x7F) < 32 || (c & 0x7F) == 127) {
            one[k++] = '#';
            c ^= 64;
        } else if ((c & 0x7F) == '#' || kquote8 && (c & 0x7F) == kquote8)
            one[k++] = '#';
        one[k++] = (TBYTE)c;
        if (n + k > kmax - 9) {        /* (as 3.1's: not quite full) */
            for (c = 0; c < k; c++)
                left[nleft++] = one[c];
            break;
        }
        for (c = 0; c < k; c++)
            d[n++] = one[c];
    }
    ktype = n ? 'D' : 'Z';
    k_out(kseq, ktype, d, n);
}

/** @brief Data taken apart and written. @return 0: an error */
static int k_write(const TBYTE *d, int n)
{
    TBYTE b[94];
    int i, k = 0, c, high;
    for (i = 0; i < n; i++) {
        c = d[i];
        high = 0;
        if (kquote8 && c == kquote8 && i + 1 < n) {
            high = 0x80;
            c = d[++i];
        }
        if (c == kctl && i + 1 < n) {
            c = d[++i];
            if ((c & 0x7F) >= 63 && (c & 0x7F) <= 95)
                c ^= 64;
        }
        b[k++] = (TBYTE)(c | high);
    }
    px.bytes += k;
    return !k || px_write(b, k);
}

/** @brief The other side's own words, when it gives up. */
static void k_remote(const TBYTE *d, int n)
{
    int i, k = 0;
    for (i = 0; i < n && k < (int)sizeof px.text - 1; i++)
        if (d[i] >= 32)
            px.text[k++] = (char)d[i];
    px.text[k] = 0;
    failed(PX_REMOTE);
}

/** @brief A good packet while we receive. */
static void k_received(int seq, int type, const TBYTE *d, int n)
{
    TBYTE o[8];
    int c;
    if (type == 'E') {
        k_remote(d, n);
        return;
    }
    if (type == 'N' || type == 'Y')     /* (our own, back from the line) */
        return;
    if (seq == (kseq - 1 & 63) && ktype != 'R') {
        k_out(seq, 'Y', o, 0);          /* it has missed our answer */
        if (++px.retries > MOSTERRORS)
            failed(PX_ERRORS);
        return;
    }
    if (type == 'S' && (ktype == 'R' || ktype == 'S')) {
        c = k_params(d, n);
        kquote8 = k_sign(c) ? c : c == 'Y' && seven ? '&' : 0;
        kseq = seq;
        ktype = 'S';
        k_out(seq, 'Y', o, k_offer(o, 13, k_sign(c) ? 'Y' : kquote8 ? '&' : 'N'));
    } else if (seq != kseq) {
        px_cancel();
        failed(PX_ORDER);
        return;
    } else {
        if (type == 'D') {
            if (!k_write(d, n)) {
                px_cancel();
                failed(PX_FILE);
                return;
            }
        } else if (type == 'F' && ktype == 'Z') {
            px_cancel();                /* (one file at a time) */
            done();
            return;
        } else if (type != 'F' && type != 'Z' && type != 'B' && type != 'X' && type != 'A') {
            px_cancel();
            failed(PX_ORDER);
            return;
        }
        ktype = type;
        k_out(seq, 'Y', o, 0);
        if (type == 'B') {
            done();
            return;
        }
    }
    kseq = seq + 1 & 63;
    px.retries = 0;
}

/** @brief A good packet while we send. */
static void k_answered(int seq, int type, const TBYTE *d, int n)
{
    TBYTE o[8];
    int c;
    if (type == 'E') {
        k_remote(d, n);
        return;
    }
    if (type == 'N') {
        if (seq != (kseq + 1 & 63)) {   /* (it wants the next one: this one is there) */
            if (seq == kseq && !error(PX_ERRORS))
                k_again();
            return;
        }
        n = 0;
    } else if (type != 'Y' || seq != kseq)
        return;
    px.retries = 0;
    if (ktype == 'S') {
        if (type == 'N')
            return;
        c = k_params(d, n);
        kquote8 = seven ? (k_sign(c) ? c : c == 'Y' ? '&' : 0) : k_sign(c) ? c : 0;
    }
    kseq = kseq + 1 & 63;
    switch (ktype) {
    case 'S':
        ktype = 'F';
        for (c = 0; kname[c] && c < 60; c++)
            ;
        k_out(kseq, 'F', (const TBYTE *)kname, c);
        break;
    case 'D':
        if (type == 'Y' && n && (d[0] == 'X' || d[0] == 'Z')) { /* (it has had enough) */
            ktype = 'Z';
            k_out(kseq, 'Z', (const TBYTE *)"D", 1);
            break;
        }
    case 'F':
        k_data();
        break;
    case 'Z':
        ktype = 'B';
        k_out(kseq, 'B', o, 0);
        break;
    case 'B':
        done();
        break;
    }
}

static void k_step(const TBYTE TFAR *s, int n)
{
    TBYTE o[1];
    int c;
    for (; n && result == PX_GOING; n--, s++) {
        c = *s;
        if (seven)
            c &= 0x7F;
        if (c == SOH) {
            npk = 0;
            pk[npk++] = SOH;
            continue;
        }
        if (!npk)
            continue;
        pk[npk++] = (TBYTE)c;
        if (npk == 2 && (c < CH(3) || c > CH(94))) {
            npk = 0;
            continue;
        }
        if (npk < 2 || npk < UN(pk[1]) + 2)
            continue;
        c = npk;
        npk = 0;
        if (kcheck(pk + 1, c - 2) != pk[c - 1]) {
            if (!error(PX_ERRORS) && !sending)
                k_out(kseq, 'N', o, 0);
            continue;
        }
        if (sending)
            k_answered(UN(pk[2]) & 63, pk[3], pk + 4, c - 5);
        else
            k_received(UN(pk[2]) & 63, pk[3], pk + 4, c - 5);
        since = now;
    }
    if (result != PX_GOING || !waited(sending ? 8000 : 13000))
        return;
    npk = 0;
    if (error(PX_SILENCE))
        return;
    if (sending)
        k_again();
    else
        k_out(kseq, 'N', o, 0);
}

/* ---- both ---- */

/**
 * @brief Begins.
 * @param proto PX_XMODEM or PX_KERMIT
 * @param send 1 to send, 0 to receive
 * @param name the file's name, for the other side
 * @param sevenbits the line has no eighth bit (Kermit gets round that)
 * @param t the time, milliseconds
 */
void px_begin(int proto, int send, const char *name, int sevenbits, unsigned long t)
{
    TBYTE o[8];
    protocol = proto;
    sending = send;
    seven = sevenbits;
    since = now = t;
    result = PX_GOING;
    px.why = px.retries = 0;
    px.bytes = 0;
    px.text[0] = 0;
    npk = nfile = 0;
    if (proto == PX_XMODEM) {
        crc = first = 1;
        expect = 1;
        probes = 0;
        xstate = send ? X_READY : X_START;
        if (!send)
            x_ask('C');
        return;
    }
    kseq = kend = kquote8 = kpad = kpadc = nleft = 0;
    kmax = 80;
    kctl = '#';
    keol = 13;
    kname = name;
    ktype = 'R';
    if (send) {
        ktype = 'S';
        k_out(0, 'S', o, k_offer(o, 8, sevenbits ? '&' : 'Y'));
    }
}

/**
 * @brief Goes on.
 * @param s what has come, n bytes (also none)
 * @param t the time, milliseconds
 * @return PX_GOING, PX_DONE or PX_FAILED (px.why)
 */
int px_step(const TBYTE TFAR *s, int n, unsigned long t)
{
    now = t;
    if (result != PX_GOING)
        return result;
    if (protocol == PX_KERMIT)
        k_step(s, n);
    else if (sending)
        x_transmit(s, n);
    else
        x_receive(s, n);
    return result;
}

/** @brief The other side is told that it is over. */
void px_cancel(void)
{
    static const TBYTE end[10] = { CAN, CAN, CAN, CAN, CAN, 8, 8, 8, 8, 8 };
    static const TBYTE why[] = "Cancelled";
    if (protocol == PX_KERMIT)
        k_out(kseq, 'E', why, sizeof why - 1);
    else
        px_send(end, sizeof end);
}
