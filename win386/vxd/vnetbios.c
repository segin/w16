/**
 * @file vnetbios.c
 * @brief w16's VNETBIOS (device 0014h), the virtual NetBIOS device, a
 *        module of WIN386.EXE's W3 table (ARCHITECTURE.md 12.8).
 *
 * From the clean-room behavioural specification of Windows for Workgroups
 * 3.11's VNETBIOS. Its four services are what the network's devices use:
 * protected-mode NetBIOS providers (NETBEUI.386, VNBT.386, NWNBLINK.386)
 * claim a LANA (0-7) with VNETBIOS_Register, and the redirector and the
 * server (VREDIR.386, VSERVER.386) hand Network Control Blocks to it with
 * VNETBIOS_Submit; VNETBIOS_Get_Version and VNETBIOS_Enum answer what is
 * there. Without the device WfW's VRedir and SERVER failed their
 * Sys_Critical_Init (their dynamic link to device 14h's Get_Version found
 * none).
 *
 * Here so far: the four services, a Ring-0 caller's NCB passed straight to
 * the provider registered for its LANA (as the specification's
 * VNETBIOS_Submit does for a protected-mode LANA: the provider completes
 * it and calls its POST routine itself), and the V86 INT 5Ch vector given
 * an IRET when no real-mode NetBIOS is there (as InstallV86Hooks does).
 * Not yet: real-mode (V86) LANAs, which w16's WIN386 does not probe (no
 * real-mode initialisation: every LANA is a protected-mode provider's or
 * none), and the shadowing of NCBs that DOS boxes and Windows programs
 * pass through INT 5Ch and INT 2Ah (their buffers mapped, their POST
 * routines run in their VM): a Ring-0 caller's NCB to a LANA nobody
 * registered gets 23h (NRC_BRIDGE), as the specification's
 * SubmitNcbCore answers a LANA that is neither real-mode nor registered.
 */
#include "w16vxd.h"

void vxd_call_proc(vu32 proc, struct vregs *r);
vu32 __cdecl vmm_alloc_global_v86(vu32 n, vu32 flags);
void __cdecl vmm_get_v86_int_vector(struct vregs *r);
void __cdecl vmm_set_v86_int_vector(struct vregs *r);

#define NLANA       8
#define NRC_BRIDGE  0x23                /* the LANA is not valid */

static vu32 lana_proc[NLANA];           /* each LANA's registered provider (Ring-0 NCB entry) */
static vu32 pm_mask;                    /* LANAs registered by protected-mode providers */
static vu32 v86_mask;                   /* LANAs of a real-mode NetBIOS (none here) */

/**
 * @brief VNETBIOS_Register: AL the LANA (0-7, or FFh: the first free one),
 *        EBX nonzero to take a real-mode LANA over, EDX the provider's NCB
 *        entry (called with EBX an NCB, AL its return code).
 * @return carry clear and EAX the LANA, or carry set (taken, none free:
 *         EAX 8, or AL out of range)
 */
static void reg(struct vregs *r)
{
    vu32 al = r->eax & 0xFF, i;
    r->eax = al;
    r->eflags |= VF_CF;
    if (al < NLANA) {
        if (lana_proc[al] || (!r->ebx && (v86_mask & (1u << al))))
            return;
        i = al;
    } else if (al == 0xFF) {
        for (i = 0; i < NLANA; i++)
            if (!(v86_mask & (1u << i)) && !lana_proc[i])
                break;
        if (i == NLANA) {
            r->eax = NLANA;
            return;
        }
    } else
        return;
    v86_mask &= ~(1u << i);
    lana_proc[i] = r->edx;
    pm_mask |= 1u << i;
    r->eax = i;
    r->eflags &= ~VF_CF;
}

/**
 * @brief VNETBIOS_Submit: EBX a Ring-0 flat NCB (flat buffer and POST
 *        routine). A registered LANA's provider gets it as it is (EBX the
 *        NCB, EBP the current VM's client registers: the caller's EBP).
 * @return AL the immediate return code; EBX, ESI, EDI, EBP kept
 */
static void submit(struct vregs *r)
{
    vu8 *ncb = (vu8 *)r->ebx;
    vu32 lana = ncb[0x30];
    if (lana < NLANA && lana_proc[lana]) {
        struct vregs c = *r;
        vxd_call_proc(lana_proc[lana], &c);
        r->eax = (r->eax & ~0xFFu) | (c.eax & 0xFF);
        r->ecx = c.ecx;
        r->edx = c.edx;
        return;
    }
    /* no provider (and no real-mode NetBIOS): the NCB fails at once */
    ncb[0x01] = NRC_BRIDGE;
    ncb[0x31] = NRC_BRIDGE;
    r->eax = (r->eax & ~0xFFu) | NRC_BRIDGE;
}

/**
 * @brief VNETBIOS's services (device 0014h): 0 Get_Version, 1 Register,
 *        2 Submit, 3 Enum.
 */
void __cdecl vnetbios_service(struct vregs *r)
{
    switch (r->arg) {
    case 0:                             /* Get_Version: 3.10 (the DDB says 3.00) */
        r->eax = 0x030A;
        r->ebx = 1;
        r->eflags &= ~VF_CF;
        break;
    case 1:
        reg(r);
        break;
    case 2:
        submit(r);
        break;
    case 3:                             /* Enum: EAX the providers' LANAs, EDX real-mode ones */
        r->eax = pm_mask;
        r->edx = v86_mask;
        break;
    }
}

/**
 * @brief The V86 INT 5Ch vector when no real-mode NetBIOS is there: an
 *        IRET in global V86 memory (the specification's InstallV86Hooks:
 *        a vector of 0:0 would run whatever lies at address 0), else left
 *        as it is.
 */
static void v86_int5c(void)
{
    struct vregs g;
    vu8 *stub;
    vu32 i;
    /* (every field set: VXDCALL loads the flags from the block too) */
    for (i = 0; i < sizeof g / 4; i++)
        ((vu32 *)&g)[i] = 0;
    g.eax = 0x5C;
    vmm_get_v86_int_vector(&g);
    if ((g.ecx & 0xFFFF) || (g.edx & 0xFFFF))
        return;
    stub = (vu8 *)vmm_alloc_global_v86(1, 0);
    if (!stub)
        return;
    stub[0] = 0xCF;                     /* IRET */
    g.eax = 0x5C;
    g.ecx = (vu32)stub >> 4;
    g.edx = (vu32)stub & 15;
    vmm_set_v86_int_vector(&g);
}

/**
 * @brief The control procedure: Device_Init gives INT 5Ch its IRET when
 *        nothing answers it; every message succeeds (carry clear).
 */
void __cdecl vnetbios_control(struct vregs *r)
{
    if (r->eax == DEVICE_INIT)
        v86_int5c();
    r->eflags &= ~VF_CF;
}
