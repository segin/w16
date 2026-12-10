/* fpu.c - w16 VMM: the coprocessor's and SSE's state, one per VM
 * (ARCHITECTURE.md 12.26).
 *
 * Every VM (the System VM with Windows, each DOS box) has a coprocessor
 * state of its own: the x87 registers and, on a processor with SSE, the
 * XMM registers and MXCSR. Before, the VMM kept none: a DOS program
 * computing in a background box changed the x87 registers under Windows'
 * programs, and SSE could not be used at all (the processor gives an
 * invalid opcode for its instructions until the system sets CR4.OSFXSR).
 *
 * The state is switched lazily, as Windows 3.1's VMCPD does with the x87
 * (the DDK's VMCPD overview: CR0.TS and the "device not available"
 * exception): at a VM switch the VMM sets CR0.TS unless the VM coming in
 * owns the coprocessor; that VM's first x87, SSE or WAIT instruction (CR0.MP
 * set) then takes exception 7, which saves the owner's state, loads the
 * VM's (a VM that never had one starts from FNINIT, MXCSR 1F80h: every
 * SIMD exception masked) and goes on with the instruction. A VM that does
 * not use the coprocessor costs nothing.
 *
 * The state is saved with FNSAVE and loaded with FRSTOR (108 bytes: x87
 * and MMX); with SSE also MXCSR (STMXCSR/LDMXCSR) and XMM0-7 (MOVUPS), the
 * state FXSAVE would hold for SSE. Not FXSAVE itself: under DOSBox-X's
 * Pentium III, FXSAVE and FXRSTOR between two VMs lost both VMs' x87
 * registers (tests/sseprobe.sh; with FNSAVE and FRSTOR each kept its own).
 * DOSBox-X also raises exception 7 for x87 instructions only, not for WAIT
 * or SSE's (Intel's processors raise it for all of them), so there an SSE
 * instruction right after a switch uses the previous VM's XMM registers
 * until the VM's first x87 instruction (the test programs FNOP
 * before their SSE).
 * With CPUID's FXSR (EDX bit 24) CR4.OSFXSR (bit 9) is set, so that SSE
 * instructions work in V86 mode and for DPMI clients; with SSE (EDX bit
 * 25) also CR4.OSXMMEXCPT (bit 10): an unmasked
 * SIMD floating-point exception is exception 13h (#XM), which goes to a
 * protected-mode client's exception handler (DPMI 0203h) like any fault,
 * and in V86 mode, where vector 13h would be the BIOS's disk interrupt,
 * as an invalid opcode (INT 6: what the program would get under plain DOS,
 * where CR4 is clear). Without a coprocessor (CR0.EM set) nothing here runs. CR4 and CR0.MP are
 * put back as they were when the VMM returns to real mode, with the System
 * VM's state loaded.
 * UNVERIFIED: whether Windows 3.1's VMCPD gives a new VM a fresh state or
 * a copy of the System VM's (w16: fresh); 3.1 itself predates SSE.
 * Sources: Intel's architecture manuals (CR0.TS/MP/EM, CR4.OSFXSR and
 * OSXMMEXCPT, CPUID, FNSAVE/FRSTOR, MOVUPS, STMXCSR, #NM and #XM); the DDK's Virtual
 * Device Adaptation Guide (VMCPD).
 */
#include "vmm.h"

#define CR0_MP  0x02
#define CR0_EM  0x04
#define CR0_TS  0x08
#define CR4_OSFXSR      0x200
#define CR4_OSXMMEXCPT  0x400

static int lazy;                        /* per-VM state on */
static int fx;                          /* FXSR: CR4.OSFXSR set */
static int sse;                         /* SSE: MXCSR in a fresh state */
static struct vm *owner;                /* whose state the coprocessor holds */
static u32 orig_cr4, orig_cr0_mp;
static int cr4_set;
static u32 n_ts, n_nm, n_swap;          /* switches with TS set, #NM taken, states swapped */

#define SSE_AT 112                      /* MXCSR and XMM0-7 after FNSAVE's 108 bytes */

static void save(struct vm *v)
{
    if (sse) fpu_sse_save(v->fpu_area + SSE_AT);
    fpu_fnsave(v->fpu_area);
    v->fpu_ok = 1;
}

static void load(struct vm *v)
{
    if (v->fpu_ok) {
        fpu_frstor(v->fpu_area);
        if (sse) fpu_sse_load(v->fpu_area + SSE_AT);
        return;
    }
    fpu_fninit();
    if (sse) fpu_ldmxcsr(0x1F80);
}

/* at the VMM's start, before the System VM runs: its state is what the
 * coprocessor holds */
void fpu_init(void)
{
    u32 cr0 = get_cr0(), edx = 0;
    if (cr0 & CR0_EM) {
        trace("VMM: no coprocessor (CR0.EM): one state for all VMs\n");
        return;
    }
    if (cpuid_ok()) edx = cpuid1_edx();
    fx = (edx >> 24) & 1;
    sse = fx && ((edx >> 25) & 1);
    if (fx) {
        orig_cr4 = get_cr4();
        set_cr4(orig_cr4 | CR4_OSFXSR | (sse ? CR4_OSXMMEXCPT : 0));
        cr4_set = 1;
    }
    orig_cr0_mp = cr0 & CR0_MP;
    set_cr0((cr0 | CR0_MP) & ~CR0_TS);
    owner = &sysvm;
    lazy = 1;
    trace("VMM: coprocessor state per VM (FNSAVE%s)\n", sse ? ", SSE on: MXCSR and XMM0-7 too" : "");
}

/* vmm_switch: n is the current VM now */
void fpu_switch(struct vm *n)
{
    if (!lazy) return;
    if (n == owner) clts();
    else {
        set_cr0(get_cr0() | CR0_TS);
        n_ts++;
    }
}

/* exception 7 (#NM): 1 if it was the switch's (the instruction goes on) */
int fpu_nm(void)
{
    if (!lazy) return 0;
    clts();
    n_nm++;
    if (owner != cur_vm) {
        n_swap++;
        if (owner) save(owner);
        load(cur_vm);
        owner = cur_vm;
    }
    return 1;
}

/* a VM gone: its state with it */
void fpu_vm_gone(struct vm *v)
{
    if (owner == v) owner = NULL;
    v->fpu_ok = 0;
}

/* an unmasked SIMD floating-point exception in V86 mode: the vector the
 * program is given (see above) */
int fpu_xm_v86_vector(void)
{
    return 6;
}

/* the VMM returns to real mode: the System VM's state loaded, CR4 and
 * CR0.MP as they were */
void fpu_exit(void)
{
    if (lazy)
        trace("VMM: coprocessor: %d switches with CR0.TS set, %d #NM, %d states swapped\n",
              n_ts, n_nm, n_swap);
    if (lazy) {
        clts();
        if (owner != &sysvm) {
            if (owner) save(owner);
            load(&sysvm);
            owner = &sysvm;
        }
        if (!orig_cr0_mp) set_cr0(get_cr0() & ~CR0_MP);
        lazy = 0;
    }
    if (cr4_set) set_cr4(orig_cr4);
    cr4_set = 0;
}
