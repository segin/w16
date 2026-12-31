/**
 * @file adlib.c
 * @brief w16's ADLIB.DRV: a MIDI output device on an AdLib's FM chip (OPL2, port 388h), which Sound Blasters have, too.
 *
 * DriverProc and modMessage as MMSYSTEM calls them (ARCHITECTURE.md 23.2, 24; the messages' numbers as recorded
 * there); fm.c plays. The chip and how it is found: Yamaha's YM3812 application manual (address 388h, data 389h,
 * 3.3 us and 23 us to wait; its timers, whose status bits tell that it is there).
 *
 * modMessage comes from programs and from MCISEQ's timer at interrupt time, one inside the other: a message that comes
 * while another is played waits in a ring, and the one that is at work plays it.
 *
 * SYSTEM.INI [adlib.drv]: port=388 (hexadecimal); channels=auto, all, base (13 to 16) or extended (1 to 10), see fm.c.
 */
#include <windows.h>
#include <conio.h>
#include "fm.h"

#define ENTRY __loadds FAR PASCAL

#define MMSYSERR_BADDEVICEID    2
#define MMSYSERR_NOTENABLED     3
#define MMSYSERR_ALLOCATED      4
#define MMSYSERR_NOTSUPPORTED   8
#define MIDIERR_UNPREPARED      64

#define MODM_GETNUMDEVS         1
#define MODM_GETDEVCAPS         2
#define MODM_OPEN               3
#define MODM_CLOSE              4
#define MODM_DATA               7
#define MODM_LONGDATA           8
#define MODM_RESET              9
#define MODM_GETVOLUME          10
#define MODM_SETVOLUME          11

#define MM_MOM_OPEN             0x3C7
#define MM_MOM_CLOSE            0x3C8
#define MM_MOM_DONE             0x3C9
#define DCB_NOSWITCH            8
#define MHDR_DONE               1
#define MHDR_PREPARED           2
#define MHDR_INQUEUE            4

typedef struct {
    WORD hMidi;
    DWORD dwCallback, dwInstance;
} MOPENDESC;

typedef struct mhdr {
    LPSTR lpData;
    DWORD dwBufferLength, dwBytesRecorded, dwUser, dwFlags;
    struct mhdr FAR *lpNext;
    DWORD reserved;
} FAR *LPMHDR;

struct caps {
    WORD mid, pid, ver;
    char name[32];
    WORD tech, voices, notes, chmask;
    DWORD support;
};

BOOL FAR PASCAL DRIVERCALLBACK(DWORD cb, WORD flags, WORD h, WORD msg, DWORD inst, DWORD p1, DWORD p2);

/* adliba.asm */
extern WORD instance;
WORD __cdecl __far ints_off(void);
void __cdecl __far ints_back(WORD flags);

/* a synthesizer by frequency modulation (4), nine voices, all channels, its volume can be set (1) */
static const struct caps caps = { 1, 0xFFFF, 0x0100, "AdLib FM synthesizer", 4, 9, 9, 0xFFFF, 1 };

static WORD port = 0x388, wait_address = 6, wait_data = 35;
static BYTE there, enabled, is_open;
static struct { DWORD cb, inst; WORD h, flags; } client;
static DWORD volume = 0xFFFFFFFF;

/* ---- the chip ---- */

void opl(FM_BYTE reg, FM_BYTE value)
{
    WORD i;
    outp(port, reg);
    for (i = wait_address; i; i--)
        inp(port);
    outp(port + 1, value);
    for (i = wait_data; i; i--)
        inp(port);
}

/** @brief Whether there is one: its first timer runs out, and says so, when told to. */
static BOOL find(void)
{
    BYTE before, after;
    WORD i;
    opl(4, 0x60);
    opl(4, 0x80);
    before = (BYTE)inp(port);
    opl(2, 0xFF);
    opl(4, 0x21);
    for (i = 0; i < 400; i++)           /* 80 us and more */
        inp(port);
    after = (BYTE)inp(port);
    opl(4, 0x60);
    opl(4, 0x80);
    return !(before & 0xE0) && (after & 0xE0) == 0xC0;
}

/**
 * @brief How many readings of the port last 3.3 and 23 us. On an ISA bus one takes about 1 us; an emulator's take
 * longer, and with 35 of them after each value a chord would come late.
 */
static void measure(void)
{
    DWORD t, n = 0;
    int k;
    for (k = 0; k < 2; k++) {
        DWORD c = 0;
        for (t = GetTickCount(); GetTickCount() == t; )
            ;
        for (t = GetTickCount(); GetTickCount() == t; c++) {
            inp(port); inp(port); inp(port); inp(port); inp(port);
            inp(port); inp(port); inp(port); inp(port); inp(port);
        }
        if (c > n)
            n = c;
    }
    n *= 10;                            /* in 55 ms (and as many looks at the time) */
    wait_data = (WORD)(n * 23 / 55000) + 1;
    wait_address = (WORD)(n * 4 / 55000) + 1;
    if (wait_data > 35) wait_data = 35;
    if (wait_address > 6) wait_address = 6;
}

static void enable(void)
{
    static const char section[] = "adlib.drv", file[] = "system.ini";
    char b[16];
    WORD v = 0;
    int i;
    if (enabled)
        return;
    enabled = 1;
    GetPrivateProfileString(section, "port", "388", b, sizeof b, file);
    for (i = 0; b[i]; i++) {
        char c = b[i] | 0x20;
        if (c >= '0' && c <= '9') v = v << 4 | c - '0';
        else if (c >= 'a' && c <= 'f') v = v << 4 | c - 'a' + 10;
    }
    if (v)
        port = v;
    GetPrivateProfileString(section, "channels", "auto", b, sizeof b, file);
    b[1] |= 0x20;                       /* auto, all, base, extended */
    fm_channels = (b[0] | 0x20) == 'b' ? CH_BASE : (b[0] | 0x20) == 'e' ? CH_EXTENDED : b[1] == 'l' ? CH_ALL : CH_AUTO;
    there = (BYTE)find();
    if (there) {
        measure();
        fm_start();
    }
}

static void disable(void)
{
    if (there)
        fm_silence();
    there = enabled = 0;
}

/* ---- the messages, one after the other ---- */

#define RING 64
static DWORD ring[RING];
static volatile BYTE put, take, playing;
#define ALL_OFF 0xFFFFFFFF              /* (no MIDI message) */
#define LOUDNESS 0xFFFFFFFE

static void play(DWORD m)
{
    WORD f = ints_off();
    if ((BYTE)((put + 1) % RING) != take) {
        ring[put] = m;
        put = (put + 1) % RING;
    }
    if (playing) {
        ints_back(f);
        return;
    }
    playing = 1;
    while (put != take) {
        m = ring[take];
        take = (take + 1) % RING;
        ints_back(f);
        if (m == ALL_OFF)
            fm_reset();
        else if (m == LOUDNESS)
            fm_master(LOWORD(volume));
        else
            fm_message(m);
        f = ints_off();
    }
    playing = 0;
    ints_back(f);
}

static BYTE running;                    /* the last status */

static void short_message(DWORD m)
{
    if ((BYTE)m >= 0xF8)
        return;
    if ((BYTE)m >= 0xF0) {
        running = 0;
        return;
    }
    if ((BYTE)m >= 0x80)
        running = (BYTE)m;
    else if (running)
        m = m << 8 | running;
    else
        return;
    play(m & 0xFFFFFF);
}

/** @brief A buffer: channel messages are played, exclusive ones passed over, but General MIDI's "on". */
static void long_message(LPMHDR h)
{
    static const BYTE gm_on[5] = { 0x7E, 0x7F, 0x09, 0x01, 0xF7 };
    BYTE have = 0, first = 0, exclusive = 0, match = 0;
    WORD n = h->dwBufferLength > 0xFFFF ? 0xFFFF : (WORD)h->dwBufferLength, i;
    WORD off = OFFSETOF(h->lpData), sel = SELECTOROF(h->lpData);
    for (i = 0; i < n; i++) {
        BYTE c;
        WORD at = off + i;
        if (at < off)
            break;                      /* (past its segment: nobody sends notes so) */
        c = *(BYTE FAR *)MAKELP(sel, at);
        if (c >= 0xF8)
            continue;
        if (exclusive) {
            if (match < 5 && (c == gm_on[match] || match == 1)) {
                if (++match == 5)
                    play(ALL_OFF);
            } else
                match = 9;
            if (c < 0x80)
                continue;
            exclusive = 0;
            if (c == 0xF7)
                continue;
        }
        if (c == 0xF0) {
            exclusive = 1;
            match = running = 0;
        } else if (c >= 0x80) {
            running = c >= 0xF0 ? 0 : c;
            have = 0;
        } else if (running) {
            if ((running & 0xE0) == 0xC0)
                play((DWORD)c << 8 | running);
            else if (!have) {
                first = c;
                have = 1;
            } else {
                play((DWORD)c << 16 | (WORD)first << 8 | running);
                have = 0;
            }
        }
    }
    running = 0;
}

static void tell(WORD msg, DWORD p)
{
    if (client.flags & 7)
        DRIVERCALLBACK(client.cb, client.flags, client.h, msg, client.inst, p, 0);
}

DWORD ENTRY MODMESSAGE(WORD dev, WORD msg, DWORD user, DWORD p1, DWORD p2)
{
    WORD i;
    (void)user;
    if (msg == MODM_GETNUMDEVS)
        return there;
    if (dev && msg <= MODM_OPEN)
        return MMSYSERR_BADDEVICEID;
    switch (msg) {
    case MODM_GETDEVCAPS:
        for (i = 0; i < sizeof caps && i < p2; i++)
            ((LPSTR)p1)[i] = ((const char *)&caps)[i];
        return 0;
    case MODM_OPEN:
        if (!there)
            return MMSYSERR_NOTENABLED;
        if (is_open)
            return MMSYSERR_ALLOCATED;
        client.h = ((MOPENDESC FAR *)p1)->hMidi;
        client.cb = ((MOPENDESC FAR *)p1)->dwCallback;
        client.inst = ((MOPENDESC FAR *)p1)->dwInstance;
        client.flags = (HIWORD(p2) & 7) | DCB_NOSWITCH;
        running = 0;
        is_open = 1;
        play(ALL_OFF);
        tell(MM_MOM_OPEN, 0);
        return 0;
    case MODM_GETVOLUME:
        *(DWORD FAR *)p1 = volume;
        return 0;
    case MODM_SETVOLUME:
        volume = p1;
        play(LOUDNESS);
        return 0;
    }
    if (!is_open)
        return MMSYSERR_NOTSUPPORTED;
    switch (msg) {
    case MODM_CLOSE:
        play(ALL_OFF);
        is_open = 0;
        tell(MM_MOM_CLOSE, 0);
        return 0;
    case MODM_DATA:
        short_message(p1);
        return 0;
    case MODM_LONGDATA: {
        LPMHDR h = (LPMHDR)p1;
        if (!(h->dwFlags & MHDR_PREPARED))
            return MIDIERR_UNPREPARED;
        long_message(h);
        h->dwFlags = (h->dwFlags & ~(DWORD)MHDR_INQUEUE) | MHDR_DONE;
        tell(MM_MOM_DONE, (DWORD)h);
        return 0;
    }
    case MODM_RESET:
        play(ALL_OFF);
        return 0;
    }
    return MMSYSERR_NOTSUPPORTED;       /* PREPARE, UNPREPARE: MMSYSTEM does them */
}

LRESULT ENTRY ADLIB_DRIVERPROC(DWORD id, HDRVR h, UINT msg, LPARAM l1, LPARAM l2)
{
    switch (msg) {
    case 0:
        return 0;
    case DRV_LOAD:
        return 1;
    case DRV_ENABLE:
        enable();
        return 0;
    case DRV_DISABLE:
    case DRV_FREE:
        disable();
        return 1;
    case DRV_OPEN:
    case DRV_CLOSE:
        return 1;
    case DRV_QUERYCONFIGURE:
        return 0;
    case DRV_INSTALL:
        return DRVCNF_RESTART;
    case DRV_REMOVE:
        return DRVCNF_OK;
    }
    return DefDriverProc(id, h, msg, l1, l2);
}
