/**
 * @file mail.c
 * @brief VREDIR.386: mailslots, and the services other devices call
 * (ARCHITECTURE.md 12.29).
 */
#include "vr.h"

/** @brief The procedure IFSMGR calls for mailslots. */
int __cdecl vr_mailslot(struct ioreq *p)
{
    dbg("VR mailslot "); dbgx(p->flags); dbg("\r\n");
    p->error = 0;
    return 0;
}

/** @brief Service 1: Windows' version and the browser's, for announcements. */
vu32 __cdecl vr_service1(vu32 windows, vu32 browser)
{
    (void)windows;
    (void)browser;
    return 0;
}
/** @brief Service 2: what this computer is (clear, set) on a LANA. */
vu32 __cdecl vr_service2(vu32 clear, vu32 on, vu32 lana)
{
    (void)clear;
    (void)on;
    (void)lana;
    return 0;
}
/** @brief Service 3: something announced has changed. */
vu32 __cdecl vr_service3(vu32 lana)
{
    (void)lana;
    return 0;
}
/** @brief Service 4: announce again in ms milliseconds. */
vu32 __cdecl vr_service4(vu32 lana, vu32 ms)
{
    (void)lana;
    (void)ms;
    return 0;
}
/** @brief Service 5: the browser's procedures. @return the one before */
vu32 __cdecl vr_service5(vu32 state, vu32 packet, vu32 ctx)
{
    (void)state;
    (void)packet;
    (void)ctx;
    return 0;
}
/** @brief Service 6: be the master browser (1), or not (0). */
vu32 __cdecl vr_service6(vu32 lana, vu32 cmd)
{
    (void)lana;
    return cmd == 1;
}
/** @brief Service 7: a message sent. @return DOS's error */
vu32 __cdecl vr_service7(vu32 buf, vu32 n, vu32 target, vu32 fn, vu32 ctx, vu32 lana)
{
    (void)buf;
    (void)n;
    (void)target;
    (void)fn;
    (void)ctx;
    (void)lana;
    return E_ACCESS;
}
/** @brief Service 8: a debugging command. @return 1: not taken */
vu32 __cdecl vr_service8(vu32 name, vu32 fn)
{
    (void)name;
    (void)fn;
    return 1;
}
