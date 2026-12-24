/* vxo.c - VXO.386, a probe VxD for Windows for Workgroups 3.11's VCOMM
 * (device 002Bh; ARCHITECTURE.md 12.34), w16's own, test only: it stands
 * on both sides of VCOMM. Loaded with "device=vxo.386" after VCOMM.386, it
 * writes one line per result to port E9h (QEMU's debugging console), every
 * line starting "VXQ " as VXQ.386's.
 *
 * Below VCOMM it is a port driver: ports COM9 and LPT3 (one at a time), which a
 * program opens as any other; every function logs what it gets and hands out set values.
 * Above VCOMM it is a client: the API (V86 and protected mode, device
 * 7E57h; COMT, tests/apps/comt.c, calls it), AX the function:
 *   1  DS:DX a block {service, a1 ... a6}: VCOMM's service called with these
 *      arguments, the result logged; EA00xxxxh: the port the last
 *      service 4 opened, EB00xxxxh: this device's buffer at xxxx,
 *      EC00000nh: its notification procedure n, ED000000h: this VM
 *   2  DX, CX: so many bytes of the buffer from DX on, logged
 *   3  BX, DL: a byte of the buffer
 *   4  the open port's structure, the part VCOMM and its clients read
 *   5  BX events: this port's client notified of them (COM9)
 *   6  BX what COM9's functions return
 *   7  CX times 256 bytes 0, 1, 2 ... from the buffer's start on
 * Sources: a clean-room specification of VCOMM's interface. Nothing comes
 * from Microsoft's code.
 */
#include <stdarg.h>
#include "vcomm.h"

#pragma data_seg("_TEXT", "CODE")

static void outb(vu32 port, vu32 v);
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

#define S(n) void __cdecl n(struct vregs *r);
S(vmm_map_flat) S(vmm_get_time)
#undef S
vu32 __cdecl vcomm_call(vu32 svc, vu32 *args);

/* ---- the log (as vxq.c's) ---- */
static vu32 int_off(void);
#pragma aux int_off = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
static void int_back(vu32 f);
#pragma aux int_back = "push eax" "popfd" parm [eax] modify exact [];
static void putc_(int c) { outb(0xE9, c); }
static void puts_(const char *s) { while (*s) putc_(*s++); }
static void hex(vu32 v, int n)
{
    int i;
    for (i = n - 1; i >= 0; i--) putc_("0123456789ABCDEF"[(v >> (i * 4)) & 15]);
}
static void num(vu32 v)
{
    int n = 1;
    while (n < 8 && v >> (n * 4)) n++;
    hex(v, n);
}
static vu32 buf[1024] = { 1 };
static vu32 vm_seen = 1, port = 1, own_open = 1, ret = 1, gives = 1, printer = 1;
/** @brief A value: what it is when it is an address, else hexadecimal. */
static void val(vu32 v)
{
    if (v == vm_seen) puts_("VM");
    else if (v >= (vu32)buf && v < (vu32)(buf + 1024)) { puts_("buf+"); num(v - (vu32)buf); }
    else if (v == port && v) puts_("port");
    else if (v > 0x80000000u && v < 0xFFFF0000u) puts_("ptr");
    else num(v);
}
static void LOG(const char *f, ...)
{
    va_list a;
    vu32 fl = int_off();                /* (a line of an interrupt's not inside another) */
    va_start(a, f);
    puts_("VXQ ");
    for (; *f; f++) {
        if (*f != '%') { putc_(*f); continue; }
        switch (*++f) {
        case 'v': val(va_arg(a, vu32)); break;
        case 's': puts_(va_arg(a, const char *)); break;
        default: num(va_arg(a, vu32)); break;
        }
    }
    putc_('\n');
    int_back(fl);
    va_end(a);
}
static void bytes(const char *what, const vu8 *p, vu32 n)
{
    vu32 i;
    puts_("VXQ ");
    puts_(what);
    for (i = 0; i < n; i++) { if (!(i & 3)) putc_(' '); hex(p[i], 2); }
    putc_('\n');
}

/* ---- the port driver: COM9 ---- */
static struct portdata own = { 1 };
static vu32 cbs[6] = { 1 };             /* notify, read, write: procedure, reference */
static const char *const fn_name[N_FUNCTIONS] = {
    "SetCommState", "GetCommState", "SetupComm", "TransmitCommChar", "CloseComm", "GetCommQueueStatus",
    "ClearCommError", "SetModemStatusShadow", "GetCommProperties", "EscapeCommFunction", "PurgeComm",
    "SetCommEventMask", "GetCommEventMask", "WriteComm", "ReadComm", "EnableCommNotification",
    "SetReadCallBack", "SetWriteCallBack", "GetModemStatus"
};
/** @brief A pointer that comes and goes: is there one? */
static const char *there(vu32 p) { return p ? "yes" : "no"; }

static vu32 fn(int n, vu32 *a)
{
    vu32 i;
    if (a[0] != (vu32)&own) LOG("driver %s: another port", fn_name[n]);
    own.last_error = ret ? 0 : 0x1230 + n;
    switch (n) {
    case PF_SETSTATE:
        LOG("driver %s: fields %x", fn_name[n], a[2]);
        if (!printer) bytes("  DCB", (vu8 *)a[1], 0x30);
        break;
    case PF_SETUP:
        LOG("driver %s: in %s %x out %s %x info %x", fn_name[n], there(a[1]), a[2], there(a[3]), a[4], a[5]);
        break;
    case PF_CLOSE:
        LOG("driver %s: valid %x", fn_name[n], own.valid);
        own_open = 0;
        break;
    case PF_QUEUESTATUS: case PF_CLEARERROR:
        LOG("driver %s", fn_name[n]);
        if (a[1]) for (i = 0; i < 3; i++) ((vu32 *)a[1])[i] = 0x01020354 + i * 0x101;
        if (n == PF_CLEARERROR && a[2]) *(vu32 *)a[2] = 0x43218765;
        break;
    case PF_GETSTATE: case PF_PROPERTIES: case PF_MSRSHADOW:
        LOG("driver %s: %s", fn_name[n], there(a[1]));
        if (n == PF_MSRSHADOW && a[1]) *(vu8 *)a[1] = 0xA5;
        break;
    case PF_ESCAPE:
        LOG("driver %s: %x in %x out %s", fn_name[n], a[1], a[2], there(a[3]));
        if (a[3]) *(vu32 *)a[3] = 0x11223344;
        break;
    case PF_SETEVENTS:
        LOG("driver %s: mask %x %s", fn_name[n], a[1], there(a[2]));
        break;
    case PF_GETEVENTS:
        LOG("driver %s: clear %x %s", fn_name[n], a[1], there(a[2]));
        if (a[2]) *(vu32 *)a[2] = 0x55667788;
        break;
    case PF_WRITE:
        gives = 1;
        LOG("driver %s: %x bytes, done %x", fn_name[n], a[2], *(vu32 *)a[3]);
        if (a[2] && a[2] <= 32) bytes("  written", (vu8 *)a[1], a[2]);
        *(vu32 *)a[3] = a[2] > 5 ? a[2] - 1 : a[2];
        break;
    case PF_READ:
        LOG("driver %s: %x bytes, done %x", fn_name[n], a[2], *(vu32 *)a[3]);
        for (i = 0; gives && i < a[2] && i < 5; i++) ((vu8 *)a[1])[i] = (vu8)('a' + i);
        *(vu32 *)a[3] = i;
        gives = 0;                      /* (one lot after each WriteComm) */
        break;
    case PF_NOTIFY:
        LOG("driver %s: %s ref %v", fn_name[n], there(a[1]), a[2]);
        cbs[0] = a[1]; cbs[1] = a[2];
        break;
    case PF_READCB: case PF_WRITECB:
        LOG("driver %s: %x %s ref %v", fn_name[n], a[1], there(a[2]), a[3]);
        i = n == PF_READCB ? 2 : 4;
        cbs[i] = a[2]; cbs[i + 1] = a[3];
        break;
    default:
        LOG("driver %s: %v", fn_name[n], n == PF_MODEMSTATUS ? 0 : a[1]);
    }
    return ret;
}
#define F(n) vu32 __cdecl own_##n(vu32 a, ...) { return fn(n, &a); }
F(0) F(1) F(2) F(3) F(4) F(5) F(6) F(7) F(8) F(9) F(10) F(11) F(12) F(13) F(14) F(15) F(16) F(17) F(18)
static vu32 table[N_FUNCTIONS] = { 1 };

struct portdata *__cdecl own_port_open(const char *name, vu32 vm, long *error)
{
    LOG("driver open: \"%s\" vm %v", name, vm);
    if (own_open) { *error = IE_OPEN; return NULL; }
    own_open = 1;
    printer = name[0] == 'L';           /* (COMM.DRV's DCB for one is whatever was in memory: not logged) */
    own.length = sizeof(own);
    own.version = 0x100;
    own.functions = table;
    own.n_functions = N_FUNCTIONS;
    own.user_pending = 0xFFFF;
    return &own;
}
vu32 __cdecl own_driver(vu32 what)
{
    vu32 a[3];
    LOG("driver control: %x", what);
    a[0] = 0; a[1] = (vu32)own_port_open; a[2] = (vu32)"COM9";
    LOG("Add_Port: %s", vcomm_call(25, a) ? "yes" : "no");
    a[0] = 0; a[1] = (vu32)own_port_open; a[2] = (vu32)"LPT3";
    LOG("Add_Port: %s", vcomm_call(25, a) ? "yes" : "no");
    return 0x77;
}

/* ---- the client ---- */
/** @brief The notification procedures (reference: which one). */
vu32 __cdecl note(vu32 p, vu32 ref, vu32 event, vu32 detail)
{
    LOG("notified: %s ref %x event %x detail %x", p == port ? "port" : "other", ref, event, detail);
    return 0;
}

static vu32 arg_ptr(struct vregs *r)
{
    struct vregs s;
    clr(&s);
    s.ebp = r->ebp;
    s.eax = 0x3C14;                     /* Client_DS, Client_EDX */
    vmm_map_flat(&s);
    return s.eax;
}

/** @brief A service of VCOMM's called for the script. */
static void call(vu32 *b)
{
    vu32 a[6], i, v, svc = b[0];
    for (i = 0; i < 6; i++) {
        v = b[i + 1];
        switch (v >> 24) {
        case 0xEA: v = port; break;
        case 0xEB: v = (vu32)buf + (v & 0xFFF); break;
        case 0xEC: v = (vu32)note; break;
        case 0xED: v = vm_seen; break;
        }
        a[i] = v;
    }
    v = vcomm_call(svc, a);
    if (svc == 4 && v < 0xFFFFFF00u) port = v;
    LOG("VCOMM svc %x: %v", svc, v);
}

void __cdecl vxo_api_proc(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 i;
    vm_seen = r->ebx;
    c->eflags &= ~VF_CF;
    switch (c->eax & 0xFFFF) {
    case 1: call((vu32 *)arg_ptr(r)); break;
    case 2: bytes("buffer", (vu8 *)buf + (c->edx & 0xFFF), c->ecx & 0xFFF); break;
    case 3: ((vu8 *)buf)[c->ebx & 0xFFF] = (vu8)c->edx; break;
    case 4: {
        struct portdata *d = (struct portdata *)port;
        if (!d) break;
        LOG("port: length %x version %x functions %x error %x events %x comm %x msr %x pending %x lost %x", d->length, d->version,
            d->n_functions, d->last_error, d->event_word & 0xFFFF, d->comm_error, d->msr_shadow, d->user_pending, d->lost);
        LOG("port: in %x %x %x %x out %x %x %x %x valid %x", d->in_size, d->in_count, d->in_get, d->in_put, d->out_size,
            d->out_count, d->out_get, d->out_put, d->valid);
        break;
    }
    case 5:
        for (i = 0; i < 6; i += 2)
            if (cbs[i] && (c->ebx & (i == 0 ? CN_EVENT : i == 2 ? CN_RECEIVE : CN_TRANSMIT)))
                ((vu32 (__cdecl *)(vu32, vu32, vu32, vu32))cbs[i])((vu32)&own, cbs[i + 1],
                    i == 0 ? CN_EVENT : i == 2 ? CN_RECEIVE : CN_TRANSMIT, 0);
        break;
    case 6: ret = c->ebx & 0xFFFF; break;
    case 7: for (i = 0; i < 4096; i++) ((vu8 *)buf)[i] = (vu8)i; break;
    default: c->eflags |= VF_CF;
    }
}

void __cdecl vxo_control(struct vregs *r)
{
    static void *const fns[N_FUNCTIONS] = {
        own_0, own_1, own_2, own_3, own_4, own_5, own_6, own_7, own_8, own_9, own_10, own_11, own_12, own_13,
        own_14, own_15, own_16, own_17, own_18 };
    vu32 i, a[1];
    r->eflags &= ~VF_CF;
    if (r->eax != DEVICE_INIT) return;
    for (i = 0; i < 1024; i++) buf[i] = 0;
    for (i = 0; i < 6; i++) cbs[i] = 0;
    for (i = 0; i < N_FUNCTIONS; i++) table[i] = (vu32)fns[i];
    port = own_open = 0;
    LOG("VCOMM_Get_Version: %x", vcomm_call(0, a));
    a[0] = 0;
    LOG("Register_Port_Driver 0: %x", vcomm_call(1, a));
    a[0] = (vu32)own_driver;
    LOG("Register_Port_Driver: %x", vcomm_call(1, a));
}
