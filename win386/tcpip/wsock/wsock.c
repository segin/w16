/**
 * @file wsock.c
 * @brief w16's WSOCK.386 (WSOCK, device 003Eh): Windows Sockets' virtual
 * device (ARCHITECTURE.md 12.37). It stands between WINSOCK.DLL, whose calls
 * come through its API, and the protocol drivers (WSTCP.386) registered with
 * it: it keeps the sockets, some of their options, and who waits for what.
 *
 * A protocol driver says what happens to a socket with svc_signal(), at
 * interrupt time too. Two may want to know: a call that waits (a note: the
 * program's record gets a status), and WSAAsyncSelect's window (a message).
 * Both need the program's VM: they are queued and done in an event there.
 */
#include "ws.h"

void __cdecl vmm_cur_vm(struct vregs *r);
void __cdecl vmm_event(struct vregs *r);
void __cdecl vmm_timeout(struct vregs *r);
void __cdecl vmm_far_call(struct vregs *r);
void __cdecl vmm_push(struct vregs *r);
vu32 __cdecl vmm_sel_flat(vu32 vm, vu32 sel, vu32 flags);
void __cdecl vmm_nest(struct vregs *r);
void __cdecl vmm_resume(struct vregs *r);
void __cdecl vmm_nest_end(struct vregs *r);
void __cdecl vmm_save_client(struct vregs *r);
void __cdecl vmm_restore_client(struct vregs *r);
extern vu32 p_post, p_again;

#define MAXPROV 8
#define PENDING 0xFFFF
#define NOFLAT  0xFFFFFFFF

/** somebody waits: a call, or select for one of its sockets */
struct note { struct note *next; struct sock *s; vu32 mask, vm, ctx; };
/** to be done in a VM: a status for a call (wnd 0), or a message */
struct item { struct item *next; vu32 vm, ctx, wnd, msg, wp, lp; };

static struct { vu32 id; struct provider *p; } provs[MAXPROV];
static vu32 nprov;
static struct sock *socks;
static struct item *first, *freeitems;
static struct note *notes, *freenotes;  /* (not by socket: protocol drivers copy the field for that) */
static vu32 postmessage;                /* USER's, 16:16 */
static vu32 posting;                    /* the VM in which messages are posted now */

static void zero(void *d, vu32 n) { vu8 *p = d; while (n--) *p++ = 0; }
static void copy(void *d, const void *s, vu32 n) { vu8 *p = d; const vu8 *q = s; while (n--) *p++ = *q++; }
static vu32 curvm(void)
{
    struct vregs r;
    zero(&r, sizeof r);
    vmm_cur_vm(&r);
    return r.ebx;
}

/* ---- what is to be done in a VM ---- */

/** @brief Queue something for a VM. Locked. */
static void queue(vu32 vm, vu32 ctx, vu32 wnd, vu32 msg, vu32 wp, vu32 lp)
{
    struct item *i = freeitems, **p;
    struct vregs r;
    if (i)
        freeitems = i->next;
    else if (!(i = ifs_getheap(sizeof *i)))
        return;
    i->next = 0; i->vm = vm; i->ctx = ctx; i->wnd = wnd; i->msg = msg; i->wp = wp; i->lp = lp;
    for (p = &first; *p; p = &(*p)->next) ;
    *p = i;
    zero(&r, sizeof r);
    r.eax = 0x1000; r.ebx = vm; r.ecx = 3; r.edx = vm; r.esi = p_post;  /* (interrupts on, nobody else in the critical section) */
    vmm_event(&r);
}
/** @brief USER's PostMessage called. @return 0: the queue is full */
static vu32 post_message(struct vregs *r, struct item *i)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 w[5], k;
    w[0] = i->wnd; w[1] = i->msg; w[2] = i->wp; w[3] = i->lp >> 16; w[4] = i->lp & 0xFFFF;
    for (k = 0; k < 5; k++) { r->eax = w[k]; vmm_push(r); }
    r->ecx = postmessage >> 16; r->edx = postmessage & 0xFFFF;
    vmm_far_call(r);
    vmm_resume(r);
    return c->eax & 0xFFFF;
}
/** @brief The event: all there is for this VM, in order. @param r EBX the VM */
void __cdecl post(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)CB_CLIENT(r->ebx), saved;
    struct item *i, **p;
    struct vregs v;
    vu32 f, vm = r->ebx, nested = 0, ok = 1;
    if (posting == vm)
        return;                         /* (the one that is at it takes this too) */
    posting = vm;
    zero(&v, sizeof v); v.ebx = vm; v.ebp = (vu32)c;
    for (;;) {
        f = lock();
        for (p = &first; (i = *p) != 0 && i->vm != vm; p = &i->next) ;
        if (i)
            *p = i->next;
        unlock(f);
        if (!i)
            break;
        if (!i->wnd) {                  /* a call that waits goes on */
            vu32 a = vmm_sel_flat(vm, i->ctx >> 16, 0);
            if (a != NOFLAT) {
                a += i->ctx & 0xFFFF;
                *(vu32 *)a = i->lp;
                *(vu8 *)(a + 4) = 1;
            }
        } else if (postmessage) {
            if (!nested) {
                v.edi = (vu32)&saved; vmm_save_client(&v);
                vmm_nest(&v);
                nested = 1;
            }
            ok = post_message(&v, i);
            if (!ok) {                  /* later once more, before the others */
                f = lock();
                i->next = first; first = i;
                unlock(f);
                break;
            }
        }
        f = lock(); i->next = freeitems; freeitems = i; unlock(f);
    }
    if (nested) {
        vmm_nest_end(&v);
        v.esi = (vu32)&saved; vmm_restore_client(&v);
    }
    posting = 0;
    if (!ok) {
        zero(&v, sizeof v);
        v.eax = 500; v.ebx = vm; v.esi = p_again;
        vmm_timeout(&v);
    }
}

/* ---- events ---- */

/** @brief Somebody wants to know. Locked. @return 0: no memory */
static int note(struct sock *s, vu32 mask, vu32 vm, vu32 ctx)
{
    struct note *n = freenotes;
    if (n)
        freenotes = n->next;
    else if (!(n = ifs_getheap(sizeof *n)))
        return 0;
    n->s = s; n->mask = mask; n->vm = vm; n->ctx = ctx;
    n->next = notes; notes = n;
    return 1;
}
/** @brief A program's notes away: a new call begins, or select ended. Locked. */
static void unnote(vu32 vm, vu32 ctx)
{
    struct note *n, **p;
    struct item *i, **q;
    for (p = &notes; (n = *p) != 0; )
        if (n->vm == vm && n->ctx == ctx) { *p = n->next; n->next = freenotes; freenotes = n; }
        else p = &n->next;
    for (q = &first; (i = *q) != 0; )
        if (!i->wnd && i->vm == vm && i->ctx == ctx) { *q = i->next; i->next = freeitems; freeitems = i; }
        else q = &i->next;
}
/** @brief A message to a socket's window, if it wants this and has not been
 *         told already. Locked. */
static void tell(struct sock *s, vu32 ev, vu32 error)
{
    if (!s->wnd || !(s->events & ev & 0x3F) || s->disabled & ev)
        return;
    s->disabled |= ev;
    queue(s->vm, 0, s->wnd, s->msg, s->handle, error << 16 | ev);
}
/** @brief Something is so now. Locked. */
static void happened(struct sock *s, vu32 ev, vu32 error)
{
    struct note *n, **p;
    vu32 mask;
    if (ev == FD_OOB && s->options & OPT_OOBINLINE)
        ev = FD_READ;
    mask = ev == FD_CONNECT && error ? FD_FAILED : ev;
    s->active |= mask;
    if (ev == FD_CLOSE && error == ECONNRESET) s->errors |= 1;
    if (mask == FD_FAILED) s->errors = s->errors & 0xFFFF | error << 16;
    for (p = &notes; (n = *p) != 0; )
        if (n->s == s && n->mask & mask) {
            *p = n->next;
            queue(n->vm, n->ctx, 0, 0, 0, error);
            n->next = freenotes; freenotes = n;
        } else p = &n->next;
    if (ev == FD_CONNECT) {
        tell(s, ev, error);             /* (the driver allows the others, and says FD_WRITE itself) */
        if (!error) happened(s, FD_WRITE, 0);
    } else tell(s, ev, error);
}
/** @brief Service 3, for protocol drivers: an event, with its error. */
void __cdecl svc_signal(struct sock *s, vu32 ev, vu32 error)
{
    vu32 f = lock();
    happened(s, ev, error);
    unlock(f);
}
/** @brief Service 4: whoever waits for a socket goes on, with an error. */
void __cdecl svc_signal_all(struct sock *s, vu32 error)
{
    vu32 f = lock();
    struct note *n, **p;
    for (p = &notes; (n = *p) != 0; )
        if (n->s == s) {
            *p = n->next;
            queue(n->vm, n->ctx, 0, 0, 0, error);
            n->next = freenotes; freenotes = n;
        } else p = &n->next;
    unlock(f);
}
/** @brief Service 1: a protocol driver. @param r EAX its device number, EBX 1,
 *         ECX its table; EAX 1, or 0 */
void __cdecl svc_register(struct vregs *r)
{
    if (r->ebx != 1 || nprov == MAXPROV) { r->eax = 0; r->eflags |= VF_CF; return; }
    provs[nprov].id = r->eax; provs[nprov++].p = (struct provider *)r->ecx;
    r->eax = 1; r->eflags &= ~VF_CF;
}
/** @brief Service 2: its end. @param r EAX its device number */
void __cdecl svc_deregister(struct vregs *r)
{
    vu32 i, k;
    for (i = k = 0; i < nprov; i++) if (provs[i].id != r->eax) provs[k++] = provs[i];
    nprov = k;
}

/* ---- the calls ---- */

/** @brief Is this one of ours? */
static struct sock *known(vu32 v)
{
    struct sock *s;
    for (s = socks; s && (vu32)s != v; s = s->next) ;
    return s;
}
static void link(struct sock *s) { s->prev = 0; s->next = socks; if (socks) socks->prev = s; socks = s; }
static void unlink(struct sock *s)
{
    if (s->prev) s->prev->next = s->next; else socks = s->next;
    if (s->next) s->next->prev = s->prev;
}

/** @brief A call could not be done yet. @param mask what it waits for @param
 *         ctx the program's record @return PENDING, or the error */
static vu32 waits(struct sock *s, vu32 mask, vu32 ctx)
{
    vu32 f, vm = curvm(), r = PENDING;
    if (!(s->options & OPT_BLOCKING))
        return EWOULDBLOCK;
    f = lock();
    if (s->active & mask)               /* (it happened meanwhile) */
        queue(vm, ctx, 0, 0, 0, s->active & mask & FD_FAILED ? s->errors >> 16 : 0);
    else if (!note(s, mask, vm, ctx)) r = ENOBUFS;
    unlock(f);
    return r;
}
/** @brief These are asked for anew: told of again when they happen next. */
static void rearm(struct sock *s, vu32 ev)
{
    vu32 f = lock();
    s->active &= ~ev;
    s->disabled &= ~ev;
    unlock(f);
}

static vu32 do_socket(vu32 *b)
{
    vu32 i, r = EAFNOSUPPORT, f;
    struct sock *s;
    for (i = 0; i < nprov; i++) if ((r = provs[i].p->knows(b[0], b[1], b[2])) == 0) break;
    if (i == nprov) return r;
    if (!(s = provs[i].p->create())) return ENOBUFS;
    s->prov = provs[i].p;
    s->af = 2;
    s->type = b[1] ? b[1] : b[2] == 17 ? 2 : 1;
    s->proto = s->type == 1 ? 6 : 17;
    s->state = ST_OPEN; s->options = OPT_BLOCKING; s->active = FD_WRITE;
    s->disabled = s->type == 1 ? 0x3F : 0x3D;
    s->vm = curvm(); s->handle = b[4];
    s->rcvtimeo = s->sndtimeo = 0xFFFFFFFF;
    s->notes = (struct note *)&s->notes; s->notes2 = (vu32)&s->notes;  /* (unused; an empty list, as Microsoft's) */
    f = lock(); link(s); unlock(f);
    b[3] = (vu32)s;
    return 0;
}
static vu32 do_close(struct sock *s)
{
    vu32 f;
    struct item *i, **q;
    if (!(s->options & OPT_BLOCKING) && s->linger && s->lingertime) return EWOULDBLOCK;
    svc_signal_all(s, ENOTSOCK);
    f = lock();
    unlink(s);
    s->wnd = 0;
    for (q = &first; (i = *q) != 0; )   /* (no messages about a socket that is gone) */
        if (i->wnd && i->vm == s->vm && i->wp == s->handle) { *q = i->next; i->next = freeitems; freeitems = i; }
        else q = &i->next;
    unlock(f);
    return s->prov->close(s);
}
static vu32 do_accept(struct sock *s, vu32 *b)
{
    struct sock *n = 0;
    vu32 r, f;
    if (s->type != 1) return EOPNOTSUPP;
    if (s->state != ST_LISTEN) return EINVAL;
    if (b[0] && b[3] < 16) return EFAULT;
    rearm(s, FD_ACCEPT);
    r = s->prov->accept(s, &n, b[4]);
    if (r == EWOULDBLOCK) return waits(s, FD_ACCEPT, b[6]);
    if (r) return r;
    n->handle = b[4]; n->vm = curvm(); n->prov = s->prov;
    f = lock(); link(n); unlock(f);
    b[2] = (vu32)n;
    if (b[0]) { copy((void *)b[0], n->remote, 16); b[3] = 16; }
    return 0;
}
static vu32 do_connect(struct sock *s, vu32 *b)
{
    vu32 r;
    rearm(s, FD_CONNECT | FD_FAILED);
    if (s->state == ST_LISTEN) return EINVAL;
    if (s->type == 1 && s->state >= ST_CONNECTING) return EISCONN;
    r = s->prov->connect(s, (struct sockaddr *)b[0], b[2]);
    return r == EWOULDBLOCK ? waits(s, FD_CONNECT | FD_FAILED, b[4]) : r;
}
static vu32 do_recv(struct sock *s, vu32 *b)
{
    vu32 r, ev = b[4] & 1 ? FD_OOB : FD_READ;
    b[9] = s->rcvtimeo;
    if (s->type == 1 ? s->state != ST_CONNECTED && s->state != ST_ENDED : s->state == ST_OPEN)
        return s->type == 1 ? ENOTCONN : EINVAL;
    if (s->options & OPT_NORECV) return ESHUTDOWN;
    rearm(s, ev);
    r = s->prov->recv(s, (vu8 *)b[0], b[3], b[4], (struct sockaddr *)b[1], b[1] ? &b[5] : 0, &b[6]);
    if (s->errors & 1 && !b[6] && b[3]) return ECONNRESET;
    if (!r && s->type == 2 && b[6] > b[3]) { b[6] = b[3]; r = EMSGSIZE; }       /* (cut off) */
    return r == EWOULDBLOCK ? waits(s, ev | FD_CLOSE, b[8]) : r;
}
static vu32 do_send(struct sock *s, vu32 *b)
{
    vu32 r, f;
    b[9] = s->sndtimeo;
    if (s->options & OPT_NOSEND) return ESHUTDOWN;
    if (s->errors & 1) return ECONNRESET;
    if (s->type == 1) { if (s->state != ST_CONNECTED && s->state != ST_ENDED) return ENOTCONN; }
    else if (b[1] ? s->state == ST_CONNECTED : s->state != ST_CONNECTED) return b[1] ? EISCONN : ENOTCONN;
    f = lock(); s->active &= ~FD_WRITE; unlock(f);
    r = s->prov->send(s, (vu8 *)b[0], b[3], b[4], (struct sockaddr *)b[1], b[5], &b[6]);
    f = lock();
    if (r != EWOULDBLOCK) s->active |= FD_WRITE;
    else {
        s->disabled &= ~FD_WRITE;
        if (s->active & FD_WRITE) tell(s, FD_WRITE, 0);         /* (there was room again already) */
    }
    unlock(f);
    return r == EWOULDBLOCK ? waits(s, FD_WRITE | FD_CLOSE, b[8]) : r;
}

/** @brief An option of WSOCK's own. @return its bit in options, 0: none */
static vu32 option_bit(vu32 name)
{
    switch (name) {
    case SO_DEBUG: return OPT_DEBUG;
    case SO_REUSEADDR: return OPT_REUSE;
    case SO_KEEPALIVE: return OPT_KEEPALIVE;
    case SO_DONTROUTE: return OPT_DONTROUTE;
    case SO_BROADCAST: return OPT_BROADCAST;
    case SO_OOBINLINE: return OPT_OOBINLINE;
    }
    return 0;
}
/** @brief Is the option one of the other kind of sockets'? */
static int misplaced(struct sock *s, vu32 name)
{
    if (s->type == 2)
        return name == SO_ACCEPTCONN || name == SO_KEEPALIVE || name == SO_LINGER || name == SO_OOBINLINE || name == SO_DONTLINGER;
    return name == SO_BROADCAST;
}
static vu32 do_getopt(struct sock *s, vu32 *b)
{
    vu32 name = b[3], v;
    if (b[2] != SOL_SOCKET) return s->prov->getopt(s, b[2], name, (vu8 *)b[0], &b[4]);
    if (misplaced(s, name)) return ENOPROTOOPT;
    if (option_bit(name)) v = s->options & option_bit(name);      /* (the bit itself, as Microsoft's) */
    else switch (name) {
    case SO_ACCEPTCONN: v = s->state == ST_LISTEN; break;
    case SO_DONTLINGER: v = !s->linger; break;
    case SO_SNDBUF: v = s->sndbuf; break;
    case SO_RCVBUF: v = s->rcvbuf; break;
    case SO_SNDTIMEO: v = s->sndtimeo; break;
    case SO_RCVTIMEO: v = s->rcvtimeo; break;
    case SO_ERROR: v = 0; break;
    case SO_TYPE: v = s->type; break;
    case SO_LINGER:
        if (b[4] < 4) return EFAULT;
        copy((void *)b[0], &s->linger, 4); b[4] = 4;
        return 0;
    default: return s->prov->getopt(s, b[2], name, (vu8 *)b[0], &b[4]);
    }
    b[0] = b[4] = 0; b[5] = v;          /* (a number) */
    return 0;
}
static vu32 do_setopt(struct sock *s, vu32 *b)
{
    vu32 name = b[3], bit, v = b[5];
    if (b[2] == SOL_SOCKET) {
        if (misplaced(s, name)) return ENOPROTOOPT;
        bit = option_bit(name);
        if (bit) { if (v) s->options |= bit; else s->options &= ~bit; }
        else if (name == SO_LINGER) {
            if (b[4] < 4) return EFAULT;
            copy(&s->linger, (void *)b[0], 4);
        } else if (name == SO_DONTLINGER) s->linger = v == 0;
        else if (name == SO_SNDTIMEO || name == SO_RCVTIMEO) {
            if (b[4] >= 4) v = *(vu32 *)b[0];
            if (name == SO_SNDTIMEO) s->sndtimeo = v; else s->rcvtimeo = v;
        }
    }
    return s->prov->setopt(s, b[2], name, (vu8 *)b[0], b[4]);
}
static vu32 do_name(struct sock *s, vu32 *b, int peer)
{
    if (s->state == ST_DEAD) return ENETDOWN;
    if (peer ? s->state != ST_CONNECTED && s->state != ST_ENDED : s->state == ST_OPEN) return peer ? ENOTCONN : EINVAL;
    if (b[2] < 16) return EFAULT;
    copy((void *)b[0], peer ? s->remote : s->local, 16);
    b[2] = 16;
    return 0;
}
static vu32 do_shutdown(struct sock *s, vu32 how)
{
    vu32 r;
    if (how > 2) return EINVAL;
    if (s->type == 1 && s->state != ST_CONNECTED && s->state != ST_ENDED) return ENOTCONN;
    if ((r = s->prov->shutdown(s, how)) != 0) return r;
    if (how != 0) s->options |= OPT_NOSEND;
    if (how != 1) s->options |= OPT_NORECV;
    return 0;
}
static vu32 do_ioctl(struct sock *s, vu32 *b)
{
    if (b[1] != FIONBIO) return s->prov->ioctl(s, b[1], &b[2]);
    if (b[2]) s->options &= ~OPT_BLOCKING;
    else if (s->wnd) return EINVAL;
    else s->options |= OPT_BLOCKING;
    return 0;
}
static vu32 do_async(struct sock *s, vu32 *b)
{
    static const vu32 all[6] = { FD_CONNECT, FD_ACCEPT, FD_READ, FD_OOB, FD_WRITE, FD_CLOSE };
    vu32 f = lock(), i;
    if (!b[3]) s->wnd = s->msg = s->events = 0;
    else {
        s->wnd = b[1]; s->msg = b[2]; s->events = b[3];
        s->options &= ~OPT_BLOCKING;
        if (s->state >= ST_LISTEN || s->type == 2 && s->state >= ST_BOUND) {
            /* what is so already is told of, once more if it was before */
            vu32 now = s->state == ST_LISTEN ? s->active & FD_ACCEPT : s->active & ~FD_CONNECT;
            s->disabled &= ~now;
            for (i = 0; i < 6; i++) if (now & all[i]) tell(s, all[i], 0);
        }
    }
    unlock(f);
    return 0;
}
/** entries of select's lists */
struct entry { vu32 v, events, name; };
/** @brief select begins: notes for all of them; it may be over at once. */
static vu32 do_select(vu32 *b)
{
    vu32 k, i, f, vm = curvm(), ready = 0;
    for (k = 0; k < 3; k++) for (i = 0; i < b[3 + k]; i++) if (!known(((struct entry *)b[k])[i].v)) return ENOTSOCK;
    f = lock();
    unnote(vm, b[7]);
    for (k = 0; k < 3; k++) for (i = 0; i < b[3 + k]; i++) {
        struct entry *e = &((struct entry *)b[k])[i];
        struct sock *s = (struct sock *)e->v;
        if (s->active & e->events) ready = 1;
        else note(s, e->events, vm, b[7]);
    }
    if (ready) queue(vm, b[7], 0, 0, 0, 0);
    unlock(f);
    return 0;
}
/** @brief select ends: what is not ready is taken out of the lists. */
static vu32 do_selected(vu32 *b)
{
    vu32 k, i;
    for (k = 0; k < 3; k++) for (i = 0; i < b[3 + k]; i++) {
        struct entry *e = &((struct entry *)b[k])[i];
        struct sock *s = known(e->v);
        if (!s || !(s->active & e->events)) e->v = 0;
    }
    return 0;
}

/** @brief A program's far pointer. @return 0 for 0, NOFLAT: a bad one */
static vu32 flat(vu32 vm, vu32 p)
{
    vu32 a;
    if (!p) return 0;
    if (*(vu32 *)vm & 0x20) {           /* VMStat_PM_Exec */
        a = vmm_sel_flat(vm, p >> 16, 0);
        return a == NOFLAT ? a : a + (p & 0xFFFF);
    }
    return CB_HIGH_LINEAR(vm) + (p >> 16 << 4) + (p & 0xFFFF);
}

/** @brief The API: AX the function, ES:BX its block, CX the block's size;
 *         AX the result. The block's first pointers are made flat in place. */
void __cdecl wsock_api(struct vregs *r)
{
    static const vu8 pointers[26] = { 1, 1, 0, 1, 1, 1, 1, 0, 0, 2, 3, 3, 0, 2, 1, 0, 0, 0, 3, 1, 0, 0, 0, 0, 2, 0 };
    static const vu8 at[26] = { 1, 1, 0, 1, 1, 1, 1, 0, 0, 2, 99, 99, 0, 2, 1, 0, 99, 0, 99, 99, 0, 99, 99, 0, 99, 99 };       /* the socket */
    static const vu8 context[26] = { 6, 4, 0, 4, 0, 0, 0, 0, 0, 8, 0, 0, 0, 8 };
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 vm = curvm(), fn = (c->eax & 0xFFFF) - 0x100, *b, i, st = EINVAL, f;
    struct sock *s = 0;
    ifs_fillspare();
    b = (vu32 *)flat(vm, (vu32)c->es << 16 | (c->ebx & 0xFFFF));
    if (fn >= 26) goto out;
    st = EFAULT;
    if (b == (vu32 *)NOFLAT || !b && fn != 0x15) goto out;
    for (i = 0; i < pointers[fn]; i++) if ((b[i] = flat(vm, b[i])) == NOFLAT) goto out;
    if (at[fn] != 99 && !(s = known(b[at[fn]]))) { st = ENOTSOCK; goto out; }
    if (context[fn]) { f = lock(); unnote(vm, b[context[fn]]); unlock(f); }
    switch (fn + 0x100) {
    case 0x100: st = do_accept(s, b); break;
    case 0x101: st = s->state != ST_OPEN ? EINVAL : s->prov->bind(s, (struct sockaddr *)b[0], b[2]);
                if (!st && s->type == 2) s->disabled &= ~FD_READ;
                break;
    case 0x102: st = do_close(s); break;
    case 0x103: st = do_connect(s, b); break;
    case 0x104: st = do_name(s, b, 1); break;
    case 0x105: st = do_name(s, b, 0); break;
    case 0x106: st = do_getopt(s, b); break;
    case 0x107: st = do_ioctl(s, b); break;
    case 0x108: st = s->type != 1 ? EOPNOTSUPP : s->state == ST_BOUND ? s->prov->listen(s, b[1])
                   : s->state == ST_CONNECTING || s->state == ST_CONNECTED ? EISCONN : EINVAL; break;
    case 0x109: st = do_recv(s, b); break;
    case 0x10A: st = do_select(b); break;
    case 0x10B: st = do_selected(b); break;
    case 0x10C: st = do_async(s, b); break;
    case 0x10D: st = do_send(s, b); break;
    case 0x10E: st = do_setopt(s, b); break;
    case 0x10F: st = do_shutdown(s, b[1]); break;
    case 0x110: st = do_socket(b); break;
    case 0x114: svc_signal_all(s, 0); st = 0; break;
    case 0x117: svc_signal_all(s, b[1]); st = 0; break;
    case 0x118:
        st = EPROTONOSUPPORT;
        for (i = 0; i < nprov; i++) if (!provs[i].p->knows(0, 0, b[4])) {
            st = provs[i].p->control(b[5], (vu8 *)b[0], &b[2], (vu8 *)b[1], &b[3]);
            break;
        }
        break;
    case 0x119: postmessage = b[0]; st = 0; break;
    default: st = EINVAL;               /* (111h to 116h: nobody's outside of Microsoft's driver) */
    }
out:
    *(vu16 *)&c->eax = (vu16)st;
    c->eflags &= ~1u;
}

/** @brief The control messages. @param r EAX the message, EBX a VM; carry: failed */
void __cdecl wsock_control(struct vregs *r)
{
    struct vregs v;
    struct sock *s, *next;
    r->eflags &= ~VF_CF;
    if (r->eax == DEVICE_INIT) {
        zero(&v, sizeof v); v.eflags = VF_CF;
        ifs_version(&v);
        r->eflags |= v.eflags & VF_CF;
    }
    if (r->eax == DESTROY_VM)           /* a DOS box went: its sockets */
        for (s = socks; s; s = next) {
            next = s->next;
            if (s->vm == r->ebx) { s->linger = 1; s->lingertime = 0; do_close(s); }
        }
}
