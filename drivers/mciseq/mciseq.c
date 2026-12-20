/**
 * @file mciseq.c
 * @brief w16's MCISEQ.DRV: the MCI driver for MIDI files.
 *
 * A Standard MIDI File (format 0 or 1, also inside a RIFF RMID form) is
 * read into memory and its tracks merged into one list of events in time
 * order, with a tempo map for turning ticks into time. Each device with a
 * file has a task of its own (mmTaskCreate) that plays: it sends what is
 * due on the MIDI port and sets a one-shot multimedia timer for the next
 * event, whose callback (mstimer.c, a fixed segment) only wakes the task.
 *
 * Observed on Windows 3.1's MCISEQ.DRV (tests/mmsystem/mci/seq1.txt,
 * seq2.txt; README.md here), and done the same way:
 * - no command table of its own: MMSYSTEM's for the sequencer type (523);
 *   the driver ID it answers is the MCI device ID;
 * - without a file every command but capability, info product and close
 *   is MCIERR_UNSUPPORTED_FUNCTION; so are record, save, set audio, door;
 * - capability: can play, compound device, uses files, has audio true;
 *   can record, can save, can eject, has video false; info product "MIDI
 *   Sequencer", file the full upper-case path;
 * - a PPQN file starts in song-pointer time (sixteenth notes), tempo in
 *   beats a minute (CANYON.MID: 170), port the MIDI mapper, slave "file",
 *   master "none", division type PPQN; lengths and
 *   positions in SMPTE formats are colonized hh:mm:ss:ff (30 drop as 30);
 * - the port is opened when a play starts and its error is the command's
 *   (MIDIERR_NODEVICE when the mapper has nothing behind it), before the
 *   range is checked (MCIERR_OUTOFRANGE); port "none" plays in silence;
 * - a play ends at its "to" exactly (status position); a play cut short
 *   by another play, by pause or by close is notified
 *   MCI_NOTIFY_ABORTED, one that ends MCI_NOTIFY_SUCCESSFUL;
 * - pause stops (mode "paused", also when nothing was playing), resume is
 *   MCIERR_UNSUPPORTED_FUNCTION; a play goes on from the position;
 * - set tempo 0, set offset in a PPQN file and positions past the end are
 *   MCIERR_OUTOFRANGE; set port n past the devices
 *   MCIERR_SEQ_PORT_NONEXISTENT; slave and master "midi" or "smpte"
 *   MCIERR_UNSUPPORTED_FUNCTION; set tempo changes the speed, not the
 *   time conversions (they follow the file's tempo map); status tempo is
 *   the file's last tempo; status offset the SMPTE offset event's bytes
 *   (0 without one);
 * - times follow 3.1's own reckoning (README.md: a stretch between tempo
 *   changes goes at the later change's tempo, change times in whole
 *   milliseconds, whole microseconds a tick); a song ends with its last
 *   event, not the end of track; a time is the nearest tick, a play ends
 *   at the first tick at or after its "to";
 * - playing sends every event as a whole short message (no running
 *   status), first the channel messages before the start other than notes
 *   (programs, controllers, pitch bend); stopping sends sustain off on all
 *   16 channels and closes the port.
 */
#include "mciseq.h"

HINSTANCE ms_hinst;

#define NDEV 8
static DEV devtab[NDEV];
static DEV *devs[NDEV];

/* ---- arithmetic ---- */

/** @brief a * b / c, the product in 64 bits.
 *  @return the quotient, truncated */
static DWORD muldiv(DWORD a, DWORD b, DWORD c)
{
    DWORD hi = 0, lo = 0, q = 0, r = 0;
    int i;
    for (i = 0; i < 32; i++) {
        hi = (hi << 1) | (lo >> 31);
        lo <<= 1;
        if (b & 0x80000000UL) {
            DWORD o = lo;
            lo += a;
            if (lo < o)
                hi++;
        }
        b <<= 1;
    }
    for (i = 0; i < 64; i++) {
        DWORD top = r & 0x80000000UL;
        r = (r << 1) | (hi >> 31);
        hi = (hi << 1) | (lo >> 31);
        lo <<= 1;
        q <<= 1;
        if (top || r >= c) {
            r -= c;
            q |= 1;
        }
    }
    return q;
}

static EVENT _huge *events(DEV *d)
{
    return (EVENT _huge *)GlobalLock(d->hev);
}

/* ---- the tempo map: ticks to microseconds and back ---- */

/** @brief The time of tick t in microseconds (the file's tempo map). */
static DWORD tick_us(DEV *d, DWORD t)
{
    TEMPO FAR *m;
    UINT i;
    DWORD r;
    if (d->smpte)
        return muldiv(t, 1000000UL, d->fps * d->tpf);
    m = (TEMPO FAR *)GlobalLock(d->htempo);
    for (i = d->ntempo - 1; i && m[i].tick > t; i--)
        ;
    /* whole microseconds a tick (3.1's lengths: 4127 ticks at 352941 us a
       quarter of 96 are 15171 ms, 4127 x 3676 us) */
    r = m[i].us + (t - m[i].tick) * (m[i].usq / d->div);
    GlobalUnlock(d->htempo);
    return r;
}

/** @brief The tick at microseconds us (the file's tempo map). */
static DWORD us_tick(DEV *d, DWORD us)
{
    TEMPO FAR *m;
    UINT i;
    DWORD r;
    if (d->smpte)
        return muldiv(us, d->fps * d->tpf, 1000000UL);
    m = (TEMPO FAR *)GlobalLock(d->htempo);
    for (i = d->ntempo - 1; i && m[i].us > us; i--)
        ;
    {
        /* the nearest tick (3.1: a seek to 5000 ms in CANYON.MID reads
           5000; to 100 ms in mkmidi.py's T1, 5208 us a tick, 99) */
        DWORD per = m[i].usq / d->div ? m[i].usq / d->div : 1;
        r = m[i].tick + (us - m[i].us + per / 2) / per;
    }
    GlobalUnlock(d->htempo);
    return r;
}

/* ---- time formats ---- */

static DWORD smpte_fps(DWORD f)
{
    return f == MCI_FORMAT_SMPTE_24 ? 24 : f == MCI_FORMAT_SMPTE_25 ? 25 : 30;
}

static BOOL is_smpte(DWORD f)
{
    return f == MCI_FORMAT_SMPTE_24 || f == MCI_FORMAT_SMPTE_25 || f == MCI_FORMAT_SMPTE_30 ||
           f == MCI_FORMAT_SMPTE_30DROP;
}

/** @brief A position in the device's time format from ticks (an SMPTE
 *  time packed hh, mm, ss, ff from the low byte). */
static DWORD to_fmt(DEV *d, DWORD t)
{
    DWORD ms, fr;
    if (d->tfmt == SEQ_FORMAT_SONGPTR)
        return muldiv(t, 4, d->div);
    if (d->smpte && is_smpte(d->tfmt)) {
        /* an SMPTE file: its own frames, laid out at the asked-for rate
           (3.1: a second of a 25-frame file is 00:00:00:25 in SMPTE 30) */
        DWORD n = t / d->tpf, r = smpte_fps(d->tfmt), sec = n / r;
        return (sec / 3600) | ((sec / 60 % 60) << 8) | ((sec % 60) << 16) | ((n % r) << 24);
    }
    ms = (tick_us(d, t) + 500) / 1000;
    if (!is_smpte(d->tfmt))
        return ms;
    fr = (ms % 1000) * smpte_fps(d->tfmt) / 1000;
    ms /= 1000;
    return (ms / 3600) | ((ms / 60 % 60) << 8) | ((ms % 60) << 16) | (fr << 24);
}

/** @brief Ticks from a position in the device's time format. */
static DWORD from_fmt(DEV *d, DWORD v)
{
    DWORD us;
    if (d->tfmt == SEQ_FORMAT_SONGPTR)
        return muldiv(v, d->div, 4);
    if (is_smpte(d->tfmt) && d->smpte) {
        DWORD s = (v & 0xFF) * 3600UL + ((v >> 8) & 0xFF) * 60UL + ((v >> 16) & 0xFF);
        return (s * smpte_fps(d->tfmt) + ((v >> 24) & 0xFF)) * d->tpf;
    }
    if (is_smpte(d->tfmt)) {
        DWORD s = (v & 0xFF) * 3600UL + ((v >> 8) & 0xFF) * 60UL + ((v >> 16) & 0xFF);
        us = s * 1000000UL + muldiv((v >> 24) & 0xFF, 1000000UL, smpte_fps(d->tfmt));
    } else {
        if (v > 4294967UL)
            return 0xFFFFFFFFUL;
        us = v * 1000UL;
    }
    return us_tick(d, us);
}

static DWORD fmt_return(DEV *d)
{
    return is_smpte(d->tfmt) ? MCI_COLONIZED4_RETURN : 0;
}

/* ---- the file ---- */

/* big-endian numbers in the file */
static DWORD be32(BYTE _huge *p)
{
    return ((DWORD)p[0] << 24) | ((DWORD)p[1] << 16) | ((DWORD)p[2] << 8) | p[3];
}

static WORD be16(BYTE _huge *p)
{
    return (WORD)((p[0] << 8) | p[1]);
}

/** @brief One track being read: where it is and what comes next. */
typedef struct {
    DWORD at, end;                      /* file offsets */
    DWORD tick;                         /* the next event's */
    BYTE run;                           /* running status */
    BOOL done;
} TRK;

static DWORD varlen(BYTE _huge *f, DWORD *at, DWORD end)
{
    DWORD v = 0;
    int n = 0;
    while (*at < end && n++ < 4) {
        BYTE b = f[(*at)++];
        v = (v << 7) | (b & 0x7F);
        if (!(b & 0x80))
            break;
    }
    return v;
}

static void trk_next(BYTE _huge *f, TRK *t)
{
    if (t->at >= t->end) {
        t->done = TRUE;
        return;
    }
    t->tick += varlen(f, &t->at, t->end);
}

/** @brief Reads the file, merges its tracks into the event list and
 *  builds the tempo map.
 *  @return 0 or an MCIERR_ value */
static DWORD load(DEV *d, LPCSTR name)
{
    OFSTRUCT of;
    HFILE h;
    DWORD size, mthd = 0, ntrk, k, nev = 0, cap;
    BYTE _huge *f;
    HGLOBAL htrk;
    TRK FAR *trk;
    EVENT _huge *ev = 0;
    TEMPO FAR *tm;
    DWORD FAR *sx;
    UINT pass;
    if (OpenFile(name, &of, OF_EXIST) == HFILE_ERROR)
        return MCIERR_FILE_NOT_FOUND;
    lstrcpyn(d->path, of.szPathName, sizeof d->path);
    AnsiUpper(d->path);
    h = _lopen(d->path, OF_READ | OF_SHARE_DENY_WRITE);
    if (h == HFILE_ERROR)
        h = _lopen(d->path, OF_READ);
    if (h == HFILE_ERROR)
        return MCIERR_FILE_NOT_FOUND;
    size = _llseek(h, 0, 2);
    _llseek(h, 0, 0);
    if (size < 22 || !(d->hfile = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, size))) {
        _lclose(h);
        return size < 22 ? MCIERR_INVALID_FILE : MCIERR_OUT_OF_MEMORY;
    }
    f = (BYTE _huge *)GlobalLock(d->hfile);
    if ((DWORD)_hread(h, f, size) != size) {
        _lclose(h);
        GlobalUnlock(d->hfile);
        return MCIERR_INVALID_FILE;
    }
    _lclose(h);
    /* a RIFF RMID form: its "data" chunk holds the MIDI file */
    if (!_fmemcmp(f, "RIFF", 4) && !_fmemcmp(f + 8, "RMID", 4)) {
        DWORD at = 12;
        while (at + 8 <= size) {
            DWORD n = (DWORD)f[at + 4] | ((DWORD)f[at + 5] << 8) | ((DWORD)f[at + 6] << 16) |
                      ((DWORD)f[at + 7] << 24);
            if (!_fmemcmp(f + at, "data", 4)) {
                mthd = at + 8;
                if (n < size - mthd)
                    size = mthd + n;
                break;
            }
            at += 8 + n + (n & 1);
        }
    }
    if (mthd + 14 > size || _fmemcmp(f + mthd, "MThd", 4) || be32(f + mthd + 4) < 6 ||
        be16(f + mthd + 8) > 1)
        goto bad;
    ntrk = be16(f + mthd + 10);
    d->div = be16(f + mthd + 12);
    if (!ntrk || !d->div)
        goto bad;
    if (d->div & 0x8000) {
        d->smpte = TRUE;
        d->fps = (DWORD)(BYTE)(-(signed char)(d->div >> 8));
        if (d->fps == 29)
            d->fps = 30;
        d->tpf = d->div & 0xFF;
        if (!d->fps || !d->tpf)
            goto bad;
    }
    htrk = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, ntrk * sizeof(TRK));
    if (!htrk)
        goto nomem;
    trk = (TRK FAR *)GlobalLock(htrk);
    /* two passes: count the events, then store them */
    for (pass = 0; pass < 2; pass++) {
        DWORD at = mthd + 8 + be32(f + mthd + 4);
        UINT nsx = 0, ntempo = 1;
        for (k = 0; k < ntrk; k++) {
            DWORD n;
            while (at + 8 <= size && _fmemcmp(f + at, "MTrk", 4))
                at += 8 + be32(f + at + 4);
            if (at + 8 > size) {
                trk[k].done = TRUE;
                continue;
            }
            n = be32(f + at + 4);
            trk[k].at = at + 8;
            trk[k].end = at + 8 + n > size ? size : at + 8 + n;
            trk[k].tick = 0;
            trk[k].run = 0;
            trk[k].done = FALSE;
            trk_next(f, &trk[k]);
            at = trk[k].end;
        }
        if (pass) {
            tm = (TEMPO FAR *)GlobalLock(d->htempo);
            sx = (DWORD FAR *)GlobalLock(d->hsx);
            tm[0].tick = 0;
            tm[0].usq = 500000UL;
            tm[0].us = 0;
        }
        nev = 0;
        d->lenticks = 0;
        for (;;) {
            /* the track whose next event comes first */
            DWORD best = 0xFFFFFFFFUL, msg = 0;
            int b = -1;
            BYTE st;
            TRK FAR *t;
            for (k = 0; k < ntrk; k++)
                if (!trk[k].done && trk[k].tick < best) {
                    best = trk[k].tick;
                    b = (int)k;
                }
            if (b < 0)
                break;
            t = &trk[b];
            st = f[t->at];
            if (st & 0x80)
                t->at++;
            else
                st = t->run;
            if (st == 0xFF) {                   /* meta */
                BYTE type = t->at < t->end ? f[t->at++] : 0;
                DWORD n = varlen(f, &t->at, t->end);
                if (type == 0x54 && n >= 4 && pass)    /* SMPTE offset: its
                    bytes as they are (3.1: CANYON.MID's 60h hour byte, with
                    the frame-rate bits, is "96:00:00:00") */
                    d->offset = f[t->at] | ((DWORD)f[t->at + 1] << 8) |
                                ((DWORD)f[t->at + 2] << 16) | ((DWORD)f[t->at + 3] << 24);
                if (type == 0x51 && n >= 3) {
                    msg = EV_TEMPO | ((DWORD)f[t->at] << 16) | ((DWORD)f[t->at + 1] << 8) |
                          f[t->at + 2];
                    if (pass && !(msg & 0xFFFFFF))
                        msg |= 1;
                    if (pass) {
                        if (tm[ntempo - 1].tick == t->tick)
                            tm[ntempo - 1].usq = msg & 0xFFFFFF;
                        else {
                            tm[ntempo].tick = t->tick;
                            tm[ntempo].usq = msg & 0xFFFFFF;
                            ntempo++;
                        }
                    } else
                        ntempo++;
                }
                t->at += n;
                if (type == 0x2F)
                    t->at = t->end;
            } else if (st == 0xF0 || st == 0xF7) {  /* system exclusive */
                DWORD n = varlen(f, &t->at, t->end);
                if (pass) {
                    sx[2 * nsx] = st == 0xF0 ? t->at - 1 : t->at;
                    sx[2 * nsx + 1] = st == 0xF0 ? n + 1 : n;
                }
                msg = EV_SYSEX | nsx++;
                t->at += n;
            } else if (st >= 0x80) {
                BYTE d1 = t->at < t->end ? f[t->at++] : 0, d2 = 0;
                t->run = st;
                if ((st & 0xE0) != 0xC0)
                    d2 = t->at < t->end ? f[t->at++] : 0;
                msg = st | ((DWORD)d1 << 8) | ((DWORD)d2 << 16);
            } else {
                t->at = t->end;                 /* no status: the track ends */
            }
            if (msg) {
                /* the song ends with its last event, not with the end of
                   track's delta (3.1: CANYON.MID is 121363 ms long) */
                if (t->tick > d->lenticks)
                    d->lenticks = t->tick;
                if (pass) {
                    ev[nev].tick = t->tick;
                    ev[nev].msg = msg;
                }
                nev++;
            }
            trk_next(f, t);
        }
        if (!pass) {
            cap = nev ? nev : 1;
            d->hev = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, cap * sizeof(EVENT));
            d->htempo = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, ntempo * sizeof(TEMPO));
            d->hsx = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, (nsx ? nsx : 1) * 2 * sizeof(DWORD));
            if (!d->hev || !d->htempo || !d->hsx) {
                GlobalUnlock(htrk);
                GlobalFree(htrk);
                goto nomem;
            }
            ev = events(d);
        } else {
            d->nev = nev;
            d->lastusq = tm[ntempo - 1].usq;
            /* the music's own map, for playing (3.1 plays tempo changes
               where they are, seq7.txt: mkmidi.py's U1 ends after 3.5 s,
               its reported length 4.5 s) */
            d->htrue = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, ntempo * sizeof(TEMPO));
            if (d->htrue) {
                TEMPO FAR *tt = (TEMPO FAR *)GlobalLock(d->htrue);
                UINT k;
                for (k = 0; k < ntempo; k++) {
                    tt[k].tick = tm[k].tick;
                    tt[k].usq = tm[k].usq;
                    tt[k].us = k ? tt[k - 1].us + muldiv(tm[k].tick - tm[k - 1].tick, tm[k - 1].usq, d->div) : 0;
                }
                GlobalUnlock(d->htrue);
                d->ntrue = ntempo;
            }
            /* the map as Windows 3.1's times come out (tests/mmsystem/mci/
               seq5.txt, seq6.txt over mkmidi.py's files): the stretch from
               one tempo change to the next goes at the later one's tempo,
               the last tempo from the second-last change on; each change's
               time is kept in whole milliseconds, truncated; a tick's time
               is its stretch's start and whole microseconds a tick
               (to_fmt rounds it to the millisecond) */
            {
                UINT k, n = ntempo > 1 ? ntempo - 1 : 1;
                DWORD ms = 0;
                for (k = 0; k < n; k++) {
                    DWORD usq = tm[k + 1 < ntempo ? k + 1 : ntempo - 1].usq;
                    if (k) {
                        ms = (ms * 1000UL + (tm[k].tick - tm[k - 1].tick) *
                              (tm[k - 1].usq / d->div)) / 1000UL;
                    }
                    tm[k].us = ms * 1000UL;
                    tm[k].usq = usq;
                }
                d->ntempo = n;
            }
            d->nsx = nsx;
            GlobalUnlock(d->htempo);
            GlobalUnlock(d->hsx);
        }
    }
    GlobalUnlock(d->hev);
    GlobalUnlock(htrk);
    GlobalFree(htrk);
    GlobalUnlock(d->hfile);
    return 0;
bad:
    GlobalUnlock(d->hfile);
    return MCIERR_INVALID_FILE;
nomem:
    GlobalUnlock(d->hfile);
    return MCIERR_OUT_OF_MEMORY;
}

static void unload(DEV *d)
{
    if (d->hfile)
        GlobalFree(d->hfile);
    if (d->hev)
        GlobalFree(d->hev);
    if (d->htempo)
        GlobalFree(d->htempo);
    if (d->hsx)
        GlobalFree(d->hsx);
    if (d->htrue)
        GlobalFree(d->htrue);
    d->hfile = d->hev = d->htempo = d->hsx = d->htrue = 0;
}

/* ---- playing ---- */

static void out_short(DEV *d, DWORD m)
{
    BYTE st = (BYTE)m, ch = st & 0x0F, note = (BYTE)(m >> 8);
    if ((st & 0xF0) == 0x90 && (m >> 16) & 0x7F)
        d->notes[ch][note >> 3] |= 1 << (note & 7);
    else if ((st & 0xF0) == 0x80 || (st & 0xF0) == 0x90)
        d->notes[ch][note >> 3] &= ~(1 << (note & 7));
    if (d->mo)
        midiOutShortMsg(d->mo, m);
}

static void out_sysex(DEV *d, UINT n)
{
    DWORD FAR *sx;
    DWORD at, len;
    MIDIHDR mh;
    HGLOBAL hb;
    LPSTR p;
    if (!d->mo)
        return;
    sx = (DWORD FAR *)GlobalLock(d->hsx);
    at = sx[2 * n];
    len = sx[2 * n + 1];
    GlobalUnlock(d->hsx);
    if (!len || len > 0xFFF0)
        return;
    hb = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, len);
    if (!hb)
        return;
    p = (LPSTR)GlobalLock(hb);
    hmemcpy(p, (BYTE _huge *)GlobalLock(d->hfile) + at, len);
    GlobalUnlock(d->hfile);
    _fmemset(&mh, 0, sizeof mh);
    mh.lpData = p;
    mh.dwBufferLength = len;
    if (!midiOutPrepareHeader(d->mo, &mh, sizeof mh)) {
        midiOutLongMsg(d->mo, &mh, sizeof mh);
        while (!(mh.dwFlags & MHDR_DONE) && (mh.dwFlags & MHDR_INQUEUE))
            Yield();
        midiOutUnprepareHeader(d->mo, &mh, sizeof mh);
    }
    GlobalUnlock(hb);
    GlobalFree(hb);
}

/** @brief The music's own time of tick t, microseconds (the true map). */
static DWORD true_us(DEV *d, DWORD t)
{
    TEMPO FAR *m;
    UINT i;
    DWORD r;
    if (d->smpte || !d->htrue)
        return tick_us(d, t);
    m = (TEMPO FAR *)GlobalLock(d->htrue);
    for (i = d->ntrue - 1; i && m[i].tick > t; i--)
        ;
    r = m[i].us + muldiv(t - m[i].tick, m[i].usq, d->div);
    GlobalUnlock(d->htrue);
    return r;
}

/** @brief The tick the music has reached at microseconds us (true map). */
static DWORD true_tick(DEV *d, DWORD us)
{
    TEMPO FAR *m;
    UINT i;
    DWORD r;
    if (d->smpte || !d->htrue)
        return us_tick(d, us);
    m = (TEMPO FAR *)GlobalLock(d->htrue);
    for (i = d->ntrue - 1; i && m[i].us > us; i--)
        ;
    r = m[i].tick + muldiv(us - m[i].us, d->div, m[i].usq);
    GlobalUnlock(d->htrue);
    return r;
}

/** @brief The time of tick t from the play's start, in microseconds: the
 *  music's own timing (a set tempo replaces the file's for the speed). */
static DWORD play_us(DEV *d, DWORD t)
{
    if (d->tempo && !d->smpte)
        return muldiv(t - d->from, 60000000UL / d->tempo, d->div);
    return true_us(d, t) - d->us0;
}

/** @brief Microseconds since the play began. timeGetTime can step back
 *  a little right after the timers were stopped and started again
 *  (observed: a play started after a pause read a position past the end
 *  at once): a time before the start counts as the start. */
static DWORD elapsed_us(DEV *d)
{
    DWORD e = timeGetTime() - d->t0;
    if ((long)e < 0)
        e = 0;
    return e * 1000UL;
}

/** @brief The tick the play has reached. */
static DWORD play_tick(DEV *d)
{
    DWORD us = elapsed_us(d), t;
    if (d->tempo && !d->smpte)
        t = d->from + muldiv(us, d->div, 60000000UL / d->tempo);
    else
        t = true_tick(d, d->us0 + us);
    return t > d->to ? d->to : t;
}

/** @brief Sound off: sustain off on every channel, the notes still
 *  sounding off, the port closed. */
static void silence(DEV *d)
{
    UINT ch, n;
    if (d->timer) {
        timeKillEvent(d->timer);
        d->timer = 0;
    }
    if (!d->mo)
        return;
    for (ch = 0; ch < 16; ch++)
        midiOutShortMsg(d->mo, 0x0040B0UL | ch);
    for (ch = 0; ch < 16; ch++)
        for (n = 0; n < 128; n++)
            if (d->notes[ch][n >> 3] & (1 << (n & 7)))
                midiOutShortMsg(d->mo, 0x80UL | ch | ((DWORD)n << 8));
    _fmemset(d->notes, 0, sizeof d->notes);
    midiOutClose(d->mo);
    d->mo = 0;
}

/** @brief Ends a play: the sound off, the position, the notification
 *  (how: MCI_NOTIFY_*, 0 none); mode as given. */
static void finish(DEV *d, UINT how, UINT mode)
{
    if (d->state == MCI_MODE_PLAY)
        d->pos = how == MCI_NOTIFY_SUCCESSFUL ? d->to : play_tick(d);
    silence(d);
    d->state = mode;
    if (d->notify) {
        HWND w = d->notify;
        d->notify = 0;
        if (how)
            mciDriverNotify(w, d->id, how);
    }
}

/** @brief Sends what is due and sets the timer for the next event. */
static void play_step(DEV *d)
{
    EVENT _huge *ev = events(d);
    DWORD now = elapsed_us(d);
    while (d->cur < d->nev && ev[d->cur].tick < d->to && play_us(d, ev[d->cur].tick) <= now) {
        DWORD m = ev[d->cur].msg;
        if ((m & 0xFF000000UL) == EV_SYSEX)
            out_sysex(d, (UINT)(m & 0xFFFF));
        else if ((m & 0xFF000000UL) != EV_TEMPO)
            out_short(d, m);
        d->cur++;
    }
    {
        DWORD next = d->cur < d->nev && ev[d->cur].tick < d->to ? ev[d->cur].tick : d->to;
        DWORD at = play_us(d, next);
        GlobalUnlock(d->hev);
        if (at <= now && next == d->to) {
            finish(d, MCI_NOTIFY_SUCCESSFUL, MCI_MODE_STOP);
            return;
        }
        at = at > now ? (at - now + 999) / 1000 : 1;
        d->timer = timeSetEvent((UINT)(at > 60000UL ? 60000UL : at), 1, ms_timecb,
                                (DWORD)(UINT)d->task, TIME_ONESHOT);
    }
}

/** @brief The device's task: plays while asked to.
 *  @param inst the device's slot + 1 */
void FAR PASCAL __loadds ms_task(DWORD inst)
{
    DEV *d = devs[(UINT)inst - 1];
    while (!d->quit) {
        mmTaskBlock(0);
        if (d->quit)
            break;
        if (d->state == MCI_MODE_PLAY) {
            d->timer = 0;
            play_step(d);
        }
    }
    d->taskdone = TRUE;
}

/** @brief Stops a play (how: its notification), leaving the mode. */
static void halt(DEV *d, UINT how, UINT mode)
{
    if (d->state == MCI_MODE_PLAY)
        finish(d, how, mode);
    else
        d->state = mode;
}

/* ---- the commands ---- */

static void notify_now(LPARAM p, DWORD fl, UINT id)
{
    if ((fl & MCI_NOTIFY) && p)
        mciDriverNotify((HWND)LOWORD(*(DWORD FAR *)p), id, MCI_NOTIFY_SUCCESSFUL);
}

static DEV *devof(DWORD id)
{
    DWORD v = mciGetDriverData((UINT)id);
    return v && v <= NDEV ? devs[(UINT)v - 1] : 0;
}

static DWORD c_open(DWORD id, DWORD fl, LPMCI_OPEN_PARMS p)
{
    DEV *d;
    UINT k;
    DWORD r;
    for (k = 0; k < NDEV && devs[k]; k++)
        ;
    if (k == NDEV)
        return MCIERR_OUT_OF_MEMORY;
    d = &devtab[k];
    _fmemset(d, 0, sizeof *d);
    d->id = (UINT)id;
    d->port = SEQ_MAPPER;
    d->slave = SEQ_FILE;
    d->master = SEQ_NONE;
    d->state = MCI_MODE_STOP;
    if (fl & MCI_OPEN_ELEMENT) {
        d->element = TRUE;
        r = load(d, p->lpstrElementName ? p->lpstrElementName : "");
        if (r) {
            unload(d);
            return r;
        }
        d->tfmt = d->smpte ? (d->fps == 24 ? MCI_FORMAT_SMPTE_24 : d->fps == 25 ?
                              MCI_FORMAT_SMPTE_25 : MCI_FORMAT_SMPTE_30) : SEQ_FORMAT_SONGPTR;
        devs[k] = d;
        if (mmTaskCreate((FARPROC)ms_task, &d->task, k + 1)) {
            devs[k] = 0;
            unload(d);
            return MCIERR_OUT_OF_MEMORY;
        }
        Yield();
    }
    devs[k] = d;
    mciSetDriverData((UINT)id, k + 1);
    return 0;
}

static DWORD c_close(DWORD id)
{
    DEV *d = devof(id);
    UINT k;
    if (!d)
        return 0;
    halt(d, MCI_NOTIFY_ABORTED, MCI_MODE_STOP);
    if (d->task) {
        d->quit = TRUE;
        mmTaskSignal(d->task);
        while (!d->taskdone && IsTask(d->task))
            Yield();
    }
    unload(d);
    for (k = 0; k < NDEV; k++)
        if (devs[k] == d)
            devs[k] = 0;
    mciSetDriverData((UINT)id, 0);
    return 0;
}

static DWORD c_caps(DWORD fl, LPMCI_GETDEVCAPS_PARMS p)
{
    if (!(fl & MCI_GETDEVCAPS_ITEM))
        return MCIERR_MISSING_PARAMETER;
    switch (p->dwItem) {
    case MCI_GETDEVCAPS_CAN_PLAY:
    case MCI_GETDEVCAPS_COMPOUND_DEVICE:
    case MCI_GETDEVCAPS_HAS_AUDIO:
    case MCI_GETDEVCAPS_USES_FILES:
        p->dwReturn = MCIRES(TRUE, S_TRUE);
        return MCI_RESOURCE_RETURNED;
    case MCI_GETDEVCAPS_CAN_RECORD:
    case MCI_GETDEVCAPS_CAN_SAVE:
    case MCI_GETDEVCAPS_CAN_EJECT:
    case MCI_GETDEVCAPS_HAS_VIDEO:
        p->dwReturn = MCIRES(FALSE, S_FALSE);
        return MCI_RESOURCE_RETURNED;
    case MCI_GETDEVCAPS_DEVICE_TYPE:
        p->dwReturn = MCIRES(MCI_DEVTYPE_SEQUENCER, MCI_DEVTYPE_SEQUENCER);
        return MCI_RESOURCE_RETURNED;
    }
    return MCIERR_UNSUPPORTED_FUNCTION;
}

static DWORD put_string(LPMCI_INFO_PARMS p, LPCSTR s)
{
    DWORD n = lstrlen(s);
    if (!p->lpstrReturn || p->dwRetSize <= n) {
        if (p->lpstrReturn && p->dwRetSize)
            lstrcpyn(p->lpstrReturn, s, (int)p->dwRetSize);
        return MCIERR_PARAM_OVERFLOW;
    }
    lstrcpy(p->lpstrReturn, s);
    return 0;                           /* dwRetSize left (3.1's) */
}

static DWORD c_info(DEV *d, DWORD fl, LPMCI_INFO_PARMS p)
{
    char s[64];
    /* the whole buffer cleared first (3.1's, observed) */
    if (p->lpstrReturn && p->dwRetSize)
        _fmemset(p->lpstrReturn, 0, (UINT)p->dwRetSize);
    if (fl & MCI_INFO_PRODUCT) {
        LoadString(ms_hinst, 1, s, sizeof s);
        return put_string(p, s);
    }
    if (!d || !d->element)
        return MCIERR_UNSUPPORTED_FUNCTION;
    if (fl & MCI_INFO_FILE)
        return put_string(p, d->path);
    return MCIERR_MISSING_PARAMETER;
}

static DWORD curpos(DEV *d)
{
    return d->state == MCI_MODE_PLAY ? play_tick(d) : d->pos;
}

static DWORD c_status(DEV *d, DWORD fl, LPMCI_STATUS_PARMS p)
{
    if (!(fl & MCI_STATUS_ITEM))
        return MCIERR_MISSING_PARAMETER;
    switch (p->dwItem) {
    case MCI_STATUS_LENGTH:
        p->dwReturn = to_fmt(d, d->lenticks);
        return fmt_return(d);
    case MCI_STATUS_POSITION:
        p->dwReturn = (fl & MCI_STATUS_START) ? to_fmt(d, 0) : to_fmt(d, curpos(d));
        return fmt_return(d);
    case MCI_STATUS_NUMBER_OF_TRACKS:
    case MCI_STATUS_CURRENT_TRACK:
        p->dwReturn = 1;
        return 0;
    case MCI_STATUS_MODE:
        p->dwReturn = MCIRES(d->state, d->state);
        return MCI_RESOURCE_RETURNED;
    case MCI_STATUS_MEDIA_PRESENT:
    case MCI_STATUS_READY:
        p->dwReturn = MCIRES(TRUE, S_TRUE);
        return MCI_RESOURCE_RETURNED;
    case MCI_STATUS_TIME_FORMAT:
        p->dwReturn = d->tfmt == SEQ_FORMAT_SONGPTR ? MCIRES(SEQ_FORMAT_SONGPTR, S_SONGPTR) :
                      MCIRES(d->tfmt, 533 + d->tfmt);
        return MCI_RESOURCE_RETURNED;
    case MCI_SEQ_STATUS_TEMPO:
        /* the file's last tempo, wherever the position is (3.1's, observed
           with tests/mmsystem/mci/mkmidi.py's files) */
        if (d->tempo)
            p->dwReturn = d->tempo;
        else if (d->smpte)
            p->dwReturn = d->fps;
        else
            p->dwReturn = 60000000UL / d->lastusq;
        return 0;
    case MCI_SEQ_STATUS_PORT:
        if (d->port == SEQ_MAPPER || d->port == SEQ_NONE) {
            p->dwReturn = MCIRES(d->port, d->port == SEQ_MAPPER ? S_MAPPER : S_NONE);
            return MCI_RESOURCE_RETURNED;
        }
        p->dwReturn = d->port;
        return 0;
    case MCI_SEQ_STATUS_SLAVE:
        p->dwReturn = MCIRES(d->slave, d->slave == SEQ_FILE ? S_FILE : S_NONE);
        return MCI_RESOURCE_RETURNED;
    case MCI_SEQ_STATUS_MASTER:
        p->dwReturn = MCIRES(d->master, S_NONE);
        return MCI_RESOURCE_RETURNED;
    case MCI_SEQ_STATUS_OFFSET:
        p->dwReturn = d->offset;
        return MCI_COLONIZED4_RETURN;
    case MCI_SEQ_STATUS_DIVTYPE: {
        UINT t = SEQ_DIV_PPQN;
        if (d->smpte)
            t = d->fps == 24 ? SEQ_DIV_PPQN + 1 : d->fps == 25 ? SEQ_DIV_PPQN + 2 : SEQ_DIV_PPQN + 4;
        p->dwReturn = MCIRES(t, t);
        return MCI_RESOURCE_RETURNED;
    }
    }
    return MCIERR_UNSUPPORTED_FUNCTION;
}

static DWORD c_set(DEV *d, DWORD fl, SEQSET FAR *p)
{
    if (fl & (MCI_SET_AUDIO | MCI_SET_DOOR_OPEN | MCI_SET_DOOR_CLOSED | MCI_SET_VIDEO |
              MCI_SET_ON | MCI_SET_OFF))
        return MCIERR_UNSUPPORTED_FUNCTION;
    if (fl & MCI_SET_TIME_FORMAT) {
        DWORD f = p->dwTimeFormat;
        if (f == SEQ_FORMAT_SONGPTR) {
            if (d->smpte)
                return MCIERR_SEQ_DIV_INCOMPATIBLE;
        } else if (f != MCI_FORMAT_MILLISECONDS && !is_smpte(f))
            return MCIERR_BAD_TIME_FORMAT;
        d->tfmt = f;
    }
    if (fl & MCI_SEQ_SET_TEMPO) {
        if (!p->dwTempo)
            return MCIERR_OUTOFRANGE;
        d->tempo = p->dwTempo;
    }
    if (fl & MCI_SEQ_SET_PORT) {
        UINT v = (UINT)p->dwPort;
        if (v != SEQ_MAPPER && v != SEQ_NONE && v >= midiOutGetNumDevs())
            return MCIERR_SEQ_PORT_NONEXISTENT;
        d->port = v;
    }
    if (fl & MCI_SEQ_SET_SLAVE) {
        if (p->dwSlave != SEQ_FILE && p->dwSlave != SEQ_NONE)
            return MCIERR_UNSUPPORTED_FUNCTION;
        d->slave = (UINT)p->dwSlave;
    }
    if (fl & MCI_SEQ_SET_MASTER) {
        if (p->dwMaster != SEQ_NONE)
            return MCIERR_UNSUPPORTED_FUNCTION;
        d->master = SEQ_NONE;
    }
    if (fl & MCI_SEQ_SET_OFFSET) {
        /* hh:mm:ss:ff packed; 3.1 takes 0 and refuses 100 (100 hours):
           UNVERIFIED where its limits are */
        DWORD v = p->dwOffset;
        if ((v & 0xFF) > 23 || ((v >> 8) & 0xFF) > 59 || ((v >> 16) & 0xFF) > 59 ||
            (v >> 24) > 29)
            return MCIERR_OUTOFRANGE;
        d->offset = v;
    }
    return 0;
}

static DWORD c_seek(DEV *d, DWORD fl, LPMCI_SEEK_PARMS p)
{
    DWORD to;
    if (fl & MCI_SEEK_TO_START)
        to = 0;
    else if (fl & MCI_SEEK_TO_END)
        to = d->lenticks;
    else if (fl & MCI_TO) {
        to = from_fmt(d, p->dwTo);
        if (to > d->lenticks)
            return MCIERR_OUTOFRANGE;
    } else
        return MCIERR_MISSING_PARAMETER;
    halt(d, MCI_NOTIFY_ABORTED, MCI_MODE_STOP);
    d->pos = to;
    return 0;
}

/* the channel messages before tick t other than notes: programs,
   controllers, pressure, pitch bend */
static void chase(DEV *d, DWORD t)
{
    EVENT _huge *ev = events(d);
    DWORD i;
    for (i = 0; i < d->nev && ev[i].tick < t; i++) {
        DWORD m = ev[i].msg;
        BYTE st = (BYTE)m;
        if (m & 0xFF000000UL)
            continue;
        if (st >= 0xA0 && st < 0xF0)
            out_short(d, m);
    }
    d->cur = i;
    GlobalUnlock(d->hev);
}

static DWORD c_play(DEV *d, DWORD fl, LPMCI_PLAY_PARMS p)
{
    DWORD from = d->pos, to = d->lenticks;
    UINT r;
    halt(d, MCI_NOTIFY_ABORTED, MCI_MODE_STOP);
    /* the port first: its error comes before the range's (3.1's) */
    if (d->port != SEQ_NONE) {
        r = midiOutOpen(&d->mo, d->port, 0, 0, 0);
        if (r) {
            d->mo = 0;
            return r;
        }
    }
    if (fl & MCI_FROM) {
        from = from_fmt(d, p->dwFrom);
        if (from > d->lenticks)
            goto range;
    }
    if (fl & MCI_TO) {
        /* the play ends at the first tick at or after "to" (3.1: a play
           to 150 ms at 5208 us a tick stops at 151) */
        to = from_fmt(d, p->dwTo);
        if (to != 0xFFFFFFFFUL && d->tfmt == MCI_FORMAT_MILLISECONDS) {
            while (to && to_fmt(d, to - 1) >= p->dwTo)
                to--;
            if (to < d->lenticks && to_fmt(d, to) < p->dwTo)
                to++;
        }
        if (to > d->lenticks)
            goto range;
    }
    if (from > to)
        goto range;
    d->pos = d->from = from;
    d->to = to;
    d->notify = (fl & MCI_NOTIFY) && p ? (HWND)LOWORD(p->dwCallback) : 0;
    chase(d, from);
    d->us0 = true_us(d, from);
    d->t0 = timeGetTime();
    d->state = MCI_MODE_PLAY;
    play_step(d);
    if (fl & MCI_WAIT)
        while (d->state == MCI_MODE_PLAY) {
            if (mciDriverYield(d->id)) {
                finish(d, MCI_NOTIFY_ABORTED, MCI_MODE_STOP);
                break;
            }
            mmTaskYield();
            Yield();
        }
    return 0;
range:
    silence(d);
    return MCIERR_OUTOFRANGE;
}

static DWORD command(DWORD id, UINT msg, DWORD fl, LPARAM p2)
{
    DEV *d = devof(id);
    DWORD r;
    if (msg == MCI_OPEN_DRIVER)
        r = c_open(id, fl, (LPMCI_OPEN_PARMS)p2);
    else if (msg == MCI_CLOSE_DRIVER)
        r = c_close(id);
    else if (msg == MCI_GETDEVCAPS)
        r = c_caps(fl, (LPMCI_GETDEVCAPS_PARMS)p2);
    else if (msg == MCI_INFO)
        r = c_info(d, fl, (LPMCI_INFO_PARMS)p2);
    else if (!d || !d->element)
        return MCIERR_UNSUPPORTED_FUNCTION;
    else switch (msg) {
    case MCI_STATUS: r = c_status(d, fl, (LPMCI_STATUS_PARMS)p2); break;
    case MCI_SET: r = c_set(d, fl, (SEQSET FAR *)p2); break;
    case MCI_SEEK: r = c_seek(d, fl, (LPMCI_SEEK_PARMS)p2); break;
    case MCI_PLAY: return c_play(d, fl, (LPMCI_PLAY_PARMS)p2);
    case MCI_STOP:
        /* a play stopped is notified as aborted (as MCIWAVE's) */
        halt(d, MCI_NOTIFY_ABORTED, MCI_MODE_STOP);
        r = 0;
        break;
    case MCI_PAUSE: halt(d, MCI_NOTIFY_ABORTED, MCI_MODE_PAUSE); r = 0; break;
    default: return MCIERR_UNSUPPORTED_FUNCTION;
    }
    if (!(r & 0xFFFF))
        notify_now(p2, fl, (UINT)id);
    return r;
}

/** @brief The driver's entry point (installable driver, MCI driver). */
LRESULT FAR PASCAL __loadds DriverProc(DWORD id, HANDLE h, UINT msg, LPARAM p1, LPARAM p2)
{
    switch (msg) {
    case DRV_LOAD:
    case DRV_FREE:
    case DRV_ENABLE:
    case DRV_DISABLE:
    case DRV_CLOSE:
        return 1;
    case DRV_OPEN: {
        OPENDRV FAR *o = (OPENDRV FAR *)p2;
        if (!o)
            return 1;
        o->wType = MCI_DEVTYPE_SEQUENCER;
        return o->wDeviceID;
    }
    case DRV_QUERYCONFIGURE:
        return 0;
    case DRV_INSTALL:
    case DRV_REMOVE:
        return DRVCNF_OK;
    }
    if (msg >= 0x800 && msg < 0xC00 && id)
        return command(id, msg, (DWORD)p1, p2);
    return DefDriverProc(id, (HDRVR)h, msg, p1, p2);
}
