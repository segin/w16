/**
 * @file vxg.c
 * @brief VXG.386, a probe VxD of w16's own (test only): what the drivers of
 *        TCP/IP-32 for Windows for Workgroups 3.11 say to the transport
 *        "MSTCP" (VTCP.386), and it to them.
 *
 * Black box: the arguments that cross the interface between two drivers and
 * the structures they point at; never a driver's code, nor the data sent.
 * The transport's dispatch table gets stubs in place of its functions, and
 * so do the event procedures and completion routines callers hand over.
 * To COM1, each line starting "VXG ":
 *   call N SLOT dwords     a function called, or fn/ev/done procedures
 *   ret N eax              its return
 *   mem ...                a structure an argument points at
 * [386Enh] VXGLimit (hexadecimal, 40h): calls logged for each stub.
 */
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

#define NSTUB 160
#define NRET  64

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

vu32 __cdecl td_lookup(const char *name);
void __cdecl vmm_get_profile_hex(struct vregs *r);
extern vu32 vxg_prev[NSTUB], vxg_stub[NSTUB], vxg_ret[NRET];

/** what a stub stands for: 0-19 the table's slots, 100h+n event n's
 *  procedure, 200h a completion routine */
static vu32 what[NSTUB], count[NSTUB], nstub = 20;
static struct { vu32 addr, n, what, args[11]; } rets[NRET];
static vu32 limit = 0x40, serial;

static void putc_(int c)
{
    int i;
    for (i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) ;
    outb(0x3F8, c);
}
static void puts_(const char *s) { while (*s) putc_(*s++); }
static void hex(vu32 v, int n) { while (n--) putc_("0123456789abcdef"[(v >> (n * 4)) & 15]); }

/** @brief Whether an address may be looked at. @param p it */
static int good(vu32 p) { return p >= 0x80000000 && p < 0xFFF00000; }

/** @brief A structure. @param nm its name @param p where @param n dwords */
static void mem(const char *nm, vu32 p, int n)
{
    int i;
    if (!good(p)) return;
    puts_("VXG  mem "); puts_(nm); putc_(' '); hex(p, 8); putc_(':');
    for (i = 0; i < n; i++) { putc_(' '); hex(((vu32 *)p)[i], 8); }
    puts_("\r\n");
}
/** @brief A TDI_CONNECTION_INFORMATION and its address and options. */
static void info(const char *nm, vu32 p)
{
    vu32 *c = (vu32 *)p;
    if (!good(p)) return;
    mem(nm, p, 6);
    if (c[4] && c[4] < 64) mem("address", c[5], 6);
    if (c[2] && c[2] < 64) mem("options", c[3], (c[2] + 3) / 4);
}
/** @brief A chain of buffers: their places and lengths. */
static void bufs(vu32 p)
{
    int i;
    for (i = 0; i < 4 && good(p); i++, p = ((vu32 *)p)[1]) mem("buffer", p, 5);
}

/** @brief A stub for a procedure (the same one again for the same).
 *  @param proc it @param kind what[] @return the stub, or the procedure */
static vu32 stub_for(vu32 proc, vu32 kind)
{
    vu32 i;
    if (!proc) return 0;
    for (i = 0; i < nstub; i++) if (vxg_stub[i] == proc) return proc;
    for (i = 20; i < nstub; i++) if (vxg_prev[i] == proc && what[i] == kind) return vxg_stub[i];
    if (nstub == NSTUB) return proc;
    vxg_prev[nstub] = proc; what[nstub] = kind;
    return vxg_stub[nstub++];
}

/** @brief The structures of a call, before or after it.
 *  @param w what[] @param a its arguments @param after */
static void shown(vu32 w, vu32 *a, int after)
{
    if (w < 20 && w != 14) mem(after ? "request'" : "request", a[0], 4);
    switch (w) {
    case 0: if (!after) { mem("address", a[1], 6); if (good(a[3])) mem("options", a[3], 2); } break;
    case 6: info(after ? "to'" : "to", a[2]); info(after ? "back'" : "back", a[3]); mem("time", a[1], 2); break;
    case 7: info("disc", a[3]); info("discback", a[4]); mem("time", a[1], 2); break;
    case 8: info("listen", a[2]); info("listenback", a[3]); break;
    case 9: info("accept", a[1]); info("acceptback", a[2]); break;
    case 10: mem("flags", a[1], 1); mem("length", a[2], 1); bufs(a[3]); break;
    case 11: if (!after) bufs(a[3]); break;
    case 12: if (!after) { info("to", a[1]); bufs(a[4]); } mem("sent", a[3], 1); break;
    case 13: info("from", a[1]); info("fromback", a[2]); mem("got", a[4], 1); bufs(a[5]); break;
    case 15: bufs(a[2]); mem("size", a[3], 1); break;
    case 18: if (!after) mem("id", a[1], 5); bufs(a[2]); mem("size", a[3], 1); mem("context", a[4], 4); break;
    case 19: if (!after) { mem("id", a[1], 5); mem("data", a[2], 2); } break;
    case 0x100: mem("address", a[2], 6); if (after) { mem("context", a[7], 1); mem("info", a[8], 6); if (good(a[8])) { info("acceptinfo", ((vu32 *)a[8])[2]); info("conninfo", ((vu32 *)a[8])[3]); } } break;
    case 0x103: case 0x105: mem("taken", a[5], 1); if (after) { mem("irp", a[7], 5); } break;
    case 0x104: mem("address", a[2], 6); mem("taken", a[8], 1); if (after) { mem("irp", a[10], 1); if (good(a[10])) mem("irpdata", ((vu32 *)a[10])[0], 8); } break;
    }
}

/** @brief A stub was called. @param n its number @param sp the return
 *         address and the arguments behind it */
void __cdecl vxg_called(vu32 n, vu32 *sp)
{
    vu32 w = what[n], *a = sp + 1, i, k;
    int log = count[n]++ < limit;
    for (k = 0; k < NRET && rets[k].addr; k++) ;
    if (log) {
        puts_("VXG call "); hex(++serial, 4); putc_(' ');
        puts_(w < 20 ? "fn " : w == 0x200 ? "done " : "ev "); hex(w & 0xFF, 2);
        for (i = 0; i < 11; i++) { putc_(' '); hex(a[i], 8); }
        puts_("\r\n");
        shown(w, a, 0);
    }
    if (w < 20 && w != 14 && w != 15 && good(a[0])) ((vu32 *)a[0])[1] = stub_for(((vu32 *)a[0])[1], 0x200);
    if (w == 14 && a[1] < 6) a[2] = stub_for(a[2], 0x100 + a[1]);
    if (!log || k == NRET) return;
    rets[k].addr = sp[0]; rets[k].n = serial; rets[k].what = w;
    for (i = 0; i < 11; i++) rets[k].args[i] = a[i];
    sp[0] = vxg_ret[k];
}

/** @brief A logged call is back. @param k its place @param eax the result
 *  @return where it goes on */
vu32 __cdecl vxg_returned(vu32 k, vu32 eax)
{
    vu32 a = rets[k].addr;
    puts_("VXG ret "); hex(rets[k].n, 4); putc_(' '); hex(eax, 8); puts_("\r\n");
    if (rets[k].what != 1 && rets[k].what != 3) shown(rets[k].what, rets[k].args, 1);
    rets[k].addr = 0;
    return a;
}

/** @brief The control messages. @param r EAX the message */
void __cdecl vxg_control(struct vregs *r)
{
    if (r->eax == DEVICE_INIT) {
        vu32 *t = (vu32 *)td_lookup("MSTCP"), i;
        struct vregs v;
        for (i = 0; i < sizeof(v) / 4; i++) ((vu32 *)&v)[i] = 0;
        v.eax = limit; v.edi = (vu32)"VXGLimit"; vmm_get_profile_hex(&v);
        if (!(v.eflags & VF_CF)) limit = v.eax;
        puts_("VXG table "); hex((vu32)t, 8); puts_("\r\n");
        if (t) for (i = 0; i < 20; i++) { what[i] = i; vxg_prev[i] = t[i]; t[i] = vxg_stub[i]; }
    }
    r->eflags &= ~VF_CF;
}
