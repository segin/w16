/**
 * @file vxl.c
 * @brief VXL.386, a probe VxD of w16's own (test only): a protected-mode
 * NetBIOS provider with no network behind it, and a ring-0 user of the
 * virtual NetBIOS device (device 0014h; ARCHITECTURE.md 12.8,
 * tests/nbprobe.sh).
 *
 * To COM1, each line starting "VXL ": at Device_Init what the device's
 * services answer (Get_Version, Enum, Register of LANA 3 twice, 8, FFh, of
 * a real-mode NetBIOS's 0), at Init_Complete what becomes of its own
 * commands to LANA 3 (itself), 0 (NBSTUB.COM's) and 6 (nobody's), and then
 * every command that comes to LANA 3: the block, whether its pointers
 * were made flat, what they point at.
 *
 * What it does with a command: the first letter of the name in the block:
 * D or a digit: one with bit 7 ends 100 ms later with that return code (D:
 * 0), any other now; I: always now; E: refused with 9; H: one with bit 7
 * stays until it is cancelled. A command that ends has its buffer filled
 * with P, 5 as its length, and other values in most fields of the block.
 */
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

#pragma pack(1)
struct ncb {
    vu8 cmd, ret, lsn, num;
    vu32 buf;
    vu16 len;
    vu8 call[16], name[16], rto, sto;
    vu32 post;
    vu8 lana, cplt, res[14];
};
#pragma pack()

void vxd_call_proc(vu32 proc, struct vregs *r);
void __cdecl vnb_version(struct vregs *r);
void __cdecl vnb_register(struct vregs *r);
void __cdecl vnb_submit(struct vregs *r);
void __cdecl vnb_enum(struct vregs *r);
void __cdecl vmm_time_out(struct vregs *r);
void __cdecl vmm_nest(struct vregs *r);
void __cdecl vmm_nest_end(struct vregs *r);
void __cdecl vmm_ints(struct vregs *r);
void __cdecl vmm_resume(struct vregs *r);
extern vu32 p_ncb, p_time, p_post;

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

#define NHELD 100
static struct ncb *held[NHELD] = { 0 };
static struct ncb mine = { 0 };
static vu8 mine_buf[16] = { 0 };
static volatile vu32 mine_posts = 0;
static vu32 quiet = 0;

/** @brief Text to COM1. */
static void put(const char *s)
{
    for (; *s; s++) {
        while (!(inb(0x3FD) & 0x20)) ;
        outb(0x3F8, *s);
    }
}
/** @brief A blank, a name, a number of d hexadecimal digits. */
static void hex(const char *name, vu32 v, int d)
{
    char t[2];
    t[1] = 0;
    put(" "); put(name); put("=");
    while (d--) { t[0] = "0123456789ABCDEF"[v >> 4 * d & 15]; put(t); }
}
/** @brief A blank, a name, n characters. */
static void text(const char *name, const vu8 *p, int n)
{
    char t[2];
    t[1] = 0;
    put(" "); put(name); put("=");
    while (n--) { t[0] = *p >= ' ' && *p < 127 ? *p : '.'; put(t); p++; }
}
/** @brief A register block of zeros. */
static void zero(struct vregs *r)
{
    vu32 *p = (vu32 *)r, i;
    for (i = 0; i < sizeof *r / 4; i++) p[i] = 0;
}
/** @brief A command's end: the block and its buffer written, its POST. */
static void end(struct ncb *n, vu32 ret, int post)
{
    vu32 i, k = n->cmd & 0x7F;
    struct vregs r;
    if (n->len && n->buf && *(vu32 *)n->res != n->buf)
        for (i = 0; i < 5 && i < n->len; i++) ((vu8 *)n->buf)[i] = 'P';
    n->len = 5; n->lsn = 0x17; n->num = 0x19;
    if (k != 0x17 && k != 0x48 && k != 0x72) for (i = 0; i < 16; i++) n->call[i] = 'R';
    n->name[1] = 'M'; n->rto = 0x71; n->sto = 0x72;
    n->res[12] = 0x5A; n->res[13] = 0xA5;
    n->ret = (vu8)ret; n->cplt = (vu8)ret;
    if (!post || !n->post) return;
    zero(&r);
    r.eax = ret; r.ebx = (vu32)n;
    vxd_call_proc(n->post, &r);
}

/** @brief The time of a pending command (EDX) is over. */
void __cdecl vxl_timeout(struct vregs *r)
{
    struct ncb *n = (struct ncb *)r->edx;
    vu32 i;
    for (i = 0; i < NHELD; i++) if (held[i] == n) {
        held[i] = 0;
        end(n, n->name[0] >= '1' && n->name[0] <= '9' ? n->name[0] - '0' : 0, 1);
        return;
    }
}

/** @brief A line for a command. @param n it */
static void line(struct ncb *n)
{
    vu32 c = n->cmd & 0x7F;
    put("VXL ncb");
    hex("cmd", n->cmd, 2); hex("ret", n->ret, 2); hex("cplt", n->cplt, 2); hex("lsn", n->lsn, 2);
    hex("num", n->num, 2); hex("len", n->len, 4);
    text("name", n->name, 2); hex("rto", n->rto, 2); hex("sto", n->sto, 2);
    put(n->post ? " post" : " nopost");
    if (n == &mine) put(" mine");
    else if (!n->buf) put(" buf=0");
    else if (*(vu32 *)n->res == n->buf) put(" buf=as it was");
    else if (c == 0x35) put(" buf=a block");
    else text("buf", (vu8 *)n->buf, 4);
    if (c == 0x17 || c == 0x48 || c == 0x72) {
        hex("len2", *(vu16 *)n->call, 4);
        if (*(vu32 *)(n->call + 2) == *(vu32 *)(n->res + 4)) put(" buf2=as it was");
        else text("buf2", *(vu8 **)(n->call + 2), 4);
    }
    put("\r\n");
}

/** @brief A command for LANA 3. @param r EBX the block; AL the answer */
void __cdecl vxl_command(struct vregs *r)
{
    struct ncb *n = (struct ncb *)r->ebx;
    struct vregs t;
    vu32 i, c = n->cmd & 0x7F, ret = 0;
    /* (the 40 of one test are not each worth a line) */
    if (n->name[0] == 'H' || c == 0x35) quiet++; else quiet = 0;
    if (quiet < 8) line(n);
    if (c == 0x35) {
        for (i = 0; i < NHELD; i++) if (held[i] && (vu32)held[i] == n->buf) {
            struct ncb *h = held[i];
            held[i] = 0;
            end(h, 0x0B, 1);
            break;
        }
        ret = i == NHELD ? 0x24 : 0;
        n->ret = n->cplt = (vu8)ret;
    } else if (n->name[0] == 'E') {
        ret = 9;
        n->ret = n->cplt = 9;
    } else if (n->cmd & 0x80 && n->name[0] != 'I') {
        for (i = 0; i < NHELD && held[i]; i++) ;
        if (i == NHELD) ret = n->ret = n->cplt = 0x22;
        else {
            n->ret = n->cplt = 0xFF;
            held[i] = n;
            if (n->name[0] != 'H') {
                zero(&t);
                t.eax = 100; t.edx = (vu32)n; t.esi = p_time;
                vmm_time_out(&t);
            }
        }
    } else {
        ret = n->name[0] >= '1' && n->name[0] <= '9' ? n->name[0] - '0' : 0;
        i = n->cmd & 0x80;
        end(n, ret, i);
        if (i) ret = 0;
    }
    r->eax = r->eax & ~0xFFu | ret;
}

/** @brief The POST routine of the probe's own commands. */
void __cdecl vxl_posted(struct vregs *r)
{
    mine_posts++;
    put("VXL posted"); hex("al", r->eax & 0xFF, 2); put(r->ebx == (vu32)&mine ? " own" : " OTHER");
    hex("ret", mine.ret, 2); hex("cplt", mine.cplt, 2); hex("len", mine.len, 4); text("data", mine_buf, 8);
    put("\r\n");
}

/** @brief One command of the probe's own by VNETBIOS_Submit. */
static void ask(vu32 lana, vu32 cmd, int post)
{
    vu32 i;
    vu8 *b = (vu8 *)&mine;
    struct vregs r;
    for (i = 0; i < sizeof mine; i++) b[i] = 0;
    for (i = 0; i < 16; i++) { mine_buf[i] = (vu8)('a' + i); mine.call[i] = 'c'; mine.name[i] = 'n'; }
    mine.name[0] = 'D';
    mine.cmd = (vu8)cmd; mine.lana = (vu8)lana;
    mine.buf = (vu32)mine_buf; mine.len = 8;
    if (post) mine.post = p_post;
    mine_posts = 0;
    zero(&r);
    r.ebx = (vu32)&mine; r.eax = 0x11223344; r.esi = 0x51; r.edi = 0x52; r.ebp = 0x53;
    vnb_submit(&r);
    put("VXL submit"); hex("lana", lana, 2); hex("cmd", cmd, 2); hex("al", r.eax & 0xFF, 2);
    put(r.ebx == (vu32)&mine && r.esi == 0x51 && r.edi == 0x52 && r.ebp == 0x53 ? " kept" : " CHANGED");
    hex("ret", mine.ret, 2); hex("cplt", mine.cplt, 2); hex("posts", mine_posts, 1);
    put("\r\n");
    if (cmd & 0x80 && !(r.eax & 0xFF)) {
        vu32 k;
        for (k = 0; k < 1000000 && *(volatile vu8 *)&mine.cplt == 0xFF; k++) {
            zero(&r); vmm_nest(&r);
            zero(&r); vmm_ints(&r);
            zero(&r); vmm_resume(&r);
            zero(&r); vmm_nest_end(&r);
        }
    }
    put("VXL  then"); hex("ret", mine.ret, 2); hex("cplt", mine.cplt, 2); hex("lsn", mine.lsn, 2);
    hex("len", mine.len, 4); text("data", mine_buf, 8); put(mine.buf == (vu32)mine_buf ? " buf=own" : " buf=CHANGED");
    text("call", mine.call, 2); hex("posts", mine_posts, 1);
    put("\r\n");
}

/** @brief Register a LANA, the answer to COM1. */
static void reg(vu32 lana, vu32 over)
{
    struct vregs r;
    zero(&r);
    r.eax = 0xABCD00u | lana; r.ebx = over; r.edx = p_ncb;
    vnb_register(&r);
    put("VXL register"); hex("lana", lana, 2); hex("over", over, 1);
    hex("eax", r.eax, 8); hex("cf", r.eflags & VF_CF, 1); put("\r\n");
}
/** @brief The LANAs there are, to COM1. */
static void enumerate(void)
{
    struct vregs r;
    zero(&r);
    vnb_enum(&r);
    put("VXL enum"); hex("eax", r.eax, 8); hex("edx", r.edx, 8); hex("cf", r.eflags & VF_CF, 1); put("\r\n");
}

/** @brief The control procedure. */
void __cdecl vxl_control(struct vregs *r)
{
    vu32 msg = r->eax;
    r->eflags &= ~VF_CF;
    if (msg == DEVICE_INIT) {
        struct vregs v;
        zero(&v);
        vnb_version(&v);
        put("\r\nVXL version"); hex("eax", v.eax, 8); hex("ebx", v.ebx, 8); hex("cf", v.eflags & VF_CF, 1); put("\r\n");
        enumerate();
        reg(3, 0); reg(3, 0); reg(3, 1); reg(8, 0); reg(0xFE, 0); reg(0xFF, 0);
        enumerate();
        reg(0, 0);
        enumerate();
    } else if (msg == INIT_COMPLETE) {
        ask(3, 0x15, 0); ask(3, 0x95, 1); ask(3, 0x95, 0);
        ask(6, 0x15, 0); ask(6, 0x95, 1);
        ask(0, 0x15, 0); ask(0, 0x95, 1); ask(0, 0x95, 0); ask(0, 0x32, 0);
        put("VXL ready\r\n");
    } else if (msg == VM_TERMINATE || msg == SYS_VM_TERMINATE || msg == VM_NOT_EXECUTEABLE || msg == CLOSE_VM_NOTIFY) {
        put("VXL control"); hex("msg", msg, 2); put("\r\n");
    }
}
