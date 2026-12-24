/**
 * @file vxj.c
 * @brief VXJ.386, a probe VxD of w16's own (test only): what a protocol
 *        driver of Windows for Workgroups 3.11 says to NDIS 3.0 (NDIS.386,
 *        device 0028h), NDIS to it, and which settings it reads.
 *
 * Black box: arguments and structures that cross the interface; never a
 * driver's code. Packets only by their first bytes, the headers. To COM1,
 * each line starting "VXJ ":
 *   call N FROM ndis SVC dwords    a service of NDIS's, FROM the caller
 *   call N FROM hand PROC dwords   NDIS calls a protocol's procedure
 *   ret N eax                      its return
 *   mem ...                        a structure an argument points at
 *   ini FROM SVC "section" "key" eax edx        a setting, and what came
 * [386Enh] limits: 40h calls of each kind.
 */
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

#define NSTUB 256
#define NRET  64
#define LIMIT 0x60

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

void __cdecl vmm_hook_service(struct vregs *r);
void __cdecl ndis_version(struct vregs *r);
extern vu32 vxj_prev[NSTUB], vxj_stub[NSTUB], vxj_ret[NRET];

/** a stub: device << 16 | service, or FF0000h | protocol << 8 | procedure */
static vu32 what[NSTUB], count[NSTUB], nstub, nprot, serial;
static struct { vu32 addr, n, what, args[10]; } rets[NRET];

static void putc_(int c)
{
    int i;
    for (i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) ;
    outb(0x3F8, c);
}
static void puts_(const char *s) { while (*s) putc_(*s++); }
static void hex(vu32 v, int n) { while (n--) putc_("0123456789abcdef"[(v >> (n * 4)) & 15]); }
static int good(vu32 p) { return p >= 0x80000000 && p < 0xFFF00000; }

/** @brief A structure. @param nm its name @param p where @param n dwords */
static void mem(const char *nm, vu32 p, int n)
{
    int i;
    if (!good(p)) return;
    puts_("VXJ  mem "); puts_(nm); putc_(' '); hex(p, 8); putc_(':');
    for (i = 0; i < n; i++) { putc_(' '); hex(((vu32 *)p)[i], 8); }
    puts_("\r\n");
}
/** @brief A string, 40 characters at most. */
static void str(vu32 p)
{
    int i;
    putc_('"');
    if (good(p)) for (i = 0; i < 40 && ((char *)p)[i] >= ' '; i++) putc_(((char *)p)[i]);
    putc_('"');
}
/** @brief A new stub. @param prev what it stands before @return its place */
static vu32 stub(vu32 w, vu32 prev)
{
    if (nstub == NSTUB) return prev;
    what[nstub] = w; vxj_prev[nstub] = prev;
    return vxj_stub[nstub++];
}

/** @brief The structures of a call. @param after it is back */
static void shown(vu32 w, vu32 *a, int after)
{
    vu32 s = w & 0xFFFF;
    if (w >> 16 == 0x28) switch (s) {
    case 0x16: case 0x1C: case 0x18: case 0x1E: mem("status", a[0], 1); mem("out", a[1], 1); break;
    case 0x29: mem("status", a[0], 1); mem("handle", a[1], 1); if (!after) mem("chars", a[2] + 6, 12); break;
    case 0x2B: mem("status", a[0], 1); mem("openerr", a[1], 1); mem("handle", a[2], 1); mem("medium", a[3], 1);
               if (!after) { mem("media", a[4], 6); mem("name", a[8], 2); if (good(a[8])) { puts_("VXJ  str "); str(((vu32 *)a[8])[1]); puts_("\r\n"); } } break;
    case 0x2C: mem("status", a[0], 1); break;
    case 0x2D: mem("status", a[0], 1); if (!after) mem("packet", a[2], 16); break;
    case 0x2E: mem("status", a[0], 1); mem("packet", a[5], 12); mem("got", a[6], 1); break;
    case 0x30: mem("status", a[0], 1); mem("request", a[2], 12); if (good(a[2])) mem("data", ((vu32 *)a[2])[8], 4); break;
    case 0x1B: case 0x21: mem("out1", a[1], 1); mem("out2", a[2], 1); mem("out3", a[3], 1); break;
    }
    else if (w >> 16 == 0xFF && !after) switch (s & 0xFF) {
    case 6: mem("header", a[2], 4); mem("look", a[4], 7); break;
    case 5: mem("request", a[1], 12); break;
    case 8: mem("info", a[2], 2); break;
    }
}

/** @brief A stub was called. @param n its number @param sp the return
 *         address and the arguments behind it @param r the registers */
void __cdecl vxj_called(vu32 n, vu32 *sp, struct vregs *r)
{
    vu32 w = what[n], *a = sp + 1, i, k, dev = w >> 16;
    int log = count[n]++ < LIMIT || dev == 1;
    if (dev == 0x28 && (w & 0xFFFF) == 0x29 && good(a[2])) {
        /* a protocol's procedures: stubs in their places. The structure has no
           gaps: version (2 bytes), 4 bytes, ten procedures, the name's length,
           room and place */
        vu32 *c = (vu32 *)(a[2] + 6);
        shown(w, a, 0);
        puts_("VXJ protocol "); hex(nprot, 1); putc_(' '); hex(sp[0], 8); putc_(' '); str(c[11]); puts_("\r\n");
        for (i = 0; i < 10; i++) if (good(c[i])) c[i] = stub(0xFF0000 | nprot << 8 | i, c[i]);
        nprot++;
    }
    for (k = 0; k < NRET && rets[k].addr; k++) ;
    if (!log) return;
    /* (settings of [386Enh], everybody's, and of [Network] are left out) */
    if (dev == 1 && (!r->esi || !good(r->esi) || (*(vu32 *)r->esi | 0x20202020) == 0x7774656E
        || w == 0x100B3 && sp[0] < 0x80283000)) return;
    ++serial;
    if (dev != 1) {
        puts_("VXJ call "); hex(serial, 4); putc_(' '); hex(sp[0], 8); puts_(dev == 0xFF ? " hand " : " ndis "); hex(w & 0xFFFF, 4);
        for (i = 0; i < 10; i++) { putc_(' '); hex(a[i], 8); }
        puts_("\r\n");
        shown(w, a, 0);
    }
    if (k == NRET) return;
    rets[k].addr = sp[0]; rets[k].n = serial; rets[k].what = w;
    for (i = 0; i < 10; i++) rets[k].args[i] = a[i];
    if (dev == 1) { rets[k].args[0] = r->esi; rets[k].args[1] = r->edi; rets[k].args[2] = r->eax; rets[k].args[3] = r->edx; }
    sp[0] = vxj_ret[k];
}

/** @brief A logged call is back. @param k its place @param r the registers
 *  @return where it goes on */
vu32 __cdecl vxj_returned(vu32 k, struct vregs *r)
{
    vu32 a = rets[k].addr, w = rets[k].what;
    if (w >> 16 == 1) {
        puts_("VXJ ini "); hex(a, 8); putc_(' '); hex(w & 0xFF, 2); putc_(' '); str(rets[k].args[0]); putc_(' ');
        str(rets[k].args[1]); puts_(" default "); hex(rets[k].args[2], 8); puts_(" gave "); hex(r->eax, 8);
        puts_(r->eflags & VF_CF ? " c" : ""); puts_(r->eflags & VF_ZF ? " z " : " ");
        if ((w & 0xFF) == 0xB3 || (w & 0xFF) == 0xB4) str(r->edx);
        puts_("\r\n");
    } else {
        puts_("VXJ ret "); hex(rets[k].n, 4); putc_(' '); hex(r->eax, 8); puts_("\r\n");
        shown(w, rets[k].args, 1);
    }
    rets[k].addr = 0;
    return a;
}

/** @brief Put a stub before a service. @param dev @param svc */
static void hook(vu32 dev, vu32 svc)
{
    struct vregs r;
    vu32 i, n = nstub, s = stub(dev << 16 | svc, 0);
    for (i = 0; i < sizeof r / 4; i++) ((vu32 *)&r)[i] = 0;
    r.eax = dev << 16 | svc; r.esi = s;
    vmm_hook_service(&r);
    if (r.eflags & VF_CF) { nstub = n; puts_("VXJ no "); hex(dev << 16 | svc, 8); puts_("\r\n"); return; }
    vxj_prev[n] = r.esi;
}

/** @brief The control messages. @param r EAX the message */
void __cdecl vxj_control(struct vregs *r)
{
    static const vu8 nd[] = { 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x20, 0x21, 0x23, 0x24, 0x25, 0x27, 0x29,
                              0x2B, 0x2C, 0x2D, 0x2E, 0x30 };
    static const vu8 vm[] = { 0xAB, 0xAF, 0xB1, 0xB3, 0xB4 };
    vu32 i;
    if (r->eax == SYS_CRITICAL_INIT) {
        for (i = 0; i < sizeof nd; i++) hook(0x28, nd[i]);
        for (i = 0; i < sizeof vm; i++) hook(1, vm[i]);
        puts_("VXJ hooked\r\n");
    }
    r->eflags &= ~VF_CF;
}
