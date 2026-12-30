/**
 * @file pipe.c
 * @brief NETFULL.EXE: named pipes (INT 21h AX=5F32h to 5F3Ch), remote functions
 * by descriptors (5F3Fh), printers' settings (AX=5E02h to 5E05h) and services
 * (5F41h, 5F42h), as VREDIR.386 and IFSMGR.386 have them (ARCHITECTURE.md
 * 12.29, 12.52).
 */
#include <dos.h>
#include <i86.h>
#include <string.h>
#include "rdr.h"

#define W(p) (*(u16 far *)(p))
#define D(p) (*(u32 far *)(p))

/* ---- pipes ---- */

/** @brief An open pipe's functions. The state that its server gave is where a file has its size. */
static int by_handle(struct regs far *g, u8 al)
{
    static struct trans t;
    static u16 setup[2], par[3];
    u8 far *f = file_of_handle(g->bx);
    struct conn *c = f ? conn_of_file(f) : 0;
    int e;
    if (!c) return E_HANDLE;
    if (c->kind != 1) return E_FUNCTION;
    memset(&t, 0, sizeof t);
    memset(par, 0, sizeof par);
    t.name = "\\PIPE\\";
    t.setup = setup;
    setup[1] = file_number(f);
    t.ms = 0xFFFFFFFF;
    switch (al) {
    case 0x33: g->ax = file_state(f)[0]; return -1;
    case 0x34:
        setup[0] = 1;
        par[0] = g->cx;
        t.par = (u8 far *)par;
        t.npar = 2;
        if (!(e = smb_trans(c, &t))) file_state(f)[0] = file_state(f)[0] & 0x7EFF | g->cx & 0x8100;
        return e;
    case 0x32:
        setup[0] = 0x22;
        par[0] = g->dx;
        t.par = (u8 far *)par;
        t.npar = 2;
        t.rdat = MK_FP(g->ds, g->si);
        t.maxdat = g->cx;
        return smb_trans(c, &t);
    case 0x35:
        setup[0] = 0x23;
        t.rpar = (u8 far *)par;
        t.maxpar = 6;
        t.rdat = MK_FP(g->ds, g->si);
        t.maxdat = g->cx;
        if ((e = smb_trans(c, &t)) != 0 && e != E_MORE) return e;
        g->bx = t.maxdat;
        g->cx = par[0];
        g->dx = par[1];
        g->si = 0;
        g->di = par[2];
        return 0;
    case 0x36:
        setup[0] = 0x26;
        t.data = MK_FP(g->ds, g->si);
        t.ndata = g->cx;
        t.rdat = MK_FP(g->es, g->di);
        t.maxdat = g->dx;
        e = smb_trans(c, &t);
        if (!e || e == E_MORE) g->cx = t.maxdat;
        return e;
    case 0x3B: case 0x3C:               /* how long it collects what is written: it never does, but the numbers are kept */
        {
            u8 far *b = MK_FP(g->ds, g->dx);
            static u32 time;
            static u16 size;
            if (g->si != 1 || g->cx < 6) return 124;
            if (al == 0x3B) { time = D(b); size = W(b + 4); }
            else { D(b) = time; W(b + 4) = size; }
            return 0;
        }
    }
    return E_FUNCTION;
}

/** @brief A pipe by its name: waited for (5F38h), or opened, asked and closed in one (5F37h) */
static int by_name(struct regs far *g, u8 al)
{
    static struct trans t;
    static u16 setup[2];
    static char path[64];
    u8 far *d = MK_FP(g->ds, g->si);
    struct conn *c;
    int e, made;
    if (!(c = conn_of_text(al == 0x37 ? *(char far * far *)(d + 20) : MK_FP(g->ds, g->dx), path, sizeof path, &made))) return last_error;
    memset(&t, 0, sizeof t);
    t.name = path;
    t.setup = setup;
    setup[1] = 0;
    if (al == 0x38) {
        setup[0] = 0x53;
        t.ms = (u32)g->bx << 16 | g->cx;
    } else {
        setup[0] = 0x54;
        t.ms = D(d);
        t.rdat = *(u8 far * far *)(d + 10);
        t.maxdat = W(d + 8);
        t.data = *(u8 far * far *)(d + 16);
        t.ndata = W(d + 14);
    }
    e = smb_trans(c, &t);
    if (al == 0x37) {
        if (e && e != E_MORE) t.maxdat = 0;
        g->cx = t.maxdat;
        if (D(d + 4)) W(*(u16 far * far *)(d + 4)) = t.maxdat;
    }
    if (made) conn_delete(c, 1);
    return e;
}

/* ---- remote functions by descriptors ---- */

/** @brief The next letter of a descriptor and the number after it (1 without one). @return 0 at the end */
static int letter(const char far * far *d, u16 *n)
{
    int ch = **d;
    if (!ch) return 0;
    ++*d;
    for (*n = 0; **d >= '0' && **d <= '9'; ++*d) *n = *n * 10 + (**d - '0');
    if (!*n) *n = 1;
    return ch;
}

static u16 field(int ch, u16 n)
{
    return ch == 'B' ? n : ch == 'W' ? 2 * n : ch == 'D' ? 4 * n : ch == 'N' ? 2 : ch == 'z' || ch == 'l' || ch == 'b' || ch == 'O' ? 4 : 0;
}

/** @brief One structure of an answer: its texts' places become far addresses. @return is it all there? */
static int fix(u8 far *b, u16 have, u16 *at, const char far *d, u16 convert, u16 *more)
{
    u16 n, size, v;
    int ch;
    while ((ch = letter(&d, &n)) != 0) {
        size = field(ch, n);
        if (!size || *at + size > have) return 0;
        if (ch == 'N') *more = W(b + *at);
        else if ((ch == 'z' || ch == 'l' || ch == 'b') && D(b + *at)) {
            v = W(b + *at) - convert;
            D(b + *at) = v < have ? (u32)(b + v) : 0;
        }
        *at += size;
    }
    return 1;
}

/** @brief A structure to send: as it is, its texts after it. @return its length with them, 0: too long */
static u16 pack_data(u8 *out, const u8 far *in, u16 n, const char far *d, u16 room)
{
    u16 at = 0, end = n, k, size, l;
    int ch;
    if (n > room) return 0;
    _fmemcpy(out, in, n);
    while ((ch = letter(&d, &k)) != 0 && (size = field(ch, k)) != 0 && at + size <= n) {
        if (ch == 'z' && D(in + at)) {
            const char far *t = *(char far * far *)(in + at);
            l = _fstrlen(t) + 1;
            if (end + l > room) return 0;
            _fmemcpy(out + end, t, l);
            D(out + at) = end;
            end += l;
        }
        at += size;
    }
    return end;
}

#define PARMS 0x168
#define SENT  400

/** @brief 5F3Fh: CX the function; DS:BX where its parameters begin, downwards, as a Pascal call pushes
 * them, the computer's name first; ES:SI what they are, ES:DI what the data is, ES:DX its further structures */
static int remote_function(struct regs far *g)
{
    static struct trans t;
    static u8 out[PARMS], sent[SENT], answer[64];
    static char server[24];
    u8 far *args = MK_FP(g->ds, g->bx), far *at, far *send = 0, far *a;
    const char far *pd = MK_FP(g->es, g->si), far *dd = MK_FP(g->es, g->di), far *ad = MK_FP(g->es, g->dx), far *d, far *z;
    u16 n, i, v, np = 2, ndata = 0, room = 0, back = 4, count = 1, status, convert;
    int e = 0, ch, unknown = 0, more = 0, made;
    struct conn *c;
    if (!get_name(server, *(char far * far *)args, 18) || server[0] != '\\' || server[1] != '\\' || !server[2] || strlen(server) > 17) return E_NOPATH;
    if (_fstrlen(pd) + _fstrlen(dd) + 4 > PARMS) return 2140;
    memset(&t, 0, sizeof t);
    W(out) = g->cx;
    _fstrcpy(out + np, pd);
    np += _fstrlen(pd) + 1;
    _fstrcpy(out + np, dd);
    np += _fstrlen(dd) + 1;
    for (d = pd, at = args; !e && (ch = letter(&d, &n)) != 0; ) {
        if (np + 8 + (ch == 'b' ? n : 0) > PARMS) return 2140;
        switch (ch) {
        case 'W': case 'P': case 'L':
            at -= 2;
            W(out + np) = W(at);
            np += 2;
            if (ch == 'L') room = W(at);
            break;
        case 'T': at -= 2; ndata = W(at); break;
        case 'D': at -= 4; D(out + np) = D(at); np += 4; break;
        case 'z':
            at -= 4;
            z = *(char far * far *)at;
            v = z ? _fstrlen(z) + 1 : 1;
            if (np + v > PARMS) return 2140;
            if (z) _fmemcpy(out + np, z, v); else out[np] = 0;
            np += v;
            break;
        case 'b':
            at -= 4;
            if (!(a = *(u8 far * far *)at)) return E_PARAM;
            _fmemcpy(out + np, a, n);
            np += n;
            break;
        case 'r': at -= 4; t.rdat = *(u8 far * far *)at; break;
        case 's': at -= 4; send = *(u8 far * far *)at; break;
        case 'e': at -= 4; back += 2; count = 0; break;
        case 'h': at -= 4; back += 2; break;
        case 'i': at -= 4; back += 4; break;
        case 'g': at -= 4; back += n; break;
        case 'O': at -= 4; break;
        default: unknown = 1;
        }
    }
    for (d = dd; (ch = letter(&d, &n)) != 0; ) more |= ch == 'N';
    if (more) {
        v = _fstrlen(ad) + 1;
        if (np + v > PARMS) return 2140;
        _fmemcpy(out + np, ad, v);
        np += v;
    }
    if (back > sizeof answer) return 2140;
    if (send && ndata) {
        if (!(t.ndata = pack_data(sent, send, ndata, dd, SENT))) return E_PARAM;
        t.data = sent;
    }
    strcat(server, "\\IPC$");
    if (!(c = conn_find("", server))) {
        if ((e = conn_add("", server, "", 1, 0, &c)) != 0) return e == E_NONAME ? 2141 : e;
        made = 1;
    } else
        made = 0;
    t.name = "\\PIPE\\LANMAN";
    t.par = out;
    t.npar = np;
    t.rpar = answer;
    t.maxpar = back;
    t.maxdat = t.rdat ? room : 0;
    t.ms = 5000;
    memset(answer, 0, sizeof answer);
    e = smb_trans(c, &t);
    if (made) conn_delete(c, 1);
    if (e) return e;
    if (t.maxpar < 4) return E_PARAM;
    status = W(answer);
    convert = W(answer + 2);
    for (d = pd, at = args, i = 4; (ch = letter(&d, &n)) != 0; ) {      /* the answers, in the parameters' order */
        v = ch == 'e' || ch == 'h' ? 2 : ch == 'i' ? 4 : ch == 'g' ? n : 0;
        at -= ch == 'W' || ch == 'P' || ch == 'L' || ch == 'T' ? 2 : v || strchr("DzbrsO", ch) ? 4 : 0;
        if (!v || i + v > t.maxpar) continue;
        if ((a = *(u8 far * far *)at) != 0) _fmemcpy(a, answer + i, v);
        if (ch == 'e') count = W(answer + i);
        i += v;
    }
    if (t.rdat && t.maxdat && (!status || status == E_MORE))
        for (i = 0; count; count--) {
            n = 0;
            if (!fix(t.rdat, t.maxdat, &i, dd, convert, &n)) break;
            while (n && *ad && fix(t.rdat, t.maxdat, &i, ad, convert, &v)) n--;
        }
    return unknown ? 2140 : status;
}

/* ---- services: the workstation is the only one ---- */

static void own_service(u8 *b)
{
    memset(b, 0, 88);
    strcpy(b, "WORKSTATION");
    W(b + 16) = 3;                      /* it runs, and can be neither stopped nor paused by this */
}

static int services(struct regs far *g)
{
    static u8 own[88];
    u16 one = g->bx == 0 ? 16 : g->bx == 1 ? 24 : 88;
    if (g->bx > 2) return 124;
    own_service(own);
    g->dx = 0;
    if (g->cx >= one) { _fmemcpy(MK_FP(g->es, g->di), own, one); g->dx = 1; }
    g->cx = 1;
    return 0;
}

static int service_control(struct regs far *g)
{
    static u8 own[88];
    static char name[17];
    u8 far *d = MK_FP(g->ds, g->bx);
    if ((u8)g->dx) return 2191;
    if (W(d + 4) < 88) return 2123;
    own_service(own);
    if (!get_name(name, *(char far * far *)d, sizeof name) || strcmp(name, "WORKSTATION")) return 2184;
    _fmemcpy(*(u8 far * far *)(d + 6), own, 88);
    return 0;
}

/* ---- printers' settings ---- */

static struct { u8 length, mode; char text[64]; } settings[PORTS];  /* mode: 0 nobody has said (sent as it is), 1 text, 2 as it is */

int printer_setting(int port, char **text, int *mode)
{
    *text = settings[port].text;
    *mode = settings[port].mode == 1 ? 0 : 1;        /* (SMB: 0 text, 1 as it is) */
    return settings[port].length;
}

/** @brief INT 21h AX=5E02h to 5E05h: BX the connection's number in the list */
int serve_5e(struct regs far *g)
{
    struct conn *c = conn_number(g->bx);
    int port, e = 0;
    u8 al = (u8)g->ax;
    if (al < 2 || al > 5) return 0;
    if (!c || c->kind != 3) e = E_PARAM;
    else {
        port = c->local[3] - '1';
        switch (al) {
        case 2:
            if (g->cx > 64) { e = E_PARAM; break; }
            settings[port].length = g->cx;
            _fmemcpy(settings[port].text, MK_FP(g->ds, g->si), g->cx);
            break;
        case 3:
            g->cx = settings[port].length;
            _fmemcpy(MK_FP(g->es, g->di), settings[port].text, g->cx);
            break;
        case 4:
            if (g->dx > 1) { e = E_PARAM; break; }
            settings[port].mode = g->dx + 1;
            break;
        case 5: g->dx = settings[port].mode == 2; break;
        }
    }
    if (e) { g->ax = e; g->flags |= 1; }
    else g->flags &= ~1;
    return 1;
}

int pipe_21(struct regs far *g)
{
    u8 al = (u8)g->ax;
    switch (al) {
    case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x3B: case 0x3C: return by_handle(g, al);
    case 0x37: case 0x38: return by_name(g, al);
    case 0x3F: return remote_function(g);
    case 0x41: return services(g);
    case 0x42: return service_control(g);
    }
    return E_NOTSUPP;
}
