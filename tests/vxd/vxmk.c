/**
 * @file vxmk.c
 * @brief VXMK.386, a probe VxD of w16's own (test only): a MIDI keyboard that nobody has to play
 *        (tests/sbvxdprobe.sh, sbkeys). The emulators have no MIDI input: this device is the MPU-401 at 330h
 *        and 331h, and every 250 ms a note is in it, on and off. The interrupt is the card's own, a real one, through the 8259 and
 *        whoever has virtualised it: the DSP is asked for one (command F2h).
 */
#include "w16vxd.h"
#pragma data_seg("_TEXT", "CODE")

void __cdecl vmm_time_out(struct vregs *r);
void __cdecl vmm_install_io(struct vregs *r);
extern vu32 p_timer, p_io;

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

#define DSP 0x22C
#define MPU 0x330
#define ACK 0xFE

static vu8 queue[64];
static vu32 head, tail, uart, key = 60;

static void zero(struct vregs *r)
{
    vu32 i;
    for (i = 0; i < sizeof *r / 4; i++) ((vu32 *)r)[i] = 0;
}

static void put(vu32 b)
{
    if ((tail + 1 & 63) == head) return;
    queue[tail] = (vu8)b;
    tail = tail + 1 & 63;
}

static void later(void)
{
    struct vregs r;
    zero(&r);
    r.eax = 250;
    r.esi = p_timer;
    vmm_time_out(&r);
}

void __cdecl vxmk_timer(struct vregs *r)
{
    vu32 i;
    (void)r;
    if (uart) {
        put(0x90);
        put(key);
        put(100);
        put(key);                       /* and off again, without its status byte (running status) */
        put(0);
        key = key == 71 ? 60 : key + 1;
        for (i = 0; i < 1000 && inb(DSP) & 0x80; i++) ;
        outb(DSP, 0xF2);
    }
    later();
}

/** @brief The two ports: EDX the port, ECX bit 2 out, EAX the byte */
void __cdecl vxmk_ports(struct vregs *r)
{
    if (r->ecx & 4) {
        if (r->edx == MPU + 1) {
            uart = (r->eax & 0xFF) == 0x3F;
            head = tail;
            put(ACK);
        }
        return;
    }
    r->eax &= ~0xFFu;
    if (r->edx == MPU + 1) r->eax |= head == tail ? 0x80 : 0;
    else if (head != tail) { r->eax |= queue[head]; head = head + 1 & 63; }
}

void __cdecl vxmk_control(struct vregs *r)
{
    struct vregs s;
    vu32 i;
    if (r->eax == DEVICE_INIT)
        for (i = 0; i < 2; i++) {
            zero(&s);
            s.edx = MPU + i;
            s.esi = p_io;
            vmm_install_io(&s);
        }
    if (r->eax == INIT_COMPLETE) later();
    r->eflags &= ~VF_CF;
}
