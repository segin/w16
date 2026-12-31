/**
 * @file mpt.c
 * @brief MPT.DRV, a pretended MCI device for the Media Player's test
 * (tests/mmsystem/mpdev.sh; ARCHITECTURE.md 15.34).
 *
 * SYSTEM.INI [mci] NAME=mpt.drv KIND makes a device of one of the kinds below. Each command is a line in C:\MPT.TXT:
 * the time (ms), the kind's letter, the command. What it plays does not go by the clock, so that two players with the
 * same keys get the same answers: one second is played at once, then the position stays; "short" is at its end after
 * the mode has been asked for six times.
 */
#include <windows.h>
#include <mmsystem.h>

#ifndef MCI_RESOURCE_RETURNED
#define MCI_RESOURCE_RETURNED 0x00010000L
#endif
#define MCI_OPEN_DRIVER 0x0801
#define MCI_CLOSE_DRIVER 0x0802

/** @brief MCI_OPEN_DRIVER_PARMS */
struct opendrv { WORD wDeviceID; LPCSTR lpstrParams; WORD wCustomCommandTable; WORD wType; };

struct kind {
    char name[10];
    BYTE play, eject, files, ms, frames, pause, late;
    DWORD start, length;
    UINT tracks;
};
static struct kind kinds[] = {
    /*           play eject files ms fr pause late  start  length  tracks */
    { "Disc",    1, 1, 0, 1, 1, 1, 0,     0,  120000L,  4 },
    { "Tape",    1, 0, 0, 0, 1, 0, 0,     0,    1000L,  0 },     /* frames only, no pause */
    { "Never",   1, 0, 0, 0, 0, 1, 0,     0,    1000L,  0 },     /* no time format that would do */
    { "Late",    1, 0, 0, 1, 1, 1, 6,     0,   20000L,  0 },     /* not ready at first */
    { "Offset",  1, 0, 0, 1, 1, 1, 0,  5000L,  60000L,  0 },     /* does not begin at 0 */
    { "Hundred", 1, 0, 0, 1, 1, 1, 0,     0, 3600000L, 99 },
    { "Short",   1, 0, 1, 1, 1, 1, 0,     0,    1000L,  0 },     /* files; played to its end */
    { "Window",  1, 0, 0, 1, 1, 1, 0,     0,    1000L,  0 },     /* leaves a window behind when it goes (MCIWND.EXE) */
    { "Mute",    0, 0, 0, 1, 1, 1, 0,     0,    1000L,  0 },     /* cannot play */
};
#define KINDS (sizeof kinds / sizeof kinds[0])

static UINT mode[KINDS], asked[KINDS];
static DWORD pos[KINDS];

extern WORD __cdecl lib_regs[12];       /* dllstart.asm: DI = the instance */
int __cdecl libmain(void) { return 1; }
int FAR PASCAL WEP(int why) { (void)why; return 1; }

static void note(int k, LPCSTR what, DWORD a, DWORD b)
{
    char line[120];
    OFSTRUCT of;
    HFILE f = OpenFile("C:\\MPT.TXT", &of, OF_EXIST) == HFILE_ERROR ? _lcreat("C:\\MPT.TXT", 0) : _lopen("C:\\MPT.TXT", OF_WRITE);
    if (f == HFILE_ERROR)
        return;
    _llseek(f, 0, 2);
    _lwrite(f, line, wsprintf(line, "%lu %c %s %lu %lu\r\n", GetTickCount(), kinds[k].name[0], what, a, b));
    _lclose(f);
}

LRESULT CALLBACK __loadds LeftProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_DESTROY || msg == WM_NCDESTROY || msg == WM_ACTIVATEAPP)
        note(KINDS - 2, "message", msg, 0);
    return DefWindowProc(w, msg, wp, lp);
}

static void leave_window(void)
{
    WNDCLASS c;
    HWND w;
    c.style = 0;
    c.lpfnWndProc = LeftProc;
    c.cbClsExtra = c.cbWndExtra = 0;
    c.hInstance = (HINSTANCE)lib_regs[5];
    c.hIcon = NULL;
    c.hCursor = NULL;
    c.hbrBackground = NULL;
    c.lpszMenuName = NULL;
    c.lpszClassName = "MptLeft";
    RegisterClass(&c);
    w = CreateWindow("MptLeft", "left", WS_OVERLAPPEDWINDOW, 0, 0, 100, 60, NULL, NULL, c.hInstance, NULL);
    note(KINDS - 2, "window", w != 0, 0);
}

static DWORD track_at(int k, DWORD t) { return kinds[k].start + (t - 1) * (kinds[k].length / kinds[k].tracks); }

static DWORD caps(int k, MCI_GETDEVCAPS_PARMS FAR *p)
{
    note(k, "caps", p->dwItem, 0);
    switch ((UINT)p->dwItem) {
    case MCI_GETDEVCAPS_CAN_PLAY: p->dwReturn = kinds[k].play; return 0;
    case MCI_GETDEVCAPS_CAN_EJECT: p->dwReturn = kinds[k].eject; return 0;
    case MCI_GETDEVCAPS_COMPOUND_DEVICE:
    case MCI_GETDEVCAPS_USES_FILES: p->dwReturn = kinds[k].files; return 0;
    }
    return MCIERR_UNSUPPORTED_FUNCTION;
}

static DWORD status(int k, DWORD flags, MCI_STATUS_PARMS FAR *p)
{
    struct kind *d = &kinds[k];
    UINT m;
    switch ((UINT)p->dwItem) {
    case MCI_STATUS_MODE:
        asked[k]++;
        if (d->late && asked[k] <= d->late)
            m = MCI_MODE_NOT_READY;
        else {
            if (d->files && mode[k] == MCI_MODE_PLAY && asked[k] > 6) {
                mode[k] = MCI_MODE_STOP;
                pos[k] = d->start + d->length;
            }
            m = mode[k];
        }
        note(k, "mode", m, 0);
        p->dwReturn = MAKELONG(m, m);           /* (the string is MMSYSTEM's own) */
        return MCI_RESOURCE_RETURNED;
    case MCI_STATUS_POSITION:
        if (flags & MCI_STATUS_START) {
            note(k, "start", 0, 0);
            p->dwReturn = d->start;
        } else if (flags & MCI_TRACK) {
            note(k, "track", p->dwTrack, 0);
            if (!p->dwTrack || p->dwTrack > d->tracks)
                return MCIERR_OUTOFRANGE;
            p->dwReturn = track_at(k, p->dwTrack);
        } else {
            note(k, "position", pos[k], 0);
            p->dwReturn = pos[k];
        }
        return 0;
    case MCI_STATUS_LENGTH: note(k, "length", 0, 0); p->dwReturn = d->length; return 0;
    case MCI_STATUS_NUMBER_OF_TRACKS: note(k, "tracks", 0, 0); p->dwReturn = d->tracks; return 0;
    case MCI_STATUS_CURRENT_TRACK:
        note(k, "current", 0, 0);
        if (!d->tracks)
            return MCIERR_UNSUPPORTED_FUNCTION;
        p->dwReturn = (pos[k] - d->start) / (d->length / d->tracks) + 1;
        return 0;
    }
    note(k, "status?", p->dwItem, flags);
    return MCIERR_UNSUPPORTED_FUNCTION;
}

static DWORD set(int k, DWORD flags, MCI_SET_PARMS FAR *p)
{
    if (flags & MCI_SET_TIME_FORMAT) {
        note(k, "format", p->dwTimeFormat, 0);
        if (p->dwTimeFormat == MCI_FORMAT_MILLISECONDS)
            return kinds[k].ms ? 0 : MCIERR_BAD_TIME_FORMAT;
        return p->dwTimeFormat == MCI_FORMAT_FRAMES && kinds[k].frames ? 0 : MCIERR_BAD_TIME_FORMAT;
    }
    note(k, "set", flags, 0);
    if (flags & MCI_SET_DOOR_OPEN)
        mode[k] = MCI_MODE_OPEN;
    if (flags & MCI_SET_DOOR_CLOSED) {
        mode[k] = MCI_MODE_STOP;
        pos[k] = kinds[k].start;
    }
    return 0;
}

DWORD FAR PASCAL __loadds DriverProc(DWORD id, HANDLE h, UINT msg, DWORD p1, DWORD p2)
{
    int k = (int)id - 1;
    (void)h;
    switch (msg) {
    case DRV_LOAD: case DRV_ENABLE: case DRV_DISABLE: case DRV_FREE: case DRV_CLOSE:
        return 1;
    case DRV_OPEN: {
        struct opendrv FAR *o = (struct opendrv FAR *)p2;
        LPCSTR s;
        if (!o)
            return 0;
        for (s = o->lpstrParams; s && *s == ' '; s++)
            ;
        for (k = 0; k < KINDS && s; k++)
            if (*s && (*s | 0x20) == (kinds[k].name[0] | 0x20)) {
                o->wType = MCI_DEVTYPE_OTHER;
                o->wCustomCommandTable = 0xFFFF;
                return k + 1;
            }
        return 0;
    }
    }
    if (msg < 0x800 || k < 0 || k >= KINDS)
        return 0;
    switch (msg) {
    case MCI_OPEN_DRIVER:
        note(k, "open", p1, 0);
        if (kinds[k].name[0] == 'W')
            leave_window();
        mode[k] = MCI_MODE_STOP;
        asked[k] = 0;
        pos[k] = kinds[k].start;
        return 0;
    case MCI_CLOSE_DRIVER: note(k, "close", p1, 0); return 0;
    case MCI_GETDEVCAPS: return caps(k, (MCI_GETDEVCAPS_PARMS FAR *)p2);
    case MCI_STATUS: return status(k, p1, (MCI_STATUS_PARMS FAR *)p2);
    case MCI_SET: return set(k, p1, (MCI_SET_PARMS FAR *)p2);
    case MCI_INFO: {
        MCI_INFO_PARMS FAR *p = (MCI_INFO_PARMS FAR *)p2;
        note(k, "info", p1, 0);
        lstrcpyn(p->lpstrReturn, kinds[k].name, (int)p->dwRetSize);
        return 0;
    }
    case MCI_PLAY:
        note(k, "play", p1, p1 & MCI_FROM ? ((MCI_PLAY_PARMS FAR *)p2)->dwFrom : 0);
        if (p1 & MCI_FROM)
            pos[k] = ((MCI_PLAY_PARMS FAR *)p2)->dwFrom;
        pos[k] += kinds[k].files ? 0 : kinds[k].ms ? 1000 : 25;
        mode[k] = MCI_MODE_PLAY;
        asked[k] = 0;
        return 0;
    case MCI_SEEK:
        note(k, "seek", p1, ((MCI_SEEK_PARMS FAR *)p2)->dwTo);
        pos[k] = ((MCI_SEEK_PARMS FAR *)p2)->dwTo;
        mode[k] = MCI_MODE_STOP;
        return 0;
    case MCI_PAUSE:
        note(k, "pause", p1, 0);
        if (!kinds[k].pause)
            return MCIERR_UNSUPPORTED_FUNCTION;
        mode[k] = MCI_MODE_PAUSE;
        return 0;
    case MCI_STOP: note(k, "stop", p1, 0); mode[k] = MCI_MODE_STOP; return 0;
    }
    note(k, "other", msg, p1);
    return MCIERR_UNSUPPORTED_FUNCTION;
}
