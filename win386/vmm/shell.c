/* shell.c - w16 VMM: the SHELL device (0017h; Windows 3.1's W3 module
 * WSHELL), part of the VMM module for now (ARCHITECTURE.md 12.10): DOS
 * VMs for WINOLDAP (WINOA386.MOD, the MS-DOS Prompt and every DOS program
 * started from Windows).
 *
 * SHELL's protected-mode API takes the function in DX (not AX). What
 * WINOA386 calls and gets back, observed under Windows 3.1 with VXS.386
 * (tests/vxd/vxs.asm, tests/vxsrun.sh; the WIN386 handover note, step 6):
 *   0   the version: AX 030Ah, EBX the System VM's handle;
 *   9   ES:DI a block whose 48-bit pointer at +8 (offset, then selector)
 *       is WINOA386's event procedure (1547h:0000h; +4 was 0Fh); EAX,
 *       EBX, ECX back 0 (nonzero: a TSR's name, see shell_api), EDX
 *       back 007Bh: a flat data selector (base 0, 4 GB, ring 3), through
 *       which WINOA386 reads the event records below;
 *   3   create a VM: ES:DI a block (+08h, +0Eh, +14h three 48-bit
 *       pointers, offset then selector: the program's path, its command
 *       tail, the start-up directory, which SHELL turns into linear
 *       addresses in place; +1Eh, +20h the foreground and background
 *       priorities, 100 and 50; +2Eh the title), EAX back the new VM's
 *       handle; Create_VM (EBX the new VM, ESI the block's linear
 *       address, EDI WINOA386's DI);
 *   5   give VM EBX the focus: Set_Device_Focus for VKD, VDD and VMD
 *       (ESI 0F20h, EDI the caller's EDI) to it, or, for a windowed one,
 *       VKD's only (VDD's and VMD's stay with the System VM); the
 *       execution focus; a suspended VM is resumed (VM_Resume), a new
 *       one starts (VM_Critical_Init, VM_Init); a full-screen VM that
 *       loses the focus to the System VM is suspended (VM_Suspend);
 *       EAX 0;
 *   6   the VM's flags: EAX the bits, ECX which (bit 0 windowed); 7 a
 *       status word SHELL keeps in the block (EAX, the low bits);
 *   15h WINOA386's window (ESI) for the VM just created. SHELL calls the
 *       event procedure (hwnd, message, wParam, lParam: a far call in the
 *       System VM, on the VMM's locked stack: 0087h:0FF2h after the
 *       arguments) for its events, lParam the linear address of an event
 *       record (72 bytes apart; +8 the VM's handle, +0Ch the window, +10h
 *       a dword whose low word is wParam, +14h the message; the first two
 *       dwords SHELL's own) that the following calls hand back in EDI:
 *       414h a hot key in a full-screen VM (wParam 1: Alt+Enter), 41Ah the
 *       VM's display changed (windowed; +12h 0 or 20h), 418h the VM's
 *       program has ended;
 *   0Ch an event record handed back; 16h EDX 0; 4 destroy the VM EBX
 *       (Destroy_VM); 0Ah nothing seen.
 * When the VM's program ends: VM_Terminate, VM_Suspend,
 * VM_Not_Executeable, the three devices' focus and the execution focus
 * back to the System VM, then event 418h; WINOA386 then gives the System
 * VM the focus (5), calls 6, 16h, 0Ch and destroys the VM (4).
 * UNVERIFIED: the meaning of the other block fields and registers (PIF
 * settings: EAX 1902h, EBX F0h, ECX 207CFh at function 3), and what
 * Windows 3.1 returns for failures. Sources for the names: the Windows
 * 3.1 DDK's Virtual Device Adaptation Guide (.tools/docs/vdag31: the
 * control messages, Set_Device_Focus's ESI flags and EDI, the VMM
 * services named above).
 */
#include "vmm.h"

#define SHELL_WINDOWED  0x0001          /* function 6's bit 0 */
extern int dpmi_verbose;

/* SHELL's view of a DOS VM */
struct shvm {
    struct shvm *next;
    struct vm *vm;
    u32 block;                          /* WINOA386's block (function 3), linear */
    int idle_detect;                    /* the PIF's Detect Idle Time (+01h bit 10h) */
    u32 flags;                          /* function 6 */
    u32 flags2;                         /* function 6 with CX FFFFh */
    u32 ended_posted, end_waits;
    int hk_pending;                     /* a hot key's event not acted on (function 5) */
    char title[32];                     /* function 3's block +2Eh: the window's title */
    u32 hwnd;                           /* function 15h */
    u16 caller_ds;                      /* function 3's ES: the creating WINOA386's data segment */
    u32 cb_sel, cb_off;                 /* function 9: its event procedure */
    int pif_excl;                       /* the block's +00h bit 01h: Exclusive */
    u32 fl;                             /* the block's flags (+00h), as SHELL_GetVMInfo gives them */
    int held;                           /* function 7's 10h: suspended until it is clear again */
    u32 hotkey;                         /* the PIF's shortcut key (VKD's handle), 0 none */
    struct cregs clip;                  /* INT 2Fh 17xxh under way: the box's registers */
    int clip_busy;                      /* 1 asked, 2 answered */
    u32 clip_answer;                    /* DX:AX */
};
#define BF_EXCLUSIVE  0x00000001u       /* the block's flags */
#define BF_BACKGROUND 0x00000002u
#define BF_WINDOWED   0x00000004u
#define BF_SUSPENDED  0x00000010u
#define BF_HOTKEY     0x00004000u
#define BF_CLOSE      0x40000000u

/* the PIF's Exclusive holds while the VM is full screen (sh_mode) */
static void sh_mode(struct shvm *s)
{
    s->vm->exclusive = s->pif_excl && !(s->flags & SHELL_WINDOWED);
}
static struct shvm *shvms;
static int last_fault;                  /* the last event posted was a fault's (41Bh) */
static u32 next_sel, next_off;          /* function 9's procedure, for the next VM */

/* event records WINOA386 reads through the flat selector (ring 3: their
 * page is made user-accessible), as Windows 3.1's (above). UNVERIFIED:
 * what WINOA386 reads of them */
#pragma pack(1)
struct shev { u32 own1, own2, vm; u16 hwnd, zero; u32 data; u16 msg; u8 rest[0x48 - 0x16]; };
#pragma pack()
#define NEVENTS 32
static struct shev *evs;
static struct shev *sw_rec;             /* the last switching key's record (event 41Eh) */
static u32 ev_next;
/* what the VMM keeps with a record, out of ring 3's reach */
static struct evk { int kind; u32 cb, ref, text, title, flags; } evk[NEVENTS];
#define EK_MESSAGE 1                    /* SHELL_Message: cb is told the button */
#define EK_CLIP    2                    /* INT 2Fh 17xxh (event 417h) */
static struct shev *ev_rec(u32 lin, int kind);
static void ev_answer(struct shev *e, u32 answer, int failed);

static int is_command(const char *p);
static void put_banner(struct vm *v);
static void post(struct vm *v, u32 msg, u32 wparam);
static void focus3(struct vm *v, u32 edi, int all);

static struct shvm *sh_of(struct vm *v)
{
    struct shvm *s;
    for (s = shvms; s; s = s->next)
        if (s->vm == v) return s;
    return NULL;
}

/* SHELL's hot keys, active in the DOS VMs only (VKD_Local_Disable_Hot_Key
 * for the System VM: Windows has these keys itself). A hot key in a DOS
 * VM becomes event 414h for its WINOA386, wParam the key's number
 * (Windows 3.1: 1 for Alt+Enter). VKD's shift bits are w16's (vkd.c):
 * Shift 1, Ctrl 2, Alt 4; the mask in the high word */
extern char shell_hk_entry[];
#pragma aux shell_hk_entry "_*"
struct hk { u8 scan; u32 shift; u32 code; };
#define HK_ALTENTER 1
#define HK_ALTTAB   2
#define HK_ALTESC   3
#define HK_CTRLESC  4
#define HK_ALTSPACE 5
static const struct hk hks[] = {
    { 0x1C, 0x00070004, HK_ALTENTER },
    { 0x0F, 0x00070004, HK_ALTTAB },
    { 0x01, 0x00070004, HK_ALTESC },
    { 0x01, 0x00070002, HK_CTRLESC },
    { 0x39, 0x00070004, HK_ALTSPACE },
};
#define NHKS (sizeof(hks) / sizeof(hks[0]))
static u32 hk_handle[NHKS];
/* the block's flags that reserve each for the DOS program (the PIF's
 * Reserve Shortcut Keys), in hks' order */
static const u32 hk_reserve[NHKS] = { 0x100, 0x20, 0x40, 0x800, 0x80 };
/* the shortcut keys of programs: function 15h */
#define HK_GLOBAL 0x100                 /* + its place in hk_global */
#define HK_VM     0x10000               /* + the VM's ID */
#define NGLOBAL 32
static struct { u32 handle, mods; } hk_global[NGLOBAL];
static u32 switch_key;                  /* the switching key being acted on (function 10h) */
static u32 switch_wnd;                  /* function 10h's first ECX */
/* Alt+Tab held in a full-screen VM: function 10h's titles (below) */
static struct vm *sw_vm;                /* the VM it was pressed in */
static u32 sw_calls;                    /* function 10h calls so far */
static int sw_wait;                     /* a call waits (made again: vxdapi_again) */
static u32 sw_tabs, sw_base;            /* Tab presses (the hot key again), at the call */
static int sw_esc;                      /* Esc pressed (Alt+Esc's hot key) */
static u32 sw_ebx, sw_ecx;              /* the window shown */
static u16 sw_screen[80 * 25];          /* the VM's text screen under the title */
static int sw_saved;
static u8 sw_cursor;                    /* CRTC 0Ah as it was */
static int sw_to_windows;               /* let go on a Windows window (function 0Ch) */

static void define_hot_keys(void)
{
    struct svcregs s;
    u32 i;
    for (i = 0; i < sizeof(hks) / sizeof(hks[0]); i++) {
        memset(&s, 0, sizeof(s));
        s.eax = hks[i].scan | (0xFF << 8);      /* normal or extended */
        s.ebx = hks[i].shift;
        s.ecx = 1;                              /* on the press */
        s.esi = (u32)shell_hk_entry;
        s.edx = hks[i].code;
        if (!vxd_service_call(0x000D, 0x01, &s) || (s.eflags & EFL_CF)) continue;
        hk_handle[i] = s.eax;
        s.ebx = VMH(&sysvm);
        vxd_service_call(0x000D, 0x04, &s);     /* VKD_Local_Disable_Hot_Key: EAX the key */
    }
}

/** @brief A shortcut key as a PIF has it (+18h, function 15h's block): the
 *         scan code, the shift keys (3 Shift, 4 Ctrl, 8 Alt), their mask.
 *         Not for the System VM, whose USER has its own.
 *  @return VKD's handle, 0 if there is none; *mods its shift keys (VKD's) */
static u32 define_shortcut(const u16 *b, u32 code, u32 *mods)
{
    struct svcregs s;
    u32 m = ((b[1] & 3) ? 1 : 0) | ((b[1] & 4) ? 2 : 0) | ((b[1] & 8) ? 4 : 0);
    if (!(b[0] & 0xFF)) return 0;
    memset(&s, 0, sizeof(s));
    s.eax = (b[0] & 0xFF) | (0xFF << 8);
    s.ebx = 0x00070000u | m;
    s.ecx = 1;
    s.esi = (u32)shell_hk_entry;
    s.edx = code;
    if (!vxd_service_call(0x000D, 0x01, &s) || (s.eflags & EFL_CF)) return 0;
    s.ebx = VMH(&sysvm);
    vxd_service_call(0x000D, 0x04, &s);
    if (mods) *mods = m;
    return s.eax;
}

static void remove_shortcut(u32 *h)
{
    struct svcregs s;
    if (!*h) return;
    memset(&s, 0, sizeof(s));
    s.eax = *h;
    vxd_service_call(0x000D, 0x02, &s);         /* VKD_Remove_Hot_Key */
    *h = 0;
}

/** @brief Hot key hk with the shift keys mods (VKD's) to Windows: the System
 *         VM gets the focus, the shift keys down and the key's press. */
static void key_to_windows(u32 hk, u32 mods)
{
    static const u8 scan[3] = { 0x2A, 0x1D, 0x38 };     /* Shift, Ctrl, Alt */
    static u8 keys[3];
    struct svcregs k;
    u32 i;
    focus3(&sysvm, 0, 1);
    vm_set_focus(&sysvm);
    memset(&k, 0, sizeof(k));
    k.esi = (u32)keys;
    for (i = 0; i < 3; i++) if (mods & (1u << i)) keys[k.ecx++] = scan[i];
    if (k.ecx) vxd_service_call(0x000D, 0x07, &k);  /* VKD_Force_Keys */
    memset(&k, 0, sizeof(k));
    k.eax = hk;
    k.ebx = VMH(&sysvm);
    k.ecx = mods;
    vxd_service_call(0x000D, 0x05, &k);             /* VKD_Reflect_Hot_Key */
}

/* the hot key's callback (VKD: EAX the scan code, EDX our number), in
 * whatever VM is running: for the VM with the keyboard */
void __cdecl shell_hot_key(struct svcregs *r)
{
    struct vm *v = vm_focus;
    r->eflags &= ~EFL_CF;
    /* Tab again while the title shows, or Esc (function 10h) */
    if (sw_vm && switch_key == HK_ALTTAB) {
        if (r->edx == HK_ALTTAB) sw_tabs++;
        else if (r->edx == HK_ALTESC) sw_esc = 1;
        return;
    }
    if (v == &sysvm || !sh_of(v)) return;
    trace("SHELL: hot key %d in VM %d\n", r->edx, v->id);
    if (r->edx >= HK_VM) {
        /* a box's own shortcut key: its WINOA386 comes to the front (event
         * 414h, wParam 2) */
        struct shvm *t;
        for (t = shvms; t && (u32)t->vm->id != r->edx - HK_VM; t = t->next)
            ;
        if (t && t->hwnd && t->vm != v) post(t->vm, 0x414, 2);
        return;
    }
    if (r->edx >= HK_GLOBAL) {
        /* a Windows program's: USER acts on it, the box as at Ctrl+Esc */
        struct shvm *s = sh_of(v);
        u32 i = r->edx - HK_GLOBAL;
        if (i >= NGLOBAL || !hk_global[i].handle) return;
        key_to_windows(r->ebx, hk_global[i].mods);
        if (!(s->flags & SHELL_WINDOWED) && !v->suspended) {
            v->suspended = 1;
            vxd_send(VM_SUSPEND, v, 1, 0, 0);
        }
        return;
    }
    if (sh_of(v)->hk_pending) return;   /* the key repeated */
    sh_of(v)->hk_pending = 1;
    if (r->edx == HK_ALTENTER) {
        post(v, 0x414, 0x00010000u | r->edx);
        return;
    }
    /* a switching key in a DOS VM (Windows 3.1, VXSH: Alt+Tab, then Alt+Esc
     * in the full-screen MS-DOS Prompt): Alt+Tab begins message mode for
     * the VM (control message 10h, ECX 1), both give the System VM the
     * execution focus, suspend the VM (VM_Suspend, EDX 0 after Alt+Tab, 1
     * after Alt+Esc) and post event 41Eh, wParam 0, for its WINOA386, which
     * then asks function 10h which key it was. Ctrl+Esc: 3.1 posted no
     * event that VXSH saw (WINOA386 gave the System VM the focus itself,
     * function 5): UNVERIFIED, here the same event as Alt+Esc */
    if (r->edx == HK_CTRLESC) {
        /* Ctrl+Esc (Windows 3.1: the Task List over Windows, no event
         * VXSH saw; WINOA386 then gave the System VM the focus with
         * function 5, EAX 1): the System VM gets the devices' focus and
         * the keys, Ctrl down and the Esc press (VKD_Force_Keys,
         * VKD_Reflect_Hot_Key), so USER opens its Task List and WINOA386
         * is deactivated. UNVERIFIED how Windows 3.1 does it */
        static const u8 ctrl_down = 0x1D;
        struct svcregs k;
        struct shvm *s = sh_of(v);
        u32 hk = r->ebx;
        focus3(&sysvm, 0, 1);
        vm_set_focus(&sysvm);
        if (!(s->flags & SHELL_WINDOWED) && !v->suspended) {
            v->suspended = 1;
            vxd_send(VM_SUSPEND, v, 1, 0, 0);
        }
        memset(&k, 0, sizeof(k));
        k.esi = (u32)&ctrl_down;
        k.ecx = 1;
        vxd_service_call(0x000D, 0x07, &k);     /* VKD_Force_Keys */
        memset(&k, 0, sizeof(k));
        k.eax = hk;
        k.ebx = VMH(&sysvm);
        k.ecx = 2;                              /* Ctrl (w16's SS_CTRL) */
        vxd_service_call(0x000D, 0x05, &k);     /* VKD_Reflect_Hot_Key */
        s->hk_pending = 0;
        return;
    }
    if (!(sh_of(v)->flags & SHELL_WINDOWED) && r->edx == HK_ALTSPACE) {
        /* Alt+Space in a full-screen VM: the program's (UNVERIFIED what
         * Windows 3.1 does there) */
        struct svcregs k;
        memset(&k, 0, sizeof(k));
        k.eax = r->ebx;
        k.ebx = VMH(v);
        k.ecx = 4;
        vxd_service_call(0x000D, 0x05, &k);     /* VKD_Reflect_Hot_Key */
        sh_of(v)->hk_pending = 0;
        return;
    }
    if ((sh_of(v)->flags & SHELL_WINDOWED) && r->edx == HK_ALTESC) {
        /* Alt+Esc in a window: nothing (Windows 3.1: the MS-DOS Prompt's
         * window stayed active, the screen as it was; UNVERIFIED whether
         * the program in it gets the keys) */
        sh_of(v)->hk_pending = 0;
        return;
    }
    if (sh_of(v)->flags & SHELL_WINDOWED) {
        /* in a window (Windows 3.1: Alt+Tab from the MS-DOS Prompt's
         * window showed USER's switch box over Windows; let go, Program
         * Manager active; Alt+Space opened the window's control menu, as
         * for any window): the keys are Windows', as Ctrl+Esc's above -
         * the System VM gets the keyboard, Alt down and the key's press,
         * and USER switches. UNVERIFIED how Windows 3.1 does it */
        static const u8 alt_down = 0x38;
        struct svcregs k;
        struct shvm *s = sh_of(v);
        u32 hk = r->ebx;
        focus3(&sysvm, 0, 1);
        vm_set_focus(&sysvm);
        memset(&k, 0, sizeof(k));
        k.esi = (u32)&alt_down;
        k.ecx = 1;
        vxd_service_call(0x000D, 0x07, &k);     /* VKD_Force_Keys */
        memset(&k, 0, sizeof(k));
        k.eax = hk;
        k.ebx = VMH(&sysvm);
        k.ecx = 4;                              /* Alt (w16's SS_ALT) */
        vxd_service_call(0x000D, 0x05, &k);     /* VKD_Reflect_Hot_Key */
        s->hk_pending = 0;
        return;
    }
    switch_key = r->edx;
    if (r->edx == HK_ALTTAB) {
        vxd_send(BEGIN_MESSAGE_MODE, v, 0, 0, 0);
        sw_vm = v;
        sw_calls = sw_tabs = 0;
        sw_wait = sw_esc = 0;
        sw_to_windows = 0;
    }
    vm_set_focus(&sysvm);
    {
        struct shvm *s = sh_of(v);
        if (!(s->flags & SHELL_WINDOWED) && !v->suspended) {
            v->suspended = 1;
            vxd_send(VM_SUSPEND, v, r->edx == HK_ALTTAB ? 0 : 1, 0, 0);
        }
    }
    post(v, 0x41E, 0);
}

void shell_init(void)
{
    evs = kmalloc(NEVENTS * sizeof(*evs));       /* more than a page: page aligned */
    if (evs) make_user((u32)evs, NEVENTS * sizeof(*evs));
    define_hot_keys();
}

/* the VDD: a windowed VM's screen has changed (event 41Ah; the record's
 * +12h: 20h when the cursor moved, as Windows 3.1's varied 0 and 20h) */
int shell_display_changed(struct vm *v, int cursor)
{
    /* (not before WINOA386 has its window for the VM, function 15h, and
     * the VM runs: a VM windowed from its start changed nothing yet) */
    struct shvm *s = sh_of(v);
    if (!s || !s->hwnd || !v->started) return 0;
    post(v, 0x41A, cursor ? 0x00200000u : 0);
    return 1;
}

/* SHELL's event: WINOA386's procedure in the System VM, (hwnd, msg,
 * wParam, lParam = the record) */
struct postarg { u32 msg, wparam; struct vm *vm; u32 gen; u32 data; int norec; struct evk k; };

static void post_now(struct vm *sys, void *arg)
{
    struct postarg *a = arg;
    /* the VM it was for, not another made since in its slot */
    struct shvm *s = a->vm->gen == a->gen && a->vm->id ? sh_of(a->vm) : NULL;
    struct shev *e;
    u16 args[5];
    struct cregs back;
    (void)sys;
    memset(&back, 0, sizeof(back));
    if (!s || !s->cb_sel || !evs) {
        if (a->k.kind == EK_MESSAGE && a->k.cb) {       /* (nobody to show it) */
            struct svcregs c;
            memset(&c, 0, sizeof(c));
            c.edx = a->k.ref;
            c.eflags = EFL_CF;
            vmm_call_proc(a->k.cb, &c);
        }
        kfree(a);
        return;
    }
    e = &evs[ev_next++ % NEVENTS];
    if (e == sw_rec) sw_rec = NULL;     /* (its slot used again) */
    if (evk[e - evs].kind) ev_answer(e, 0, 1);  /* (never answered) */
    memset(e, 0, sizeof(*e));
    evk[e - evs] = a->k;
    e->vm = VMH(a->vm);
    e->hwnd = (u16)s->hwnd;
    e->data = a->data;
    e->msg = (u16)a->msg;
    if (a->msg == 0x41E) sw_rec = e;    /* (function 0Ch) */
    args[0] = (u16)s->hwnd;
    args[1] = (u16)a->msg;
    args[2] = (u16)a->wparam;
    args[3] = a->norec ? 0 : (u16)((u32)e >> 16);
    args[4] = a->norec ? 0 : (u16)(u32)e;
    trace("SHELL: event %x (%x) for VM %d to %x:%x\n", a->msg, a->wparam,
          a->vm->id, s->cb_sel, s->cb_off);
    dpmi_pm_farcall(s->cb_sel, s->cb_off, args, 5, &back);
    /* (the procedure's answer: PostMessage's. Only these wait for one) */
    if (a->k.kind && !AX(&back)) ev_answer(e, 0, 1);
    kfree(a);
}

/** @brief The record at lin (function 0Ch's EDI and others'), if it is one
 *         of that kind that waits for its answer. */
static struct shev *ev_rec(u32 lin, int kind)
{
    u32 i;
    if (!evs || lin < (u32)evs || lin >= (u32)(evs + NEVENTS)) return NULL;
    i = (lin - (u32)evs) / sizeof(*evs);
    return lin == (u32)&evs[i] && evk[i].kind == kind ? &evs[i] : NULL;
}

/** @brief A record's answer from WINOA386 (failed: there will be none). */
static void ev_answer(struct shev *e, u32 answer, int failed)
{
    struct evk k = evk[e - evs];
    struct shvm *s;
    evk[e - evs].kind = 0;
    if (k.kind == EK_MESSAGE && k.cb) {
        struct svcregs c;
        memset(&c, 0, sizeof(c));
        c.eax = answer;
        c.edx = k.ref;
        c.eflags = failed ? EFL_CF : 0;
        vmm_call_proc(k.cb, &c);
    } else if (k.kind == EK_CLIP && (s = sh_of(vm_of(e->vm))) != NULL && s->clip_busy == 1) {
        s->clip_answer = failed ? 0 : answer;
        s->clip_busy = 2;
        if (s->vm->susp_count) s->vm->susp_count--;
        vm_wake(s->vm);
    }
}

static void post(struct vm *v, u32 msg, u32 wparam)
{
    struct postarg *a = kmalloc(sizeof(*a));
    last_fault = msg == 0x41B;
    if (!a) return;
    a->msg = msg;
    a->wparam = wparam;
    a->data = wparam;
    a->vm = v;
    a->gen = v->gen;
    a->norec = 0;
    a->k.kind = 0;
    vm_event(&sysvm, post_now, a);
}

/* ---- Edit > Paste (function 0Fh). Windows 3.1's WINOA386 (VXSP.386
 * under tests/woaobs.sh, tests/scripts/woaobs/woapaste*.txt): EBX the
 * VM, ES:EDI its entries (4 bytes each: the OEM character, its scan code,
 * the shift state: 'D' 44h 20h 0002h, 'a' 61h 1Eh 0, CR 0Dh 1Ch 0, a
 * character no key gives BAh FFh FFFFh; no LF), ECX how many, ESI the
 * clipboard text's length with its NUL; EAX 0 back. SHELL hands them to
 * VKD_Start_Paste (EAX the entries' linear address, EBX the VM, ECX, ESI
 * a procedure of its own, EDX 0) and, when VKD has given the last one,
 * posts event 41Ch (wParam 0, lParam 0: no record to hand back), after
 * which WINOA386 takes "Paste" off its caption. Here the entries are
 * copied first (WINOA386's buffer may go); UNVERIFIED what 3.1's SHELL
 * answers when VKD refuses, and wParam for a paste cancelled ---- */
extern char shell_paste_entry[];
#pragma aux shell_paste_entry "_*"
struct pasting { struct vm *vm; u32 gen; void *buf; };

void __cdecl shell_paste_done(struct svcregs *r)
{
    struct pasting *p = (struct pasting *)r->edx;
    struct postarg *a;
    r->eflags &= ~EFL_CF;
    if (!p) return;
    trace("SHELL: paste into VM %d done (%x)\n", p->vm->id, r->eax);
    if (p->vm->gen == p->gen && p->vm->id && sh_of(p->vm) && (a = kmalloc(sizeof(*a))) != NULL) {
        last_fault = 0;
        a->msg = 0x41C;
        a->wparam = r->eax ? 1 : 0;
        a->data = 0;
        a->vm = p->vm;
        a->gen = p->gen;
        a->norec = 1;
        a->k.kind = 0;
        vm_event(&sysvm, post_now, a);
    }
    kfree(p->buf);
    kfree(p);
}

static void paste(struct cregs *r)
{
    struct vm *v = vm_of(r->ebx);
    struct pasting *p;
    struct svcregs k;
    u32 n = r->ecx, bytes = n * 4;
    u8 *src;
    r->eax = 1;
    if (!v || v == &sysvm || !sh_of(v) || !n || n > 0x10000) return;
    src = cl_ptr(r->es, r->edi, bytes, 0);
    if (!src || (p = kmalloc(sizeof(*p))) == NULL) return;
    if ((p->buf = kmalloc(bytes)) == NULL) { kfree(p); return; }
    memcpy(p->buf, src, bytes);
    p->vm = v;
    p->gen = v->gen;
    memset(&k, 0, sizeof(k));
    k.eax = (u32)p->buf;
    k.ebx = VMH(v);
    k.ecx = n;
    k.esi = (u32)shell_paste_entry;
    k.edx = (u32)p;
    if (!vxd_service_call(0x000D, 0x0A, &k) || (k.eflags & EFL_CF)) {
        kfree(p->buf);
        kfree(p);
        return;
    }
    trace("SHELL: paste of %d keys into VM %d\n", n, v->id);
    r->eax = 0;
}

/* SHELL_Message (SHELL service 4: EBX the VM, EAX the MB_ flags, ECX the
 * text, EDI the caption or 0, ESI a callback with EDX): event 419h to the
 * VM's WINOA386, which asks for the text (function 0Bh), shows it and
 * hands the record back with the button in ECX; then the callback gets it
 * in EAX, or carry if nobody could be asked. (The System VM's:
 * system_message) */
#define SHELL_EV_MESSAGE 0x419
#define NMSG 8                          /* texts WINOA386 can read (ring 3) */
static char (*msgbuf)[256];
static u32 msg_next;
/** @brief A device's text (at most 255 characters) where ring 3 can read it */
static u32 msg_copy(const char *f)
{
    char *t = msgbuf[msg_next++ % NMSG];
    u32 i;
    for (i = 0; i < 255 && f[i]; i++) t[i] = f[i];
    t[i] = 0;
    return (u32)t;
}
static int shell_message(struct svcregs *r)
{
    struct vm *v = vm_of(r->ebx);
    struct shvm *s = v ? sh_of(v) : NULL;
    struct postarg *a;
    trace("SHELL: SHELL_Message for VM %d: %x \"%s\"\n", v ? v->id : 0, r->eax, (const char *)r->ecx);
    if (!msgbuf && (msgbuf = kmalloc(NMSG * 256 + 4096)) != NULL) {
        msgbuf = (char (*)[256])(((u32)msgbuf + 4095) & ~4095u);
        make_user((u32)msgbuf, NMSG * 256);
    }
    if (!s || !s->cb_sel || !msgbuf || !r->ecx || !(a = kmalloc(sizeof(*a)))) { r->eflags |= EFL_CF; return 1; }
    a->msg = SHELL_EV_MESSAGE;
    a->wparam = 0;
    a->k.kind = EK_MESSAGE;
    a->k.cb = r->esi;
    a->k.ref = r->edx;
    a->k.flags = r->eax;
    a->k.text = msg_copy((const char *)r->ecx);
    a->k.title = r->edi ? msg_copy((const char *)r->edi) : 0;
    a->data = a->k.text;
    a->vm = v;
    a->gen = v->gen;
    a->norec = 0;
    vm_event(&sysvm, post_now, a);
    r->eax = (u32)a;
    return 1;
}

/* ---- a device two VMs want (SHELL_Resolve_Contention) ----
 * Windows 3.1 (VXA.386 and VXSH.386, tests/scripts/vcd: warn, winown,
 * wincont, evt): a DOS VM that wants a device another VM has is suspended
 * and its WINOA386 gets event 41Dh (wParam 0, the record as with the
 * others); it calls function 0Dh with the record in EDI, for the owner's
 * VM (EDX) and the device's name (ESI, flat: 8 characters), shows the
 * Device Conflict box with the two programs' titles, the owner's chosen,
 * and hands the record back with function 0Ch, the VM chosen in ECX. When
 * Windows is the one that wants the device there is no box but a text
 * screen that asks for Y or N. Here the text screen also comes when the
 * DOS VM is inside DOS or the BIOS: suspended there, no other VM could
 * use DOS while the box is up. */
#define SHELL_EV_CONFLICT 0x41D
struct conflict { char name[8]; u32 owner, contender; };
extern int resched;                     /* (vm.c) */
static struct conflict *conf;           /* the one the user is asked about (ring 3 reads its name) */
static u32 conf_winner;                 /* 0 until the answer */
static int conf_busy;
static struct reboot_link *rb_link;

static const char *vm_title(struct vm *v)
{
    struct shvm *s = sh_of(v);
    return v == &sysvm ? "w16" : s && s->title[0] ? s->title : "MS-DOS Prompt";
}

/** @brief A message as a text screen (REBOOT's): its answer, 1 yes. Before
 *         the System VM runs there is none: 1. */
static int text_screen(const char *title, const char *text, int ask)
{
    trace("SHELL: \"%s\"\n", text);
    if (!vmm_running() || !rb_link || !rb_link->message) return 1;
    return rb_link->message(title, text, ask);
}

static char *add(char *t, const char *s)
{
    while (*s) *t++ = *s++;
    *t = 0;
    return t;
}

/** @brief The current VM, inside a device's procedure, lets the others run. */
static void let_others(void)
{
    struct cregs in;
    resched = 1;
    memset(&in, 0, sizeof(in));
    in.cs = info->ldr_cs;
    in.eip = info->bp_off + W386_BP_NOEMS;
    in.ds = in.es = xbuf_seg();
    v86_farcall(&in, 1);
}

/** @brief SHELL_Resolve_Contention: EAX the owner's VM, EBX the one that
 *         wants the device (the current one), ESI the device's name.
 *         EBX the VM that gets it; carry: not resolved. */
static int contention(struct svcregs *r)
{
    struct vm *o = vm_of(r->eax), *v = vm_of(r->ebx);
    struct shvm *s = v ? sh_of(v) : NULL;
    u32 i, contender = r->ebx;
    int boxed = v && v != &sysvm && v == cur_vm && s && s->cb_sel && !conf_busy && evs
                && !v->ndos && !v->indos && !v->in13 && !v->crit;
    if (!o || !v) { r->eflags |= EFL_CF; return 1; }
    if (boxed) {
        /* (a program that has just started: WINOA386 has not told of the
         * window yet, function 15h; at most 3 seconds) */
        u32 t0 = vmm_system_time();
        while (!s->hwnd && vmm_system_time() - t0 < 3000) {
            v->idle = 1;
            v->idle_until = vmm_system_time() + 20;
            let_others();
        }
    }
    if (boxed && s->hwnd && !conf_busy) {
        struct postarg *a = kmalloc(sizeof(*a));
        if (!conf && (conf = kmalloc(8192)) != NULL) {
            conf = (struct conflict *)(((u32)conf + 4095) & ~4095u);
            make_user((u32)conf, sizeof(*conf));
        }
        if (!conf || !a) { kfree(a); r->eflags |= EFL_CF; return 1; }
        memcpy(conf->name, (void *)r->esi, 8);
        conf->owner = r->eax;
        conf->contender = contender;
        conf_winner = 0;
        conf_busy = 1;
        a->msg = SHELL_EV_CONFLICT;
        a->wparam = 0;
        a->data = (u32)conf;
        a->vm = v;
        a->gen = v->gen;
        a->norec = 0;
        a->k.kind = 0;
        vm_event(&sysvm, post_now, a);
        /* this VM waits, the others run (as Suspend_VM, without the
         * devices' messages: its programs are to notice nothing) */
        v->susp_count++;
        while (!conf_winner) let_others();
        conf_busy = 0;
        r->ebx = conf_winner;
        return 1;
    }
    {
        char text[256], *t = text;
        t = add(t, "'"); t = add(t, vm_title(v));
        t = add(t, "' is attempting to use the ");
        for (i = 0; i < 8 && ((char *)r->esi)[i] > ' '; i++) *t++ = ((char *)r->esi)[i];
        t = add(t, " device, which '"); t = add(t, vm_title(o));
        t = add(t, "' is currently using. Do you want '"); t = add(t, vm_title(v));
        t = add(t, "' to take control of the device?");
        r->ebx = text_screen("Device Conflict", text, 1) ? contender : VMH(o);
    }
    return 1;
}

/** @brief INT 2Fh 17xxh from a DOS box, Windows' clipboard for DOS
 *         programs: AL 0 the version, 1 open, 2 empty, 3 set data (DX the
 *         format, ES:BX, SI:CX bytes), 4 a format's size (DX:AX), 5 get data,
 *         8 close, 9 compact (SI:CX), 0Ah a display's GetDeviceCaps index DX.
 *         The box's WINOA386 does it (event 417h, function 0Eh) while the box
 *         waits, as for a device two VMs want.
 *  @return 1 answered in *r; 0: not ours (no WINOA386 to ask) */
int shell_clipboard(struct cregs *r)
{
    struct vm *v = cur_vm;
    struct shvm *s = v == &sysvm ? NULL : sh_of(v);
    struct postarg *a;
    u32 fn = r->eax & 0xFF;
    if (!s || !s->hwnd || !s->cb_sel || !evs || fn > 10 || s->clip_busy || v->ended
        || v->ndos || v->indos || v->in13 || v->crit || !(a = kmalloc(sizeof(*a)))) return 0;
    s->clip = *r;
    s->clip_answer = 0;
    s->clip_busy = 1;
    memset(a, 0, sizeof(*a));
    a->msg = 0x417;
    a->wparam = r->eax & 0xFFFF;        /* (3.1's: the whole AX) */
    a->data = a->wparam << 16;
    a->vm = v;
    a->gen = v->gen;
    a->k.kind = EK_CLIP;
    vm_event(&sysvm, post_now, a);
    v->susp_count++;
    while (s->clip_busy == 1) let_others();
    s->clip_busy = 0;
    SETW(r->eax, s->clip_answer);
    SETW(r->edx, s->clip_answer >> 16); /* (3.1: always, 0 for the others) */
    return 1;
}

static u32 conflict_vms(int which)
{
    return which ? conf->contender : conf->owner;
}

/** @brief The answer from WINOA386: the VM chosen. */
static void conflict_answer(u32 vm)
{
    struct vm *v = conf ? vm_of(conf->contender) : NULL;
    trace("SHELL: %x gets the device\n", vm);
    if (!conf_busy || conf_winner) return;
    conf_winner = vm ? vm : conf->owner;
    if (v && v->susp_count) v->susp_count--;
    if (v) vm_wake(v);
}

/* a message for the System VM, shown when it can be (an event) */
struct sysmsg { u32 flags, cb, ref; char title[40], text[1]; };
static void sysmsg_now(struct vm *sys, void *arg)
{
    struct sysmsg *m = arg;
    struct svcregs c;
    int ask = (m->flags & 0x0F) >= 3, yes;
    (void)sys;
    yes = text_screen(m->title, m->text, ask);
    if (m->cb) {
        memset(&c, 0, sizeof(c));
        c.eax = !ask ? 1 : yes ? 6 : 7;     /* IDOK; IDYES, IDNO */
        c.edx = m->ref;
        vmm_call_proc(m->cb, &c);
    }
    kfree(m);
}

/** @brief The same once more round: after the events there are by now
 *         (the display driver told that it has the screen again). */
static void sysmsg_after(struct vm *sys, void *arg)
{
    vm_event(sys, sysmsg_now, arg);
}

/** @brief SHELL_Message for the System VM, SHELL_SYSMODAL_Message (now,
 *         EAX the button). The caption: EDI's, else the VM's title. */
static int system_message(struct svcregs *r, int modal)
{
    /* (no caption: the VM's title, as Windows 3.1's; the System VM has none) */
    struct vm *of = vm_of(r->ebx);
    const char *text = r->ecx ? (const char *)r->ecx : "";
    const char *title = r->edi ? (const char *)r->edi : of && of != &sysvm ? vm_title(of) : "w16";
    struct sysmsg *m;
    u32 n = 0, i, late = modal && cur_vm->ended;
    /* (a VM whose program has ended runs no more, the screen's BIOS calls
     * neither: shown from the System VM then. VNETBIOS tells so of a box
     * that ended with NetBIOS commands pending) */
    if (modal && !late) {
        int ask = (r->eax & 0x0F) >= 3, yes = text_screen(title, text, ask);
        r->eax = !ask ? 1 : yes ? 6 : 7;
        return 1;
    }
    while (text[n]) n++;
    m = kmalloc(sizeof(*m) + n);
    if (!m) { r->eflags |= EFL_CF; return 1; }
    m->flags = r->eax;
    m->cb = late ? 0 : r->esi;
    m->ref = r->edx;
    for (i = 0; i < sizeof(m->title) - 1 && title[i]; i++) m->title[i] = title[i];
    m->title[i] = 0;
    memcpy(m->text, text, n + 1);
    /* (late: the screen is the box's until it has gone) */
    vm_event(&sysvm, late ? sysmsg_after : sysmsg_now, m);
    r->eax = late ? 1 : (u32)m;
    return 1;
}

/** @brief VM s's flags as function 3's block and function 6 have them, now */
static u32 block_flags(struct shvm *s)
{
    return (s->fl & ~(BF_EXCLUSIVE | BF_BACKGROUND | BF_WINDOWED | BF_SUSPENDED))
           | (s->pif_excl ? BF_EXCLUSIVE : 0) | (s->vm->background ? BF_BACKGROUND : 0)
           | (s->flags & SHELL_WINDOWED ? BF_WINDOWED : 0) | (s->held ? BF_SUSPENDED : 0);
}

/* the SHELL device's services (device 0017h) for other VxDs */
int shell_service(u32 svc, struct svcregs *r)
{
    switch (svc) {
    case 0x0000:                        /* SHELL_Get_Version (UNVERIFIED value) */
        r->eax = (r->eax & 0xFFFF0000u) | 0x030A;
        return 1;
    case 0x0003:
        /* SHELL_SYSMODAL_Message (EBX the VM, EAX the MB_ flags, ECX the
         * text, EDI the caption -> EAX the button): Windows 3.1 has a text
         * screen for it (VCD's interrupt conflict, tests/scripts/vcd/
         * conflict.txt). While Windows starts none can be shown: logged,
         * answered IDOK (WDCTRL's warnings) */
        return system_message(r, 1);
    case 0x0004:
        return r->ebx == VMH(&sysvm) ? system_message(r, 0) : shell_message(r);
    case 0x0001:
        return contention(r);
    case 0x0005: {                      /* SHELL_GetVMInfo: EBX the VM, EAX its flags */
        /* the DDK: the PIF's settings as SGVMI_ flags (names only; the
         * values not given), which are function 3's block's. SGVMI_Windowed is 04h (Windows 3.1:
         * 40021004h for a windowed box, 40021000h for the same PIF full
         * screen; VMTASK.386, tests/vmtaskrun.sh, ARCHITECTURE.md 15.12);
         * here the VM's window state now. UNVERIFIED and left 0: the
         * other flags (reserved keys, polling, locks, close on exit),
         * and whether 3.1's bit follows Alt+Enter */
        struct shvm *s = sh_of(vm_of(r->ebx));
        r->eax = s ? block_flags(s) : 0;
        return 1;
    }
    }
    return 0;
}

static void focus3(struct vm *v, u32 edi, int all)
{
    vxd_send(SET_DEVICE_FOCUS, v, 0x000D, 0x0F20, edi);
    vxd_send(SET_DEVICE_FOCUS, all ? v : &sysvm, 0x000A, 0x0F20, edi);
    vxd_send(SET_DEVICE_FOCUS, all ? v : &sysvm, 0x000C, 0x0F20, edi);
}

static void resume_vm(struct vm *v)
{
    if (!v->suspended || v->ended) return;
    v->suspended = 0;
    vxd_send(VM_RESUME, v, 0, 0, 0);
    vm_wake(v);
}

static void suspend_vm(struct vm *v)
{
    if (v->suspended || v == &sysvm) return;
    v->suspended = 1;
    vxd_send(VM_SUSPEND, v, 0, 0, 0);
}

/* function 5: the focus to v */
static void set_focus(struct vm *v, u32 edi)
{
    struct vm *old = vm_focus;
    struct shvm *s = sh_of(v);
    int windowed = s && (s->flags & SHELL_WINDOWED);
    focus3(v, edi, v == &sysvm || !windowed);
    vm_set_focus(v);
    if (v != &sysvm) { if (!s || !s->held) resume_vm(v); }
    else if (old != &sysvm && (s = sh_of(old)) != NULL && !(s->flags & SHELL_WINDOWED))
        suspend_vm(old);                /* a full-screen VM in the background: stopped
                                         * (also with its PIF's Background: its video
                                         * memory is the VGA's, not RAM, while it is
                                         * full screen; left to do) */
}

/* the 48-bit pointer at p (offset, selector) as a linear address, in
 * place; 0 when the client could not read n bytes there */
static u32 fptr_lin(u8 *p, u32 n)
{
    u32 off = *(u32 *)p, sel = *(u16 *)(p + 4);
    u8 *lin = cl_ptr(sel, off & 0xFFFF, n, 0);
    *(u32 *)p = (u32)lin;
    return (u32)lin;
}

static void create(struct cregs *r)
{
    u8 *b = cl_ptr(r->es, r->edi, 0x22, 1);
    char *prog, *dir;
    u8 *tail;
    struct vm *v;
    struct shvm *s;

    /* (WINOA386's block and its strings; a pointer the VMM cannot
     * follow fails the call: UNVERIFIED what Windows 3.1 does). The block
     * is read up to its title's last byte (+2Eh, 32 with the zero) and
     * written in its first 22h (the pointers made linear): before, only
     * those 22h were checked */
    if (b && !cl_ptr(r->es, r->edi, 0x2E + sizeof(((struct shvm *)0)->title) - 1, 0)) b = NULL;
    if (!b) { r->eax = 0; r->eflags |= EFL_CF; return; }
    prog = (char *)fptr_lin(b + 0x08, 0x80);
    tail = (u8 *)fptr_lin(b + 0x0E, 0x80);
    dir = (char *)fptr_lin(b + 0x14, 0x80);
    if (!prog || !tail || !dir) { r->eax = 0; r->eflags |= EFL_CF; return; }
    trace("SHELL: create a VM for %s, directory %s\n", prog, dir);
    v = vm_create();
    s = v ? kmalloc(sizeof(*s)) : NULL;
    if (!v || !s) {
        if (v) vm_destroy(v);
        r->eax = 0;
        r->eflags |= EFL_CF;
        return;
    }
    s->vm = v;
    s->block = (u32)b;
    s->caller_ds = (u16)r->es;
    /* a VM that starts in a window: the block's first byte, bit 2
     * (Windows 3.1, VXS.386: 04h for a PIF that starts windowed, 00h for
     * DOSPRMPT.PIF; the same 4 as function 7's status word); its video
     * memory is RAM from the start (vdd.c) */
    s->flags = (b[0] & 4) ? SHELL_WINDOWED : 0;
    if (s->flags & SHELL_WINDOWED) vdd_window(v, 1);
    s->flags2 = 0;
    s->ended_posted = s->end_waits = 0;
    s->hwnd = 0;
    s->cb_sel = next_sel;
    s->cb_off = next_off;
    /* the title (Windows 3.1's block: "MS-DOS Prompt" at +2Eh, VXS.386) */
    {
        u32 i;
        for (i = 0; i < sizeof(s->title) - 1 && b[0x2E + i]; i++) s->title[i] = b[0x2E + i];
        s->title[i] = 0;
    }
    s->next = shvms;
    shvms = s;
    v->prio_fg = *(u16 *)(b + 0x1E) ? *(u16 *)(b + 0x1E) : 100;
    v->prio_bg = *(u16 *)(b + 0x20) ? *(u16 *)(b + 0x20) : 50;
    /* the rest of the PIF (WINOA386's block as Windows 3.1's fills it,
     * tests/pifread.sh): +00h bit 01h Exclusive, 02h Background, +1Ah KB
     * Desired (the VM's conventional memory, vm_set_memory); Background
     * is kept (v->background) but not acted on yet (set_focus). UNVERIFIED
     * and not acted on: +01h-+03h (idle time, HMA, locked memory, fast
     * paste, the reserved keys; +03h 40h close on exit is WINOA386's),
     * +04h the video settings, +1Ch KB Required, +22h-+28h EMS and XMS */
    s->idle_detect = (b[1] & 0x10) != 0;
    s->pif_excl = (b[0] & 1) != 0;
    v->background = (b[0] & 2) != 0;
    s->fl = *(u32 *)b;
    s->held = s->clip_busy = 0;
    s->hotkey = 0;
    sh_mode(s);
    vm_set_program(v, prog, tail, dir);
    vm_set_memory(v, *(u16 *)(b + 0x1A));
    v86mm_vm_create(v, b);              /* its XMS and EMS: the PIF's limits */
    if (is_command(prog)) put_banner(v);
    if (vxd_send(CREATE_VM, v, 0, (u32)b, r->edi)) {
        struct shvm **pp;
        trace("SHELL: a device refused the VM\n");
        vxd_send_rev(DESTROY_VM, v, 0, 0, 0);
        for (pp = &shvms; *pp != s; pp = &(*pp)->next)
            ;
        *pp = s->next;
        kfree(s);
        vm_destroy(v);
        r->eax = 0;
        r->eflags |= EFL_CF;
        return;
    }
    /* the shortcut keys the PIF reserves for the program are no hot keys in
     * this VM; its own shortcut key, active in the other boxes (+4Eh; in
     * its own it does nothing: shell_hot_key) */
    {
        struct svcregs k;
        u32 i;
        u16 *hb = (u16 *)cl_ptr(r->es, r->edi + 0x4E, 16, 0);
        for (i = 0; i < NHKS; i++) if (hk_handle[i] && (s->fl & hk_reserve[i])) {
            memset(&k, 0, sizeof(k));
            k.eax = hk_handle[i];
            k.ebx = VMH(v);
            vxd_service_call(0x000D, 0x04, &k); /* VKD_Local_Disable_Hot_Key */
        }
        if (hb && (s->fl & BF_HOTKEY)) s->hotkey = define_shortcut(hb, HK_VM + v->id, NULL);
    }
    r->eax = VMH(v);
}

/* The box a DOS VM writes to standard output before it runs COMMAND.COM
 * (VXS.386's INT 21h hook under Windows 3.1: for the MS-DOS Prompt and
 * for File > Run COMMAND.COM alike, so it goes with the program, not the
 * PIF; UNVERIFIED for other names of the shell): CR LF, then each line
 * indented 7 columns in a double-line box (code page 437) 64 columns wide
 * inside; "w16" where Windows 3.1 has "Windows" (ARCHITECTURE.md 3) */
static const char *const banner[] = {
    "  \xFE Type EXIT and press ENTER to quit this DOS prompt and",
    "    return to w16.",
    "  \xFE Press ALT+TAB to switch to w16 or another application.",
    "  \xFE Press ALT+ENTER to switch this DOS Prompt between a",
    "    window and full screen.",
};
#define BANNER_W 64

static int is_command(const char *p)
{
    const char *n = p, *c = "COMMAND.COM";
    for (; *p; p++) if (*p == '\\' || *p == ':') n = p + 1;
    for (; *n && *c; n++, c++)
        if ((*n >= 'a' && *n <= 'z' ? *n - 32 : *n) != *c) return 0;
    return !*n && !*c;
}

static void put_banner(struct vm *v)
{
    char buf[(BANNER_W + 12) * 8];
    u32 n = 0, i, j, k;
    buf[n++] = '\r'; buf[n++] = '\n';
    for (i = 0; i < sizeof(banner) / sizeof(banner[0]) + 2; i++) {
        for (j = 0; j < 7; j++) buf[n++] = ' ';
        if (i == 0 || i == sizeof(banner) / sizeof(banner[0]) + 1) {
            buf[n++] = (char)(i ? 0xC8 : 0xC9);
            for (j = 0; j < BANNER_W; j++) buf[n++] = (char)0xCD;
            buf[n++] = (char)(i ? 0xBC : 0xBB);
        } else {
            const char *t = banner[i - 1];
            buf[n++] = (char)0xBA;
            for (j = 0; t[j]; j++) buf[n++] = t[j];
            for (k = j; k < BANNER_W; k++) buf[n++] = ' ';
            buf[n++] = (char)0xBA;
        }
        buf[n++] = '\r'; buf[n++] = '\n';
    }
    vm_set_message(v, buf, n);
}

static int conf_busy;
struct conflict;
static void conflict_answer(u32 vm);
static u32 conflict_vms(int which);

static void destroy(struct vm *v)
{
    struct shvm **pp, *s;
    if (!v || v == &sysvm) return;
    if (!v->ended) {
        /* a running VM: its Settings dialog's Terminate (Windows 3.1,
         * VXSH.386: function 4 with EAX 1; the three devices' focus and
         * the execution focus to the System VM, VM_Suspend,
         * VM_Not_Executeable with EDX 2, then Destroy_VM) */
        v->ended = 1;
        if (vm_focus == v) { focus3(&sysvm, 0, 1); vm_set_focus(&sysvm); }
        suspend_vm(v);
        vxd_send(VM_NOT_EXECUTEABLE, v, 2, 0, 0);
    }
    /* a switch begun in it ends with it (function 10h would otherwise
     * read the keys of a VM that is gone; its title's screen is left to
     * the display's next owner) */
    if (sw_vm == v) {
        sw_vm = 0;
        sw_wait = 0;
        sw_saved = 0;
        switch_key = 0;
        switch_wnd = 0;
    }
    if (conf_busy && (VMH(v) == conflict_vms(0) || VMH(v) == conflict_vms(1))) conflict_answer(conflict_vms(1));
    vxd_send(DESTROY_VM, v, 0, 0x0F20, 0);
    vdd_vm_destroy(v);
    for (pp = &shvms; (s = *pp) != NULL; pp = &s->next)
        if (s->vm == v) { *pp = s->next; remove_shortcut(&s->hotkey); kfree(s); break; }
    vm_destroy(v);
}

/* Alt+Tab held in a full-screen VM (Windows 3.1, VXSH and screens,
 * tests/scripts/input/alttabvxs.txt and alttab386.txt): WINOA386 offers
 * the windows in turn with function 10h (EBX FFFFFFFFh and the window in
 * ECX for a Windows one, EBX the VM for its own; ES:DI the title). The
 * first call shows its title and answers EAX 1 at once; each later call
 * waits, the last title still shown, until Tab is pressed again (its
 * title shown, EAX 1) or Alt let go: EAX 0, EBX and ECX the window
 * shown, EDX 1, the devices' focus first to its VM (the System VM for a
 * Windows window, the VM itself for its own title) and message mode
 * ended. Esc pressed answers as Alt let go (3.1: Program Manager's title
 * shown, Esc: EBX FFFFFFFFh, ECX its window, Windows came up). The
 * screen: 80 x 25 text, light gray, the title white on blue in row 1,
 * columns 1-78, from column (81 - length) / 2 ("Program Manager" from 33,
 * "MS-DOS Prompt" from 34), no cursor. w16 shows it in the VGA's text
 * memory, the VM's screen kept and put back before the focus moves */
static void sw_show(struct cregs *r)
{
    u16 *t = (u16 *)phys_to_lin(0xB8000);
    static char p[79];
    u32 i, n, x;
    /* the title, as far as the client could read it (before, one byte was
     * checked and up to 78 read) */
    for (n = 0; n < 78; n++) {
        const char *q = (const char *)cl_ptr(r->es, r->edi + n, 1, 0);
        if (!q || !*q) break;
        p[n] = *q;
    }
    p[n] = 0;
    if (!sw_saved) {
        for (i = 0; i < 80 * 25; i++) sw_screen[i] = t[i];
        outb(0x3D4, 0x0A);
        sw_cursor = (u8)inb(0x3D5);
        sw_saved = 1;
    }
    outb(0x3D4, 0x0A);
    outb(0x3D5, sw_cursor | 0x20);          /* no cursor */
    for (i = 0; i < 80 * 25; i++) t[i] = 0x7020;
    for (i = 1; i <= 78; i++) t[80 + i] = 0x1F20;
    x = (81 - n) / 2;
    for (i = 0; i < n; i++) t[80 + x + i] = 0x1F00 | (u8)p[i];
    sw_ebx = r->ebx;
    sw_ecx = CX(r);
}

static void sw_restore(void)
{
    u16 *t = (u16 *)phys_to_lin(0xB8000);
    u32 i;
    if (!sw_saved) return;
    for (i = 0; i < 80 * 25; i++) t[i] = sw_screen[i];
    outb(0x3D4, 0x0A);
    outb(0x3D5, sw_cursor);
    sw_saved = 0;
}

static void alt_tab_title(struct cregs *r)
{
    struct vm *v = sw_vm;
    int up = 0;
    if (!sw_wait) {
        if (sw_calls++ == 0) {
            sw_show(r);
            r->eax = 1;
            SETW(r->edx, 0);
            return;
        }
        sw_wait = 1;
        sw_base = sw_tabs;
    }
    if (sw_tabs != sw_base) {
        sw_wait = 0;
        sw_show(r);
        r->eax = 1;
        SETW(r->edx, 0);
        return;
    }
    /* Alt let go: its release among the VM's message-mode keys (VKD) */
    for (;;) {
        struct svcregs k;
        memset(&k, 0, sizeof(k));
        k.ebx = VMH(v);
        vxd_service_call(0x000D, 0x0C, &k);     /* VKD_Get_Msg_Key */
        if (k.eflags & EFL_ZF) break;
        if ((k.eax & 0xFF) == 0xB8) up = 1;
        if ((k.eax & 0xFF) == 0x01) sw_esc = 1;
    }
    if (!up && !sw_esc) {
        vxdapi_again(r);
        return;
    }
    sw_wait = 0;
    sw_restore();
    {
        struct vm *to = sw_ebx == 0xFFFFFFFFu ? NULL : vm_of(sw_ebx);
        focus3(to ? to : &sysvm, r->edi, 1);
    }
    vxd_send(END_MESSAGE_MODE, v, 0, 0, 0);
    if (sh_of(v)) sh_of(v)->hk_pending = 0;     /* its keys again */
    r->eax = 0;
    r->ebx = sw_ebx;
    SETW(r->ecx, sw_ecx);
    SETW(r->edx, 1);
    sw_to_windows = sw_ebx == 0xFFFFFFFFu;
    sw_vm = 0;
    switch_key = 0;
    switch_wnd = 0;
}

void shell_api(struct cregs *r)
{
    u32 fn = DX(r);
    struct vm *v;
    struct shvm *s;
    r->eflags &= ~EFL_CF;
    if (fn != 0x0C && dpmi_verbose)
        trace("SHELL: %x eax %x ebx %x ecx %x edx %x esi %x edi %x\n", fn, r->eax, r->ebx, r->ecx, r->edx, r->esi, r->edi);
    switch (fn) {
    case 0x00:                          /* the version */
        SETW(r->eax, 0x030A);
        r->ebx = VMH(&sysvm);
        return;
    case 0x01:                          /* the System VM's priorities (Control Panel) */
        SETW(r->eax, info->win_exclusive ? 1 : 0);
        SETW(r->ecx, sysvm.prio_fg);
        SETW(r->ebx, sysvm.prio_bg);
        SETW(r->esi, info->min_slice ? info->min_slice : 20);
        return;
    case 0x02:
        if (!CX(r) || CX(r) > 10000 || !BX(r) || BX(r) > 10000 || !SI(r) || SI(r) > 10000) {
            r->eflags |= EFL_CF;
            return;
        }
        info->win_exclusive = AX(r) & 1;
        sysvm.prio_fg = CX(r);
        sysvm.prio_bg = BX(r);
        info->min_slice = SI(r);
        return;
    case 0x09:                          /* the event procedure; the flat selector */
        {
            u8 *b = cl_ptr(r->es, r->edi, 48, 0);
            if (!b) { r->eflags |= EFL_CF; return; }
            next_off = *(u32 *)(b + 8);
            next_sel = *(u16 *)(b + 12);
            if (dpmi_verbose) {
                u32 i;
                trace("SHELL: 9's block");
                for (i = 0; i < 48; i += 4) trace(" %x", *(u32 *)(b + i));
                trace("\n");
            }
        }
        SETW(r->edx, SEL_FLAT7B);
        /* EBX and ECX come back 0 whatever came in (Windows 3.1, VXS.386:
         * in 78h and 1D20h, left over from w16's VGA.3GR, out 0 and 0).
         * Left nonzero, WINOA386 refused every DOS program: "You cannot
         * start a non-Windows application because the x TSR is loaded"
         * (UNVERIFIED what the pair names when it is not 0: a TSR Windows
         * found, by the message) */
        r->eax = 0;
        r->ebx = 0;
        r->ecx = 0;
        trace("SHELL: event procedure %x:%x\n", next_sel, next_off);
        return;
    case 0x03:
        if (dpmi_verbose && cl_ptr(r->es, r->edi, 0x50, 0)) {
            u8 *b = (u8 *)pm_lin(r->es, r->edi);
            u32 i;
            trace("SHELL: 3's block");
            for (i = 0; i < 0x50; i += 4) trace(" %x", *(u32 *)(b + i));
            trace("\n");
        }
        create(r);
        return;
    case 0x05:                          /* the focus */
        if ((v = vm_of(r->ebx)) == NULL) { r->eflags |= EFL_CF; return; }
        for (s = shvms; s; s = s->next) s->hk_pending = 0;
        set_focus(v, r->edi);
        r->eax = 0;
        return;
    case 0x06: {                        /* the VM's state into the block ES:EDI */
        /* (its registers otherwise are what WINOA386 happened to have in
         * them: w16 took AX and CX for arguments before) */
        u8 *b = cl_ptr(r->es, r->edi, 0x22, 1);
        if ((s = sh_of(vm_of(r->ebx))) == NULL || !b) { r->eflags |= EFL_CF; return; }
        *(u32 *)b = (*(u32 *)b & ~(BF_EXCLUSIVE | BF_BACKGROUND | BF_WINDOWED | BF_CLOSE))
                    | (block_flags(s) & (BF_EXCLUSIVE | BF_BACKGROUND | BF_WINDOWED | BF_CLOSE));
        *(u16 *)(b + 0x1E) = (u16)s->vm->prio_fg;
        *(u16 *)(b + 0x20) = (u16)s->vm->prio_bg;
        return;
    }
    case 0x07: {                        /* the VM's state from the block ES:EDI */
        u8 *b = cl_ptr(r->es, r->edi, 0x22, 0);
        u32 f, held;
        if ((s = sh_of(vm_of(r->ebx))) == NULL || !b) { r->eflags |= EFL_CF; return; }
        f = *(u32 *)b;
        held = f & BF_SUSPENDED;
        s->pif_excl = (f & BF_EXCLUSIVE) != 0;
        s->vm->background = (f & BF_BACKGROUND) != 0;
        s->fl = f;
        if (((s->flags & SHELL_WINDOWED) != 0) != ((f & BF_WINDOWED) != 0)) {
            s->flags ^= SHELL_WINDOWED;
            vdd_window(s->vm, (s->flags & SHELL_WINDOWED) != 0);
        }
        if (*(u16 *)(b + 0x1E) <= 10000 && *(u16 *)(b + 0x20) <= 10000) {
            s->vm->prio_fg = *(u16 *)(b + 0x1E);
            s->vm->prio_bg = *(u16 *)(b + 0x20);
        }
        sh_mode(s);
        /* 10h while Edit > Mark or Scroll holds the program */
        if (held && !s->held) { s->held = 1; suspend_vm(s->vm); }
        else if (!held && s->held) { s->held = 0; resume_vm(s->vm); }
        return;
    }
    case 0x0B: {                        /* event 419h: the message */
        struct shev *e = ev_rec(r->edi, EK_MESSAGE);
        if (!e) { r->eflags |= EFL_CF; return; }
        r->edx = evk[e - evs].text;
        r->ecx = evk[e - evs].title;
        r->eax = evk[e - evs].flags;
        return;
    }
    case 0x0E: {                        /* event 417h: the box's INT 2Fh 17xxh (CL) */
        struct shev *e = ev_rec(r->edi, EK_CLIP);
        u32 hl;
        if (!e || (s = sh_of(vm_of(e->vm))) == NULL) { r->eflags |= EFL_CF; return; }
        hl = s->vm->cb->high_linear + (((u32)(u16)s->clip.es) << 4) + BX(&s->clip);
        r->edx = DX(&s->clip);
        r->ecx = (u32)SI(&s->clip) << 16 | CX(&s->clip);
        if ((r->eax & 0xFF) == 5 || (s->clip.eax & 0xFF) == 5) {
            r->esi = (u32)(u16)s->clip.es << 16 | BX(&s->clip);
            r->edi = hl;
        } else r->esi = hl;
        return;
    }
    case 0x12:                          /* may the VM be destroyed? */
        if ((v = vm_of(r->ebx)) == NULL || v == &sysvm || vxd_send(QUERY_DESTROY, v, 0, 0, 0))
            r->eflags |= EFL_CF;
        return;
    case 0x13:                          /* the devices' focus to the caller's VM */
        focus3(cur_vm, 0, 1);
        return;
    case 0x15: {                        /* WINOA386's window, for the VM just created */
        /* which VM: EBX the VM's handle (w16's WINOA386), else the one
         * whose function 3 came from the data segment in BX (Microsoft's
         * WINOA386 passes its DS there: its block for function 3 was in
         * it), else the oldest without a window. Before, the first without
         * one: three boxes started together (MEMLOAD C) had their windows
         * given to the wrong VMs, and a box whose program ended destroyed
         * another box's VM while it ran */
        /* AX says what: 0 Windows programs' shortcut keys all taken back, 2
         * one more (ES:EDI, as a PIF has it), 1 VM EBX's own. WINOA386's
         * first call after function 3 is also where the box's window is
         * known to be ready */
        struct shvm *t, *old = NULL;
        if (AX(r) == 0) {
            u32 i;
            for (i = 0; i < NGLOBAL; i++) remove_shortcut(&hk_global[i].handle);
        } else if (AX(r) == 2 || AX(r) == 1) {
            u16 *hb = (u16 *)cl_ptr(r->es, r->edi, 16, 0);
            u32 i;
            if (!hb) { r->eflags |= EFL_CF; return; }
            if (AX(r) == 1) {
                if ((s = sh_of(vm_of(r->ebx))) == NULL) { r->eflags |= EFL_CF; return; }
                remove_shortcut(&s->hotkey);
                s->hotkey = define_shortcut(hb, HK_VM + s->vm->id, NULL);
                if (!s->hotkey) r->eflags |= EFL_CF;
                return;
            }
            for (i = 0; i < NGLOBAL && hk_global[i].handle; i++)
                ;
            if (i == NGLOBAL || !(hk_global[i].handle = define_shortcut(hb, HK_GLOBAL + i, &hk_global[i].mods)))
                r->eflags |= EFL_CF;
            return;
        }
        v = vm_of(r->ebx);
        for (s = shvms; s && (s->hwnd || !v || s->vm != v); s = s->next)
            ;
        if (!s)
            for (t = shvms; t; t = t->next)
                if (!t->hwnd && t->caller_ds == BX(r)) s = t;      /* the oldest such */
        if (!s) {
            for (t = shvms; t; t = t->next)
                if (!t->hwnd) old = t;
            s = old;
        }
        if (s) s->hwnd = SI(r);
        if (s && s->end_waits) {
            s->end_waits = 0;
            post(s->vm, 0x418, 0);
        }
        /* a windowed VM started as an icon (WinExec with SW_SHOWMINNOACTIVE)
         * gets no function 5: it runs now, without the focus (Windows 3.1,
         * VXT.386: Create_VM, VM_Resume, VM_Critical_Init, VM_Init with
         * nothing between; its Background then decides whether it gets
         * time). A full-screen one waits for the focus (its video memory is
         * the VGA's) */
        if (s && !s->vm->started && (s->flags & SHELL_WINDOWED)) resume_vm(s->vm);
        r->eax = 0;
        trace("SHELL: VM %d's window %x\n", s ? s->vm->id : 0, SI(r));
        return;
    }
    case 0x0D: {                        /* event 41Dh: which device, who has it */
        if (!conf_busy || !evs || r->edi < (u32)evs || r->edi >= (u32)(evs + NEVENTS)
            || ((struct shev *)r->edi)->msg != SHELL_EV_CONFLICT) { r->eflags |= EFL_CF; return; }
        r->esi = (u32)conf;                 /* the name, through the flat selector */
        r->edx = conf->owner;
        return;
    }
    case 0x0C:                          /* an event record back */
        {
            struct shev *e = ev_rec(r->edi, EK_MESSAGE);
            if (!e) e = ev_rec(r->edi, EK_CLIP);
            if (e) {
                trace("SHELL: c eax %x ebx %x ecx %x esi %x edi %x\n", r->eax, r->ebx, r->ecx, r->esi, r->edi);
                ev_answer(e, r->ecx, 0);
                return;
            }
        }
        if (conf_busy && r->edi >= (u32)evs && r->edi < (u32)(evs + NEVENTS)
            && ((struct shev *)r->edi)->msg == SHELL_EV_CONFLICT) {
            conflict_answer(r->ecx);
            return;
        }
        /* EAX 1 (after a switching key, Windows 3.1): the devices' focus
         * and the execution focus to the System VM, EAX 1 back. (After
         * Alt+Tab let go on a Windows window Microsoft's WINOA386 passes
         * EAX 0 here under w16's SHELL, 1 under 3.1's: UNVERIFIED why;
         * the System VM's either way, as on 3.1) */
        if (AX(r) == 1 || (sw_to_windows && (struct shev *)r->edi == sw_rec)) {
            sw_to_windows = 0;
            if ((struct shev *)r->edi == sw_rec) sw_rec = NULL;
            focus3(&sysvm, 0, 1);
            vm_set_focus(&sysvm);
            r->eax = 1;
        } else {
            /* EAX 0: back to the record's VM (+08h), which goes on
             * (Windows 3.1, VXSH: Alt+Tab let go on the VM's own title,
             * the devices' focus to it and Resume_VM) */
            struct shev *e = (struct shev *)r->edi;
            struct vm *b = e == sw_rec ? vm_of(e->vm) : NULL;
            /* (only a switching key's record: others come back with EAX
             * 0 too, a message's (SHELL_Message: its box would go behind
             * the VM) or an ended program's) */
            if (b && sh_of(b) && !sh_of(b)->ended_posted && b->id) set_focus(b, 0);
            /* (another event's record leaves the switching key's waiting:
             * before, any record forgot it, and the VM's focus did not come
             * back when that one came after) */
            if (e == sw_rec) sw_rec = NULL;
            r->eax = 0;
        }
        return;
    case 0x10:                          /* after event 41Eh: which key */
        if (switch_key == HK_ALTTAB && sw_vm) {
            alt_tab_title(r);
            return;
        }
        /* Windows 3.1 (VXSH): EBX FFFFFFFFh first: Alt+Tab EAX 1, EDX 0
         * (WINOA386 calls again with EBX the VM: the devices' focus to the
         * System VM, message mode ended (control 11h), EAX 0, EDX 1);
         * Alt+Esc EAX 0, EDX 0, the devices' focus to the System VM.
         * Ctrl+Esc: UNVERIFIED, as Alt+Esc */
        if (r->ebx == 0xFFFFFFFFu && !switch_wnd) switch_wnd = CX(r);   /* the first offered */
        if (r->ebx == 0xFFFFFFFFu && switch_key == HK_ALTTAB) {
            r->eax = 1;
            SETW(r->edx, 0);
            return;
        }
        focus3(&sysvm, r->edi, 1);
        if (r->ebx != 0xFFFFFFFFu && (v = vm_of(r->ebx)) != NULL) {
            /* back: EBX FFFFFFFFh, ECX the window the first call named
             * (Windows 3.1: 1168h both times; WINOA386 then activates
             * it with function 0Ch) */
            vxd_send(END_MESSAGE_MODE, v, 0, 0, 0);
            r->eax = 0;
            r->ebx = 0xFFFFFFFFu;
            SETW(r->ecx, switch_wnd);
            SETW(r->edx, 1);
        } else {
            r->eax = 0;
            SETW(r->edx, 0);
        }
        switch_key = 0;
        switch_wnd = 0;
        return;
    case 0x14:                          /* (seen after a switch: nothing back) */
        return;
    case 0x0F:                          /* Edit > Paste */
        paste(r);
        return;
    case 0x16:
        /* after the fault event (41Bh) Windows 3.1 answered EAX 00010004h,
         * ECX 0083h (VXSH.386, VX12 G: WINOA386 calls it with the event's
         * record and then names the fault, "due to an invalid general
         * protection fault"); UNVERIFIED what the values mean */
        if (last_fault) {
            r->eax = 0x00010004u;
            SETW(r->ecx, 0x0083);
        }
        SETW(r->edx, 0);
        return;
    case 0x04:                          /* destroy the VM */
        destroy(vm_of(r->ebx));
        return;
    case 0x0A:
        return;
    }
    trace("SHELL: function %x (ax=%x bx=%x cx=%x si=%x di=%x) not implemented\n",
          fn, AX(r), r->ebx, CX(r), SI(r), DI(r));
}

/* A fault ended the VM (vm.c): Windows 3.1's sequence (vm_crashed), the
 * event 41Bh with wParam 4 */
void shell_vm_crashed(struct vm *v)
{
    struct shvm *s = sh_of(v);
    suspend_vm(v);
    vxd_send(VM_NOT_EXECUTEABLE, v, 1, 0, 0);
    if (vm_focus == v) {
        focus3(&sysvm, 0, 1);
        vm_set_focus(&sysvm);
    }
    if (s && !s->ended_posted) {
        s->ended_posted = 1;
        post(v, 0x41B, 4);
    }
}

/* Nuke_VM of a DOS VM (vm.c). Windows 3.1, a device calling Nuke_VM from
 * the System VM (VMTASK.386 under VXSH.386, tests/vmtaskrun.sh,
 * ARCHITECTURE.md 15.12): VM_Suspend, VM_Not_Executeable with EDX 2, then
 * SHELL's event 418h to the VM's WINOA386 (as for a program that ended),
 * which destroys the VM (function 4) and closes its window. The same
 * order as its Settings dialog's Terminate (WINOA386 calls function 4
 * with EAX 1 at once there) */
void shell_vm_nuked(struct vm *v)
{
    struct shvm *s = sh_of(v);
    if (v->ended) return;
    v->ended = 1;
    if (vm_focus == v) {
        focus3(&sysvm, 0, 1);
        vm_set_focus(&sysvm);
    }
    suspend_vm(v);
    vxd_send(VM_NOT_EXECUTEABLE, v, 2, 0, 0);
    if (s && !s->ended_posted) {
        s->ended_posted = 1;
        /* (a program that ends before WINOA386 has told of its window:
         * the event would go to window 0; it waits for function 15h) */
        if (s->hwnd) post(v, 0x418, 0); else s->end_waits = 1;
    }
}

/* Close_VM of a DOS VM (vm.c): Close_VM_Notify to the devices, then its
 * programs end as at Ctrl+Alt+Del's Enter (link_close below; the DDK:
 * every device may clean up) */
void shell_vm_closing(struct vm *v)
{
    if (v->ended || v->closing) return;
    vxd_send(CLOSE_VM_NOTIFY, v, 0, 0, 0);
    vm_close(v);
}

/* REBOOT's link (w16vxd.h): the title, and closing the VM */
static int link_title(vu32 h, char *buf, int n)
{
    struct shvm *s = sh_of(vm_of(h));
    int i;
    if (!s || !s->title[0] || n < 1) return 0;
    for (i = 0; i < n - 1 && s->title[i]; i++) buf[i] = s->title[i];
    buf[i] = 0;
    return 1;
}

/* Windows 3.1 (VXSH.386, Ctrl+Alt+Del's Enter with the MS-DOS Prompt in
 * front): SHELL's event 415h, Close_VM_Notify (19h) to the devices, then
 * the VM's program ends (vm_close) and the VM with it: VM_Not_Executeable,
 * the focus to the System VM, event 418h (shell_vm_ended) */
static void link_close(vu32 h)
{
    struct vm *v = vm_of(h);
    if (!v || v == &sysvm || v->ended) return;
    post(v, 0x415, 0);
    vxd_send(CLOSE_VM_NOTIFY, v, 0, 0, 0);
    vm_close(v);
}

struct reboot_link *reboot_link_of(u32 ref)
{
    struct reboot_link *l = (struct reboot_link *)ref;
    if (!l || l->magic != REBOOT_LINK_MAGIC) return 0;
    rb_link = l;
    l->title = link_title;
    l->close = link_close;
    return l;
}

/* the VM's program has ended (vm.c, in that VM): Windows 3.1's sequence,
 * then the event for WINOA386 */
/* VM_Init for a new VM, after the devices had it: VMPOLL's idle
 * detection from the PIF (Windows 3.1's SHELL, VXT.386: VMPoll_Get_Version,
 * then VMPoll_Enable_Disable with AL 1 for Detect Idle Time on, 0 off, EBX
 * the VM, while it handles VM_Init) */
void shell_vm_init(struct vm *v)
{
    struct shvm *sh = sh_of(v);
    struct svcregs s;
    if (!sh) return;
    memset(&s, 0, sizeof(s));
    if (!vxd_service_call(0x0018, 0x00, &s)) return;
    memset(&s, 0, sizeof(s));
    s.eax = 0x0300 | (sh->idle_detect ? 1 : 0);
    s.ebx = VMH(v);
    vxd_service_call(0x0018, 0x01, &s);
}

void shell_vm_ended(struct vm *v)
{
    struct shvm *s = sh_of(v);
    vxd_send(VM_TERMINATE, v, 0, 0, 0);
    suspend_vm(v);
    vxd_send(VM_NOT_EXECUTEABLE, v, 0, 0, 0);
    if (vm_focus == v) {
        focus3(&sysvm, 0, 1);
        vm_set_focus(&sysvm);
    }
    if (s && !s->ended_posted) {
        s->ended_posted = 1;
        /* (its window not known yet: shell_vm_nuked) */
        if (s->hwnd) post(v, 0x418, 0); else s->end_waits = 1;
    }
}
