/**
 * @file vxld.c
 * @brief VXLD.386, a probe VxD of w16's own (test only): what Windows for
 * Workgroups' VXDLDR.386 answers, to compare Microsoft's and w16's
 * (tests/vxdldr.sh). At Device_Init and at Init_Complete it calls every
 * service with the drivers of tests/vxd/d32.asm, C:\D32\*.D32. To COM1, each
 * line starting "VXLD ". Addresses are not shown, only that there is one.
 * [386Enh] VXLDList=1: only which drivers are loaded.
 */
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

void __cdecl vmm_profile_dec(struct vregs *r);
void __cdecl ldr_0(struct vregs *r);
void __cdecl ldr_1(struct vregs *r);
void __cdecl ldr_2(struct vregs *r);
void __cdecl ldr_3(struct vregs *r);
void __cdecl ldr_4(struct vregs *r);
void __cdecl ldr_5(struct vregs *r);

#define R16(p) (*(vu16 *)(p))
#define R32(p) (*(vu32 *)(p))

static void put(char c)
{
    int i;
    for (i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) ;
    outb(0x3F8, c);
}
static void text(const char *s) { while (*s) put(*s++); }
static void hex(vu32 v, int n)
{
    put(' ');
    while (n--)
        put("0123456789abcdef"[v >> n * 4 & 15]);
}
/** @brief A number, or that it is an address. */
static void value(vu32 v)
{
    if (v >= 0x80000000)
        text(" addr");
    else
        hex(v, 8);
}

static struct vregs q = { 1 };

static vu32 setting(const char *name)
{
    struct vregs p;
    p.eax = 0;
    p.esi = 0;                                  /* [386Enh] */
    p.edi = (vu32)name;
    p.eflags = 0;
    vmm_profile_dec(&p);
    return p.eax;
}

/** @brief A call: its registers, which of them changed. @return carry */
static int call(void (__cdecl *svc)(struct vregs *), const char *what, vu32 eax, vu32 ebx, vu32 edx)
{
    struct vregs r;
    r.eax = eax;
    r.ebx = ebx;
    r.ecx = 0x33333333;
    r.edx = edx;
    r.esi = 0x55555555;
    r.edi = 0x66666666;
    r.ebp = 0x77777777;
    r.eflags = VF_CF;
    svc(&r);
    text("\r\nVXLD ");
    text(what);
    text(r.eflags & VF_CF ? ": carry" : ": ok");
    text(" eax");
    value(r.eax);
    if (r.edx != edx) {
        text(" edx");
        value(r.edx);
    }
    if (r.ebx != ebx || r.ecx != 0x33333333 || r.esi != 0x55555555 || r.edi != 0x66666666 || r.ebp != 0x77777777)
        text(" others changed");
    q = r;
    return r.eflags & VF_CF;
}

/** @brief A driver's record, what it knows itself. @param state 0 read, 1 started, 2
 * unloaded: an object that has been given back is not looked at (Microsoft's
 * leaves its address there, w16's 0) */
static void record(const vu8 *d, int state)
{
    const vu8 *b = (const vu8 *)R32(d + 5), *o = (const vu8 *)R32(d + 0x17), *s;
    vu32 i, k, n = R32(d + 0x13), sum;
    int kind, gone;
    text("\r\nVXLD   record");
    hex(d[4], 2);
    hex(R16(d + 9), 4);
    put(' ');
    text((const char *)R32(d + 0x0B));
    hex(R32(d + 0x0F), 8);
    hex(n, 2);
    text(o == d + 0x1B ? " here" : " elsewhere");
    for (i = 0; i < n; i++, o += 16) {
        text("\r\nVXLD   object");
        hex(i + 1, 2);
        kind = (int)R32(o + 8);
        gone = kind > 16 ? state > 0 : kind != 5 && kind != 6 && state > 1;
        if (gone)
            text(" gone");
        else
            value(R32(o));
        hex(R32(o + 4), 8);
        hex(R32(o + 8), 8);
        hex(R32(o + 12), 8);
        if ((i == 2 || i == 4) && !gone) {
            /* (without the address in it) */
            for (s = (const vu8 *)R32(o), k = sum = 0; k < R32(o + 4); k++)
                if (i == 2 || k < 0xFF0 || k > 0xFF3)
                    sum = (sum << 1 | sum >> 31) + s[k];
            text(" sum");
            hex(sum, 8);
            if (i == 4) {
                text(" fixup");
                hex(R32(s + 0xFF0) - (vu32)s, 8);
            }
        }
    }
    if (state < 2) {
        const vu8 *p = (const vu8 *)R32(b + 0x2C);
        text("\r\nVXLD   ddb flags");
        hex(R16(b + 0x0A), 4);
        text(" next");
        value(R32(b));
        text(" report");
        for (i = 0; i < 4; i++)
            hex(R32(p + i * 4), 2);
        value(R32(p + 0x10));
        value(R32(p + 0x14));
        hex(R32(p + 0x18), 8);
    }
}

static void list(void)
{
    vu32 n = 0;
    const vu8 *d;
    call(ldr_5, "5", 0x11111111, 0, 0);
    for (d = (const vu8 *)q.eax; d && n < 20; d = (const vu8 *)R32(d), n++) {
        text(n ? ", " : "; ");
        text((const char *)R32(d + 0x0B));
        hex(d[4], 1);
    }
}

#define DIR "C:\\D32\\"
#define LOAD(file, start) call(ldr_1, "1 " file, start, 0x22222222, (vu32)(DIR file))

static void everything(void)
{
    static const vu8 nothing[64] = { 0 };
    vu8 *d;
    call(ldr_0, "0", 0x11111111, 0x22222222, 0x44444444);
    list();
    LOAD("NOTHERE.D32", 1);
    LOAD("REFUSE.D32", 1);
    list();
    LOAD("STATIC.D32", 1);
    LOAD("DDK400.D32", 1);
    LOAD("DDK2FF.D32", 1);
    LOAD("DDK300.D32", 0);
    if (!(q.eflags & VF_CF))
        call(ldr_4, "4", 0x11111111, 0x22222222, q.edx);
    LOAD("SOURCE5.D32", 1);
    LOAD("PAGED.D32", 1);
    LOAD("PAGE1.D32", 1);
    LOAD("SHORT.D32", 1);
    /* a file that ends in the middle of its pages: Microsoft's takes it, w16's does not */
    if (!LOAD("CUT.D32", 0))
        ldr_4(&q);
    LOAD("TEXT.D32", 1);
    call(ldr_1, "1 VXDLDR.386", 1, 0x22222222, (vu32)"C:\\WINDOWS\\SYSTEM\\VXDLDR.386");
    list();

    /* in two steps */
    if (!LOAD("T.D32", 0)) {
        d = (vu8 *)q.edx;
        record(d, 0);
        list();
        call(ldr_3, "3", 0x11111111, 0x22222222, (vu32)d);
        record(d, 1);
        list();
        call(ldr_3, "3 again", 0x11111111, 0x22222222, (vu32)d);
        LOAD("T.D32", 1);
        call(ldr_2, "2 by number", 0x11111111, 0x22227FE0, 0x44444444);
        record(d, 2);
        list();
        call(ldr_2, "2 again", 0x11111111, 0x22227FE0, 0x44444444);
        /* the data that stays */
        if (R32(R32(d + 0x17) + 2 * 16))
            *(vu8 *)R32(R32(d + 0x17) + 2 * 16) = 'S';
        if (!LOAD("T.D32", 1)) {
            text((vu8 *)q.edx == d ? " the same" : " another");
            record((vu8 *)q.edx, 1);
            R32(R32(q.eax + 0x2C) + 0x0C) = 1;
            call(ldr_2, "2 refused", 0x11111111, 0x22227FE0, 0x44444444);
            record(d, 1);
            R32(R32(R32(d + 5) + 0x2C) + 0x0C) = 0;
        }
        LOAD("OTHER.D32", 1);
        list();
        LOAD("WRAP.D32", 1);
        if (!(q.eflags & VF_CF))
            record((vu8 *)q.edx, 1);
        LOAD("NOID.D32", 1);
        list();
        call(ldr_2, "2 tnoident", 0x11111111, 0x22220000, (vu32)"tnoident");
        call(ldr_2, "2 TNoIdentX", 0x11111111, 0x22220000, (vu32)"TNoIdentX");
        call(ldr_2, "2 TNo", 0x11111111, 0x22220000, (vu32)"TNo");
        list();
        call(ldr_2, "2 TWrapped", 0x11111111, 0x22220000, (vu32)"TWrapped");
        call(ldr_2, "2 TDrvName", 0x11111111, 0x22220000, (vu32)"TDrvName");
        list();
        call(ldr_2, "2 by number", 0x11111111, 0x22227FE3, 0x44444444);
        call(ldr_2, "2 by number", 0x11111111, 0x22227FE3, 0x44444444);
        list();
    }
    if (!LOAD("NEW.D32", 0)) {
        call(ldr_4, "4", 0x11111111, 0x22222222, q.edx);
        list();
    }
    call(ldr_3, "3 nothing", 0x11111111, 0x22222222, (vu32)nothing);
    call(ldr_4, "4 nothing", 0x11111111, 0x22222222, (vu32)nothing);
}

/** @brief Microsoft's RMM.D32, which IOS.386 loads: read, not started. */
static void real_one(void)
{
    const vu8 *d, *o;
    vu32 i;
    if (call(ldr_1, "1 RMM.D32", 0, 0x22222222, (vu32)"C:\\WINDOWS\\SYSTEM\\RMM.D32"))
        return;
    d = (const vu8 *)q.edx;
    text("\r\nVXLD   module ");
    text((const char *)R32(d + 0x0B));
    hex(R16(d + 9), 4);
    hex(R32(d + 0x13), 2);
    for (i = 0, o = (const vu8 *)R32(d + 0x17); i < R32(d + 0x13); i++, o += 16) {
        text("\r\nVXLD   object");
        value(R32(o));
        hex(R32(o + 4), 8);
        hex(R32(o + 8), 8);
    }
    call(ldr_4, "4", 0x11111111, 0x22222222, (vu32)d);
}

/** @brief The control procedure. */
void __cdecl vxld_control(struct vregs *r)
{
    r->eflags &= ~VF_CF;
    if (r->eax == DEVICE_INIT || r->eax == INIT_COMPLETE) {
        text(r->eax == DEVICE_INIT ? "\r\nVXLD device init" : "\r\nVXLD init complete");
        if (!setting("VXLDList")) {
            everything();
            real_one();
        } else
            list();                     /* (what IOS has loaded) */
        text("\r\nVXLD end\r\n");
    }
}
