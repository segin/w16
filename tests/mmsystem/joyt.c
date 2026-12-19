/**
 * @file joyt.c
 * @brief JOYT.DRV, a test joystick driver for the MMSYSTEM probe
 *        (tests/mmsystem/mmdev.c, section y; ARCHITECTURE.md 23.1).
 *
 * SYSTEM.INI [drivers] joystick=joyt.drv makes it the joystick driver
 * MMSYSTEM opens. It is an installable driver (DriverProc) with two
 * joysticks: every call is recorded (the message, both parameters, the
 * 16 bytes behind each one that is a readable pointer before the answer
 * and after it, the answer), and JoytDump hands the records to the probe
 * as text after each step, so that the log shows what MMSYSTEM sends a
 * joystick driver for each joy* function and what it makes of the answer.
 *
 * Its answers to the joystick messages, numbered as Wine's mmddk.h of
 * before 2002 (X11 licence) gives them (DRV_RESERVED 800h): 801h (the
 * number of joysticks) 2; 802h (the capabilities, lParam1 a JOYCAPS of
 * lParam2 bytes) a JOYCAPS of its own; 901h (the position, lParam1 a
 * JOYINFO) a position that moves 10h further at each call, the button
 * of joystick 1 down every other call; 902h (calibration) 0. Anything
 * else 0. Which messages MMSYSTEM sends, and when, is what the records
 * show.
 */
#include <windows.h>

/** @brief The library's start (tests/apps/dllstart.asm). @return 1 */
int __cdecl libmain(void)
{
    return 1;
}

/** @brief The library's end. @param exiting unused @return 1 */
int FAR PASCAL WEP(int exiting)
{
    (void)exiting;
    return 1;
}

#define NREC 64
static struct rec {
    WORD msg;
    DWORD id, p1, p2, ret;
    BYTE b1[16], a1[16], b2[16], a2[16];
    BYTE n1, n2;
} recs[NREC];
static WORD nrec, lost;
static WORD poscount;

/**
 * @brief Whether a parameter is a pointer to 16 readable bytes.
 * @param p it
 * @return TRUE if so
 */
static BOOL readable(DWORD p)
{
    return HIWORD(p) >= 8 && !IsBadReadPtr((void FAR *)p, 16);
}

/**
 * @brief The answer to one call (as a joystick driver with two joysticks).
 * @param id the open instance @param msg the message
 * @param p1 @param p2 its parameters
 * @return the answer
 */
static DWORD answer(DWORD id, WORD msg, DWORD p1, DWORD p2)
{
    (void)id;
    switch (msg) {
    case DRV_LOAD: case DRV_ENABLE: case DRV_DISABLE: case DRV_FREE: case DRV_CLOSE:
        return 1;
    case DRV_OPEN:
        return 1;
    case 0x801:                         /* the number of joysticks */
        return 2;
    case 0x802: {                       /* the capabilities */
        WORD FAR *c = (WORD FAR *)p1;
        WORD i, n = (WORD)p2;
        if (!readable(p1))
            return 0;
        for (i = 0; i < n / 2; i++)
            c[i] = 0;
        if (n >= 4) {
            c[0] = 0x1234;              /* wMid */
            c[1] = 0x5678;              /* wPid */
        }
        if (n >= 36)
            lstrcpy((LPSTR)(c + 2), "JOYT");    /* szPname (32) */
        if (n >= 62) {
            c[18] = 10; c[19] = 1000;   /* wXmin, wXmax */
            c[20] = 20; c[21] = 2000;   /* wYmin, wYmax */
            c[22] = 30; c[23] = 3000;   /* wZmin, wZmax */
            c[24] = 4;                  /* wNumButtons */
            c[25] = 10; c[26] = 100;    /* wPeriodMin, wPeriodMax */
        }
        return 0;
    }
    case 0x901: {                       /* the position */
        WORD FAR *j = (WORD FAR *)p1;
        if (!readable(p1))
            return 0;
        poscount++;
        j[0] = 0x100 + poscount * 0x10; /* wXpos */
        j[1] = 0x200 + poscount * 0x10; /* wYpos */
        j[2] = 0x300;                   /* wZpos */
        j[3] = (poscount & 1) ? 1 : 0;  /* wButtons */
        return 0;
    }
    }
    return 0;
}

/**
 * @brief The driver's entry: the call recorded around its answer.
 * @param id the open instance @param h the driver's handle
 * @param msg the message @param p1 @param p2 its parameters
 * @return the answer
 */
LRESULT FAR PASCAL __loadds DriverProc(DWORD id, HDRVR h, UINT msg, LPARAM p1, LPARAM p2)
{
    struct rec *r = nrec < NREC ? &recs[nrec++] : NULL;
    DWORD ret;
    (void)h;
    if (!r)
        lost++;
    if (r) {
        r->msg = msg;
        r->id = id;
        r->p1 = p1;
        r->p2 = p2;
        r->n1 = (BYTE)readable(p1);
        r->n2 = (BYTE)readable(p2);
        if (r->n1)
            hmemcpy(r->b1, (void FAR *)p1, 16);
        if (r->n2)
            hmemcpy(r->b2, (void FAR *)p2, 16);
    }
    ret = answer(id, msg, p1, p2);
    if (r) {
        r->ret = ret;
        if (r->n1)
            hmemcpy(r->a1, (void FAR *)p1, 16);
        if (r->n2)
            hmemcpy(r->a2, (void FAR *)p2, 16);
    }
    return ret;
}

/** @brief 16 bytes as hex. @param o the text's end @param b them
 *  @return the new end */
static LPSTR hex16(LPSTR o, const BYTE *b)
{
    int i;
    for (i = 0; i < 16; i++)
        o += wsprintf(o, "%02X", b[i]);
    return o;
}

/**
 * @brief The records since the last call, as lines ("  JOY ...") in out,
 *        then forgotten.
 * @param out the text (at least 200 bytes a record)
 * @param n its size
 * @return the records given
 */
WORD FAR PASCAL __loadds JoytDump(LPSTR out, WORD n)
{
    WORD i, k = 0;
    LPSTR o = out;
    *o = 0;
    for (i = 0; i < nrec && (WORD)(o - out) + 220 < n; i++, k++) {
        struct rec *r = &recs[i];
        o += wsprintf(o, "  JOY msg %04X id %08lX p1 %08lX p2 %08lX -> %08lX", r->msg, r->id, r->p1, r->p2, r->ret);
        if (r->n1) {
            o += wsprintf(o, " [p1 ");
            o = hex16(o, r->b1);
            o += wsprintf(o, " > ");
            o = hex16(o, r->a1);
            o += wsprintf(o, "]");
        }
        if (r->n2) {
            o += wsprintf(o, " [p2 ");
            o = hex16(o, r->b2);
            o += wsprintf(o, " > ");
            o = hex16(o, r->a2);
            o += wsprintf(o, "]");
        }
        o += wsprintf(o, "\r\n");
    }
    if (lost)
        o += wsprintf(o, "  JOY (%u records lost)\r\n", lost);
    nrec = 0;
    lost = 0;
    return k;
}
