/* vxq.c - VXQ.386, a probe VxD for the virtual COM port device (VCD,
 * device 000Eh; ARCHITECTURE.md 12.32), w16's own, test only. Loaded with
 * "device=vxq.386" under Windows 3.1's WIN386, Windows for Workgroups'
 * or w16's, it writes one line per result to port E9h (QEMU's debugging
 * console: both COM ports stay free), every line starting "VXQ ".
 *
 * SYSTEM.INI [vxq]:
 *   vport=N    at Sys_Critical_Init, VCD's service 3 (virtualize port) for
 *              port N, twice, with a list of twenty procedures that log
 *              what they get and do what a plain device does with it
 *   vmask=N    the procedures of that list left out (bit n: entry n is 0)
 *   vflags=N   EBX of that call (default 1); vextra=N its EDX (default 0)
 *   hooks=1    SHELL's services 1, 3 and 4, VCD's 1 and 4 to 8 and
 *              VPICD's 1 are hooked: what goes in and comes out logged;
 *              hooks=2 VCD's PM API, the procedure it hands out and VPICD's
 *              PM API (the bimodal interrupt handlers), hooks=3 both;
 *              hooks=4 more: VMM's Adjust_Execution_Time (and, during that
 *              procedure, Schedule_Global_Event, Set_Global_Time_Out)
 *   ports=1    at Init_Complete: which of 3F8h-3FFh, 2F8h-2FFh are trapped
 *
 * The API (V86 and protected mode, device 7E56h; COMT, tests/apps/comt.c,
 * calls it), AX the function:
 *   1  DS:DX a text: a line of the log, with the VM's number
 *   2  DX a port: AL what the hardware has there (not the VM's view)
 *   3  DX a port, BL: written to the hardware
 *   4  DS:DX a block {service, eax, ebx, ecx, edx, esi}: VCD's service
 *      called so (EBX 1000h + n: the handle of VM n), the result logged
 *   5  BX a flag: set; 6: AX is 1 when it is set (COMT waits with it)
 *   7  BX an IRQ: VPICD's status of it, logged
 *   8  BX a port number: Set_Device_Focus for VCD, this VM and that port
 *   9  AX the milliseconds since Windows started
 *   10 DS:DX four words: the supervisor-mode address of COMTW's wrapper of
 *      VPICD's supervisor-mode API and where VPICD's own goes; put in the
 *      next bimodal structure VPICD's API installs (hooks=2)
 * Handles are logged as "VMn", other values as they are; of a message's
 * texts only the lengths.
 * Sources: the Windows 3.1 DDK's Virtual Device Adaptation Guide (VCD,
 * SHELL, VPICD, Hook_Device_Service). Nothing comes from Microsoft's code.
 */
#include <stdarg.h>
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

void __cdecl vxd_call_proc(vu32 proc, struct vregs *r);
#define S(n) void __cdecl n(struct vregs *r);
S(vmm_get_cur_vm) S(vmm_get_sys_vm) S(vmm_map_flat) S(vmm_get_time) S(vmm_profile_dec)
S(vmm_install_io) S(vmm_hook_svc) S(vmm_hook_pm_api) S(vmm_system_control)
S(vpicd_set_req) S(vpicd_clear_req) S(vpicd_phys_eoi) S(vpicd_irq_status)
S(vcd_0) S(vcd_1) S(vcd_2) S(vcd_3) S(vcd_4) S(vcd_5) S(vcd_6) S(vcd_7) S(vcd_8)
extern vu32 vxq_ptab[20], vxq_htab[16];

/* ---- the log ---- */
static vu32 vms[32] = { 1 };            /* the VMs seen: handles, by VM number */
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
/** @brief A value: "VMn" for a VM's handle, "ptr" for a ring-0 address, else hexadecimal. */
static void val(vu32 v)
{
    int i;
    for (i = 1; i < 32; i++)
        if (v > 0x1000 && vms[i] == v) { puts_("VM"); num(i); return; }
    if (v > 0x80000000u && v < 0xFFFF0000u) puts_("ptr"); else num(v);
}
static void LOG(const char *f, ...)
{
    va_list a;
    va_start(a, f);
    puts_("VXQ ");
    for (; *f; f++) {
        if (*f != '%') { putc_(*f); continue; }
        switch (*++f) {
        case 'b': hex(va_arg(a, vu32), 2); break;
        case 'v': val(va_arg(a, vu32)); break;
        case 's': puts_(va_arg(a, const char *)); break;
        default: num(va_arg(a, vu32)); break;
        }
    }
    putc_('\n');
    va_end(a);
}
#define CF(r) ((r)->eflags & VF_CF ? 1u : 0u)

static vu32 cur_ebp = 1;                /* the client's registers of the call under way */
static void clr(struct vregs *r)
{
    vu32 *p = (vu32 *)r, i;
    for (i = 0; i < sizeof(*r) / 4; i++) p[i] = 0;
    r->ebp = cur_ebp;
}
static vu32 cur_vm(void)
{
    struct vregs s;
    clr(&s); vmm_get_cur_vm(&s);
    return s.ebx;
}
static void see_vm(vu32 vm)
{
    vu32 id = CB_VMID(vm);
    if (id && id < 32) vms[id] = vm;
}
/** @brief SYSTEM.INI [vxq] key's number, or def (init messages only). */
static vu32 setting(const char *key, vu32 def)
{
    struct vregs s;
    clr(&s);
    s.eax = def; s.esi = (vu32)"vxq"; s.edi = (vu32)key;
    vmm_profile_dec(&s);
    return (s.eflags & (VF_CF | VF_ZF)) ? def : s.eax;
}

/* ---- a port virtualised by this device ---- */
static vu32 vport = 1, vps_calls = 1, comh = 1, cbase = 1;
static vu32 list[20] = { 1 };
static const char *const vps_name[20] = {
    "Control", "Hw_Int", "Virt_Int", "EOI", "Mask_Change", "IRET",
    "In_RxTxB", "Out_RxTxB", "In_IER", "Out_IER", "In_IIR", "Out_IIR", "In_LCR", "Out_LCR",
    "In_MCR", "Out_MCR", "In_LSR", "Out_LSR", "In_MSR", "Out_MSR"
};
static const char *is(vu32 a, vu32 b, const char *t) { return a == b ? t : "other"; }
/** @brief One of the twenty procedures: logged, then the plain thing done. */
static void vps(int n, struct vregs *r)
{
    struct vregs s;
    vu32 v = 0, log = vps_calls++ < 3000, irqh = n < 6 ? *(vu32 *)(r->esi + 0x20) : 0;
    if (n >= 6) {
        if (r->ecx & 4) outb(r->edx, r->eax & 0xFF);
        else { v = inb(r->edx); r->eax = (r->eax & ~0xFFu) | v; }
        if (log)
            LOG("vps %s ebx %v ecx %x edx %x esi %s al %b", vps_name[n], r->ebx, r->ecx, r->edx,
                is(r->esi, comh, "com"), r->eax & 0xFF);
    } else if (n == 1) {                /* the interrupt: the cause read, passed to the owner */
        vu32 iir = inb(cbase + 2), own = *(vu32 *)(r->esi + 0x1C);
        if (log)
            LOG("vps Hw_Int eax %s esi %s iir %b owner %v", is(r->eax, irqh, "irq"), is(r->esi, comh, "com"), iir, own);
        clr(&s); s.eax = r->eax; s.ebx = own;
        if (own) vpicd_set_req(&s); else vpicd_phys_eoi(&s);
    } else if (n == 3) {
        if (log) LOG("vps EOI eax %s ebx %v esi %s", is(r->eax, irqh, "irq"), r->ebx, is(r->esi, comh, "com"));
        clr(&s); s.eax = r->eax; s.ebx = r->ebx; vpicd_clear_req(&s);
        clr(&s); s.eax = r->eax; vpicd_phys_eoi(&s);
    } else if (n == 0) {
        if (log) LOG("vps Control eax %x ebx %v edx %v esi %s", r->eax, r->ebx, r->edx, is(r->esi, comh, "com"));
    } else if (log)
        LOG("vps %s eax %s ebx %v ecx %x esi %s cf %x", vps_name[n], is(r->eax, irqh, "irq"), r->ebx,
            n == 4 ? r->ecx : 0, is(r->esi, comh, "com"), CF(r));
    r->eflags &= ~VF_CF;
}
#define V(n) void __cdecl vxq_vps_##n(struct vregs *r) { vps(n, r); }
V(0) V(1) V(2) V(3) V(4) V(5) V(6) V(7) V(8) V(9) V(10) V(11) V(12) V(13) V(14) V(15) V(16) V(17) V(18) V(19)

/** @brief The port structure's fields other devices rely on (COMBUFF). */
static void com_fields(vu32 h, vu32 n)
{
    vu32 *p = (vu32 *)h;
    LOG("com%x: number %x irq %x base %x owner %v irq handle %s list %s auto %x name %s", n,
        p[1] & 0xFF, (p[1] >> 8) & 0xFF, p[6], p[7], p[8] ? "set" : "0", is(p[15], (vu32)list, "ours"), p[3],
        ((char *)(h + 0x10))[0] == 'C' ? "COM" : "none");
}

static void virtualize(vu32 n, vu32 flags)
{
    struct vregs s;
    clr(&s);
    s.eax = n; s.ebx = flags; s.ecx = 0x20; s.edx = setting("vextra", 0); s.esi = (vu32)list;
    vcd_3(&s);
    LOG("VCD_Virtualize_Port %x: cf %x eax %v", n, CF(&s), s.eax);
    if (!CF(&s)) {
        comh = s.eax;
        com_fields(comh, n);
    }
}

/* ---- the hooks ---- */
static vu16 watch[4] = { 1 };
static vu32 watch_lin = 1;
static vu32 hooked[16] = { 1 };
static const char *const hook_name[16] = {
    "SHELL_Resolve_Contention", "SHELL_SYSMODAL_Message", "SHELL_Message",
    "VCD svc 1", "VCD svc 2", "VCD svc 4", "VCD svc 5", "VCD svc 6", "VCD svc 7", "VCD svc 8",
    "VPICD_Virtualize_IRQ", "VCD API", "VPICD API", "Adjust_Execution_Time",
    "Schedule_Global_Event", "Set_Global_Time_Out"
};
static const vu32 hook_id[16] = {
    0x170001, 0x170003, 0x170004, 0xE0001, 0xE0002, 0xE0004, 0xE0005, 0xE0006, 0xE0007, 0xE0008, 0x30001, 0xE, 3,
    0x10037, 0x1000E, 0x1003C
};
static vu32 msg_cb = 1;
extern char vxq_msgcb[];
#pragma aux vxq_msgcb "*"
/** @brief SHELL_Message's callback, on its way to the device that gave it. */
void __cdecl vxq_msg_done(struct vregs *r)
{
    LOG("SHELL_Message's callback: eax %x", r->eax);
    if (msg_cb > 1) vxd_call_proc(msg_cb, r);
}

/** @brief A text's length: all the log says of it. */
static vu32 len(vu32 p) { vu32 n = 0; if (p) while (n < 1000 && ((char *)p)[n]) n++; return n; }

static vu32 loss = 1;
/** @brief The serial driver's "port lost" byte. */
static void loss_in(void)
{
    if (loss > 1) LOG("  the driver's byte is %b", *(vu8 *)loss);
}

/** @brief An API call's registers, all 32 bits. */
static void api_regs(const char *who, const char *when, struct client_regs *c)
{
    LOG("%s %s eax %x ebx %x ecx %x edx %x esi %x edi %x ds %x es %x cf %x", who, when, c->eax, c->ebx, c->ecx,
        c->edx, c->esi, c->edi, c->ds, c->es, c->eflags & 1);
}
/** @brief The bimodal interrupt structure at ES:DI of a call of VPICD's API. */
static void api_mem(struct client_regs *c, vu32 n)
{
    struct vregs s;
    vu32 i;
    vu16 *p;
    clr(&s); s.ebp = (vu32)c; s.eax = 0x3804;   /* Client_ES, Client_ESI: the base below */
    {
        vu32 esi = c->esi;
        c->esi = 0;
        vmm_map_flat(&s);
        c->esi = esi;
    }
    if (s.eax == 0xFFFFFFFFu) return;
    p = (vu16 *)(s.eax + (c->edi & 0xFFFF));
    puts_("VXQ   es:");
    hex(c->edi & 0xFFFF, 4);
    for (i = 0; i < n / 2; i++) { putc_(' '); hex(p[i], 4); }
    putc_('\n');
}
extern char vxq_cb[];
#pragma aux vxq_cb "_*"
vu32 vxq_cb_orig = 1;
static vu32 cb_n = 1, in_cb = 1, adj = 1;
/** @brief The serial driver called the procedure VCD gave it. */
void __cdecl vxq_cb_log(vu32 *r)
{
    in_cb = 1;
    if (cb_n++ > 60) return;
    LOG("callback: edi %x esi %x ebp %x ebx %x edx %x ecx %x eax %x fl %x stack %x %x %x %x, %v runs", r[0], r[1], r[2], r[4],
        r[5], r[6], r[7], r[8] & 0xFFF, r[9], r[10], r[11], r[12], cur_vm());
}

/** @brief ... and it is done. */
void __cdecl vxq_cb_done(vu32 *r)
{
    in_cb = 0;
    if (cb_n <= 60) LOG("callback done: esi %x ebx %x eax %x fl %x", r[1], r[4], r[7], r[8] & 0xFFF);
}

/** @brief A hooked service: what goes in logged, the service, what comes out. */
static void hook(int n, struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    char nm[9];
    int i;
    if (n >= 13) {
        if (in_cb || (n == 13 && adj++ < 4))
            LOG("%s%s: eax %x ebx %v", in_cb ? "  in the callback " : "", hook_name[n], r->eax, r->ebx);
        vxd_call_proc(hooked[n], r);
        return;
    }
    if (n >= 11) {
        vu32 fn = (n == 11 ? c->edx : c->eax) & 0xFFFF;
        api_regs(hook_name[n], "in ", c);
        if (n == 12 && (fn == 1 || fn == 2)) api_mem(c, 0x38);
        if (n == 11 && fn == 4) {
            /* the byte VCD tells the driver with that it lost the port:
             * DS:SI a structure of the driver's, DI the byte's offset */
            struct vregs s;
            clr(&s); s.ebp = (vu32)c; s.eax = 0x3C04;
            vmm_map_flat(&s);
            loss = s.eax == 0xFFFFFFFFu ? 0 : ANY_VM(r->ebx, s.eax + (c->edi & 0xFFFF));
            loss_in();
        }
        vxd_call_proc(hooked[n], r);
        if (n == 11) loss_in();
        api_regs(hook_name[n], "out", c);
        if (n == 12 && (fn == 1 || fn == 2)) api_mem(c, 0x38);
        if (n == 12 && fn == 1 && watch[0] && !(c->eflags & 1)) {
            vu32 esi = c->esi, *w;
            struct vregs s;
            clr(&s); s.ebp = (vu32)c; s.eax = 0x3804; c->esi = 0;
            vmm_map_flat(&s);
            c->esi = esi;
            w = (vu32 *)(s.eax + (c->edi & 0xFFFF) + 0x28);
            *(vu32 *)watch_lin = *w;
            *w = ((vu32)watch[0] << 16) | watch[1];
            watch[0] = 0;
        }
        if (n == 11 && fn == 4 && !(c->eflags & 1) && (c->ecx & 0xFFFF)) {
            vxq_cb_orig = c->edi;
            c->edi = (vu32)vxq_cb;
        }
        return;
    }
    if (n == 0) {
        for (i = 0; i < 8; i++) nm[i] = ((char *)r->esi)[i];
        nm[8] = 0;
        LOG("%s: owner %v contender %v device \"%s\" now %v", hook_name[n], r->eax, r->ebx, nm, cur_vm());
    } else if (n == 1 || n == 2) {
        LOG("%s: %v flags %x text %x caption %x callback %s", hook_name[n], r->ebx, r->eax,
            len(r->ecx), len(r->edi), n == 2 && r->esi ? "yes" : "no");
        if (n == 2 && r->esi) { msg_cb = r->esi; r->esi = (vu32)vxq_msgcb; }
    } else if (n == 10) {
        struct vid *d = (struct vid *)r->edi;
        LOG("%s: irq %x options %x hw %s virt %s eoi %s mask %s iret %s time-out %x", hook_name[n], d->irq, d->options,
            d->hw_int_proc ? "yes" : "no", d->virt_int_proc ? "yes" : "no", d->eoi_proc ? "yes" : "no",
            d->mask_change_proc ? "yes" : "no", d->iret_proc ? "yes" : "no", d->iret_time_out);
    } else
        LOG("%s in: eax %v ebx %v edx %v", hook_name[n], r->eax, r->ebx, r->edx);
    vxd_call_proc(hooked[n], r);
    LOG("  %s out: cf %x eax %v ebx %v", hook_name[n], CF(r), r->eax, r->ebx);
}
#define H(n) void __cdecl vxq_hook_##n(struct vregs *r) { hook(n, r); }
H(0) H(1) H(2) H(3) H(4) H(5) H(6) H(7) H(8) H(9) H(10) H(11) H(12) H(13) H(14) H(15)

static void hook_all(vu32 what)
{
    struct vregs s;
    int i;
    for (i = 0; i < 16; i++) {
        if (i == 4 || !(what & (i >= 13 ? 4 : i >= 11 ? 2 : 1))) continue;    /* (VCD's 2: too many calls) */
        clr(&s);
        s.esi = vxq_htab[i];
        s.eax = hook_id[i];
        if (i == 11 || i == 12) vmm_hook_pm_api(&s); else vmm_hook_svc(&s);
        hooked[i] = s.esi;
        if (CF(&s) && (i < 5 || i > 9)) LOG("no %s", hook_name[i]);
    }
}

/* ---- the API ---- */
static vu32 flags = 1;
struct svcblk { vu32 svc, eax, ebx, ecx, edx, esi; };
static vu32 arg_ptr(void)
{
    struct vregs s;
    clr(&s);
    s.eax = 0x3C14;                     /* Client_DS, Client_EDX */
    vmm_map_flat(&s);
    return s.eax;
}
/** @brief The block's service of VCD called, its result logged. */
static void call_vcd(struct svcblk *b)
{
    struct vregs s;
    vu32 vm = b->ebx >= 0x1000 && b->ebx < 0x1020 ? vms[b->ebx - 0x1000] : b->ebx;
    clr(&s);
    s.eax = b->eax == 0xC0C0 ? comh : b->eax;
    s.ebx = vm; s.ecx = b->ecx; s.edx = b->edx; s.esi = b->esi;
    switch (b->svc) {
    case 0: vcd_0(&s); break;
    case 1: vcd_1(&s); break;
    case 2: vcd_2(&s); break;
    case 3: s.esi = (vu32)list; vcd_3(&s); break;
    case 4: vcd_4(&s); break;
    case 5: vcd_5(&s); break;
    case 6: vcd_6(&s); break;
    case 7: vcd_7(&s); break;
    case 8: vcd_8(&s); break;
    default: return;
    }
    LOG("svc %x (%x %v %x %x): cf %x eax %v ebx %v ecx %v edx %v", b->svc, b->eax, vm, b->ecx, b->edx,
        CF(&s), s.eax, s.ebx, s.ecx, s.edx);
    if (b->svc == 2) loss_in();
    if (b->svc == 2 && comh && b->eax == vport) LOG("  its structure's owner %v", ((vu32 *)comh)[7]);
}

/** @brief The API: Client_AX the function (above). */
void __cdecl vxq_api_proc(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    struct vregs s;
    vu32 vm = r->ebx;
    cur_ebp = r->ebp;
    see_vm(vm);
    c->eflags &= ~VF_CF;
    switch (c->eax & 0xFFFF) {
    case 1: LOG("vm%x %s", CB_VMID(vm), (char *)arg_ptr()); break;
    case 2: c->eax = (c->eax & ~0xFFu) | inb(c->edx & 0xFFFF); break;
    case 3: outb(c->edx & 0xFFFF, c->ebx & 0xFF); break;
    case 4: call_vcd((struct svcblk *)arg_ptr()); break;
    case 5: flags |= 1u << (c->ebx & 31); break;
    case 6: c->eax = (c->eax & 0xFFFF0000u) | ((flags >> (c->ebx & 31)) & 1); break;
    case 7:
        clr(&s); s.eax = c->ebx & 0xFFFF; vpicd_irq_status(&s);
        LOG("vm%x irq %x status %x cf %x", CB_VMID(vm), c->ebx & 0xFFFF, s.ecx, CF(&s));
        break;
    case 8:
        clr(&s); s.eax = SET_DEVICE_FOCUS; s.ebx = vm; s.edx = 0xE; s.esi = c->ebx & 0xFFFF;
        vmm_system_control(&s);
        LOG("vm%x focus com%x: cf %x", CB_VMID(vm), c->ebx & 0xFFFF, CF(&s));
        break;
    case 9:
        clr(&s); vmm_get_time(&s);
        c->eax = (c->eax & 0xFFFF0000u) | (s.eax & 0xFFFF);
        break;
    case 10: {
        vu32 i, ds = c->ds, dx = c->edx;
        vu16 *w = (vu16 *)arg_ptr();
        for (i = 0; i < 4; i++) watch[i] = w[i];
        c->ds = watch[2]; c->edx = watch[3];
        watch_lin = arg_ptr();
        c->ds = (vu16)ds; c->edx = dx;
        break;
    }
    default: c->eflags |= VF_CF;
    }
}

void __cdecl vxq_control(struct vregs *r)
{
    struct vregs s;
    vu32 i;
    r->eflags &= ~VF_CF;
    cur_ebp = r->ebp;
    switch (r->eax) {
    case SYS_CRITICAL_INIT:
        for (i = 0; i < 32; i++) vms[i] = 0;
        clr(&s); vmm_get_sys_vm(&s); vms[1] = s.ebx;
        watch[0] = 0;
        flags = loss = vps_calls = comh = in_cb = adj = cb_n = 0;
        clr(&s); vcd_0(&s);
        LOG("VCD_Get_Version: eax %x cf %x", s.eax, CF(&s));
        hook_all(setting("hooks", 0));
        for (i = 0; i < 20; i++) list[i] = (setting("vmask", 0) >> i) & 1 ? 0 : vxq_ptab[i];
        vport = setting("vport", 0);
        cbase = vport == 2 ? 0x2F8 : 0x3F8;
        if (vport) {
            virtualize(vport, setting("vflags", 1));
            virtualize(vport, 1);
            virtualize(0, 1);
            virtualize(9, 1);
        }
        break;
    case DEVICE_INIT:
        if (comh) com_fields(comh, vport);
        break;
    case INIT_COMPLETE:
        if (comh) com_fields(comh, vport);
        for (i = 1; i <= 5; i++) {
            clr(&s); s.eax = i; s.ebx = 0xEEEE; vcd_2(&s);
            LOG("VCD_Get_Focus com%x: cf %x ebx %v", i, CF(&s), s.ebx);
        }
        for (i = 3; i <= 4; i++) {
            clr(&s); s.eax = i; vpicd_irq_status(&s);
            LOG("irq %x: status %x cf %x", i, s.ecx, CF(&s));
        }
        if (setting("ports", 0))
            for (i = 0; i < 16; i++) {
                vu32 p = (i < 8 ? 0x3F8 : 0x2F8) + (i & 7);
                clr(&s); s.edx = p; s.esi = vxq_ptab[6];
                vmm_install_io(&s);
                LOG("port %x trapped: %x", p, CF(&s));
            }
        break;
    case CREATE_VM:
        see_vm(r->ebx);
        LOG("Create_VM %x", CB_VMID(r->ebx));
        break;
    case DESTROY_VM:
        LOG("Destroy_VM %x", CB_VMID(r->ebx));
        break;
    case SYSTEM_EXIT:
        LOG("System_Exit");
        break;
    }
}
