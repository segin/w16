/**
 * @file mciwave.c
 * @brief w16's MCIWAVE.DRV: the MCI driver for waveform audio.
 *
 * DriverProc takes MMSYSTEM's MCI commands for the waveaudio device type;
 * an element (a .WAV file, or "new") is held in memory, its samples in one
 * global block, and played and recorded through the low-level wave
 * functions. Each device with an element has a task of its own
 * (mmTaskCreate), which the wave devices call back (CALLBACK_TASK): it
 * queues the next buffer as one comes back and ends a play or a recording
 * when the last one has, whether the caller waits or not. Commands come in
 * on the caller's task; Windows' multitasking is cooperative, so the two
 * share the device's state without locks.
 *
 * Observed on Windows 3.1's MCIWAVE.DRV (tests/mmsystem/mci/wave1.txt,
 * wave2.txt; README.md here), and done the same way:
 * - its own command table, "mciwave", loaded at DRV_LOAD and handed over
 *   in DRV_OPEN with the device type 522; the driver ID it answers is the
 *   MCI device ID;
 * - without an element every command but capability, info product and
 *   close is MCIERR_UNSUPPORTED_FUNCTION; so are set audio, door, video;
 * - capability: can play, record, save, compound device, uses files, has
 *   audio true; can eject, has video false; inputs and outputs the wave
 *   devices' counts; info product "Sound", file the full upper-case path
 *   (MCIERR_NONAPPLICABLE_FUNCTION for "new" before it is saved);
 * - a new element is 11025 Hz, 8 bits, mono PCM; its format can be set
 *   while it is empty and only to one the wave devices take
 *   (MCIERR_OUTOFRANGE: no change), else MCIERR_NONAPPLICABLE_FUNCTION;
 * - positions past the end, from after to, and buffer seconds outside
 *   2 to 9 are MCIERR_OUTOFRANGE; a missing file is MCIERR_FILE_NOT_FOUND,
 *   one that is no RIFF WAVE MCIERR_INVALID_FILE;
 * - one buffer a second (bytes per second), as many as the buffer seconds
 *   ([mci] line's number, default 4; open's "buffer");
 * - a play or recording cut short (another play, stop, close) is notified
 *   MCI_NOTIFY_ABORTED (seek: the same, UNVERIFIED); one that ends
 *   MCI_NOTIFY_SUCCESSFUL;
 * - record "insert" is MCIERR_FILE_READ (as 3.1's on a new element; other
 *   cases UNVERIFIED), a recording overwrites; status level while
 *   recording is MCIERR_WAVE_INPUTSINUSE; a recording stopped keeps only
 *   the buffers that came back full (3.1: none of a 300 ms recording);
 * - cue input pauses for recording (status mode "paused"), cue output
 *   then is MCIERR_NONAPPLICABLE_FUNCTION.
 */
#include "mciwave.h"

HINSTANCE mw_hinst;
static UINT table = (UINT)-1;           /* our command table */
static UINT defbuf = 4;                 /* the [mci] line's buffer seconds */

#define NDEV 8
static DEV devtab[NDEV];               /* the open devices */
static DEV *devs[NDEV];                 /* those in use */

/* ---- small helpers ---- */

/** @brief a * b / c without overflow (32-bit values, 64-bit product).
 *  @param a, b the factors @param c the divisor (not 0)
 *  @return the quotient, truncated */
static DWORD muldiv(DWORD a, DWORD b, DWORD c)
{
    DWORD hi = 0, lo = 0, q = 0, r = 0;
    int i;
    /* the 64-bit product, by shifts and adds */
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
    /* divided by c, a bit at a time */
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

/** @brief A position in the device's time format from bytes. */
static DWORD to_fmt(DEV *d, DWORD b)
{
    if (d->tfmt == MCI_FORMAT_BYTES)
        return b;
    if (d->tfmt == MCI_FORMAT_SAMPLES)
        return d->fmt.wf.nBlockAlign ? b / d->fmt.wf.nBlockAlign : b;
    /* rounded to the nearest (3.1: 3307 bytes at 11025 a second are 300 ms) */
    return d->fmt.wf.nAvgBytesPerSec ?
           muldiv(b, 2000, d->fmt.wf.nAvgBytesPerSec) / 2 + muldiv(b, 2000, d->fmt.wf.nAvgBytesPerSec) % 2 : 0;
}

/** @brief Bytes from a position in the device's time format (whole
 *  samples). */
static DWORD from_fmt(DEV *d, DWORD v)
{
    DWORD b;
    WORD al = d->fmt.wf.nBlockAlign ? d->fmt.wf.nBlockAlign : 1;
    if (d->tfmt == MCI_FORMAT_BYTES)
        b = v;
    else if (d->tfmt == MCI_FORMAT_SAMPLES)
        return v * al;
    else
        b = muldiv(v, d->fmt.wf.nAvgBytesPerSec, 1000);
    return b - b % al;
}

static void notify(HWND w, UINT id, UINT how)
{
    if (w)
        mciDriverNotify(w, id, how);
}

/** @brief The callback window of a command's parameter block. */
static HWND cbwnd(LPARAM p)
{
    return p ? (HWND)LOWORD(*(DWORD FAR *)p) : 0;
}

static DEV *devof(DWORD id)
{
    DWORD v = mciGetDriverData((UINT)id);
    return v && v <= NDEV ? devs[(UINT)v - 1] : 0;
}

/* ---- the samples ---- */

/** @brief Room for n bytes of samples (the block grows, never shrinks).
 *  @return FALSE when there is no memory */
static BOOL room(DEV *d, DWORD n)
{
    HGLOBAL h;
    if (!n)
        n = 1;
    if (!d->hdata) {
        d->hdata = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, n);
        return d->hdata != 0;
    }
    if (GlobalSize(d->hdata) >= n)
        return TRUE;
    h = GlobalReAlloc(d->hdata, n + 0x4000, GMEM_MOVEABLE);
    if (!h)
        return FALSE;
    d->hdata = h;
    return TRUE;
}

static char _huge *samples(DEV *d)
{
    return (char _huge *)GlobalLock(d->hdata);
}

static void unsamples(DEV *d)
{
    GlobalUnlock(d->hdata);
}

/* ---- the wave devices' buffers ---- */

static BOOL bufs_alloc(DEV *d)
{
    UINT i;
    WORD al = d->fmt.wf.nBlockAlign ? d->fmt.wf.nBlockAlign : 1;
    d->bufsize = d->fmt.wf.nAvgBytesPerSec;
    d->bufsize -= d->bufsize % al;
    if (!d->bufsize)
        d->bufsize = al;
    d->hhdr = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE | GMEM_ZEROINIT, sizeof(WAVEHDR) * d->nbuf);
    if (!d->hhdr)
        return FALSE;
    d->hdr = (LPWAVEHDR)GlobalLock(d->hhdr);
    for (i = 0; i < d->nbuf; i++) {
        d->hbuf[i] = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, d->bufsize);
        if (!d->hbuf[i])
            return FALSE;
        d->hdr[i].lpData = (LPSTR)GlobalLock(d->hbuf[i]);
        d->hdr[i].dwBufferLength = d->bufsize;
    }
    return TRUE;
}

static void bufs_free(DEV *d)
{
    UINT i;
    for (i = 0; i < MAXBUF; i++)
        if (d->hbuf[i]) {
            GlobalUnlock(d->hbuf[i]);
            GlobalFree(d->hbuf[i]);
            d->hbuf[i] = 0;
        }
    if (d->hhdr) {
        GlobalUnlock(d->hhdr);
        GlobalFree(d->hhdr);
        d->hhdr = 0;
        d->hdr = 0;
    }
}

/* the next play buffer from d->cur, written to the device; FALSE when
   there is nothing left to play */
static BOOL play_next(DEV *d, UINT i)
{
    DWORD n = d->end - d->cur;
    char _huge *s;
    if (d->cur >= d->end)
        return FALSE;
    if (n > d->bufsize)
        n = d->bufsize;
    s = samples(d);
    hmemcpy(d->hdr[i].lpData, s + d->cur, n);
    unsamples(d);
    d->hdr[i].dwBufferLength = n;
    d->hdr[i].dwFlags &= WHDR_PREPARED;
    d->cur += n;
    d->queued++;
    waveOutWrite(d->wo, &d->hdr[i], sizeof(WAVEHDR));
    return TRUE;
}

/* a record buffer for what is left to record (all of it without an end) */
static BOOL rec_next(DEV *d, UINT i, DWORD queuedto)
{
    DWORD n = d->bufsize;
    if (d->end != 0xFFFFFFFFUL) {
        if (queuedto >= d->end)
            return FALSE;
        if (d->end - queuedto < n)
            n = d->end - queuedto;
    }
    d->hdr[i].dwBufferLength = n;
    d->hdr[i].dwBytesRecorded = 0;
    d->hdr[i].dwFlags &= WHDR_PREPARED;
    d->queued++;
    waveInAddBuffer(d->wi, &d->hdr[i], sizeof(WAVEHDR));
    return TRUE;
}

/* recorded bytes into the samples at d->cur (overwriting, growing) */
static void rec_store(DEV *d, LPWAVEHDR h)
{
    DWORD n = h->dwBytesRecorded;
    char _huge *s;
    if (!n || !room(d, d->cur + n))
        return;
    s = samples(d);
    hmemcpy(s + d->cur, h->lpData, n);
    unsamples(d);
    d->cur += n;
    if (d->cur > d->len)
        d->len = d->cur;
    d->pos = d->cur;
}

/** @brief Ends a play or recording: the device reset and closed, the
 *  position where it got to, the notification (how: MCI_NOTIFY_*, 0 none). */
static void finish(DEV *d, UINT how)
{
    UINT i;
    MMTIME t;
    if (d->wo) {
        t.wType = TIME_BYTES;
        t.u.cb = 0;
        if (d->state == ST_PLAYING || d->state == ST_PAUSED) {
            waveOutGetPosition(d->wo, &t, sizeof t);
            d->pos = d->start + t.u.cb;
            if (how == MCI_NOTIFY_SUCCESSFUL || d->pos > d->end)
                d->pos = d->end;
        }
        waveOutReset(d->wo);
        for (i = 0; i < d->nbuf; i++)
            if (d->hdr[i].dwFlags & WHDR_PREPARED)
                waveOutUnprepareHeader(d->wo, &d->hdr[i], sizeof(WAVEHDR));
        waveOutClose(d->wo);
        d->wo = 0;
    }
    if (d->wi) {
        waveInReset(d->wi);
        /* buffers that came back full are kept; partly filled ones not */
        for (i = 0; i < d->nbuf; i++) {
            if (d->hdr[i].dwFlags & WHDR_PREPARED)
                waveInUnprepareHeader(d->wi, &d->hdr[i], sizeof(WAVEHDR));
        }
        waveInClose(d->wi);
        d->wi = 0;
    }
    bufs_free(d);
    d->queued = 0;
    d->state = ST_STOPPED;
    d->cuedin = FALSE;
    if (d->notify) {
        HWND w = d->notify;
        d->notify = 0;
        if (how)
            notify(w, d->id, how);
    }
}

/* ---- the device's task ---- */

/** @brief The device's task: wave buffers that come back are refilled
 *  (play) or stored (record) until the end, which ends the play or the
 *  recording.
 *  @param inst the device's slot + 1 */
void FAR PASCAL __loadds mw_task(DWORD inst)
{
    DEV *d = devs[(UINT)inst - 1];
    UINT i;
    while (!d->quit) {
        mmTaskBlock(0);
        if (d->quit)
            break;
        if (d->state == ST_PLAYING && d->wo) {
            for (i = 0; i < d->nbuf; i++)
                if ((d->hdr[i].dwFlags & WHDR_DONE) && d->hdr[i].dwUser) {
                    d->hdr[i].dwUser = 0;
                    d->hdr[i].dwFlags &= ~WHDR_DONE;
                    d->queued--;
                    if (play_next(d, i))
                        d->hdr[i].dwUser = 1;
                }
            if (!d->queued)
                finish(d, MCI_NOTIFY_SUCCESSFUL);
        } else if (d->state == ST_RECORDING && d->wi) {
            DWORD to = d->cur;
            for (i = 0; i < d->nbuf; i++)
                if ((d->hdr[i].dwFlags & WHDR_DONE) && d->hdr[i].dwUser) {
                    d->hdr[i].dwUser = 0;
                    d->hdr[i].dwFlags &= ~WHDR_DONE;
                    d->queued--;
                    rec_store(d, &d->hdr[i]);
                }
            /* what the buffers still out will bring */
            to = d->cur;
            for (i = 0; i < d->nbuf; i++)
                if (d->hdr[i].dwUser)
                    to += d->hdr[i].dwBufferLength;
            for (i = 0; i < d->nbuf; i++)
                if (!d->hdr[i].dwUser && rec_next(d, i, to)) {
                    d->hdr[i].dwUser = 1;
                    to += d->hdr[i].dwBufferLength;
                }
            if (!d->queued)
                finish(d, MCI_NOTIFY_SUCCESSFUL);
        }
    }
    d->taskdone = TRUE;
}

/** @brief Stops what the device is doing.
 *  @param how the pending notification's code */
static void halt_as(DEV *d, UINT how)
{
    if (d->state != ST_STOPPED || d->wo || d->wi)
        finish(d, how);
    d->cuedin = FALSE;
}

#define halt(d) halt_as(d, MCI_NOTIFY_ABORTED)

/* ---- the element ---- */

static void defformat(DEV *d)
{
    d->fmt.wf.wFormatTag = WAVE_FORMAT_PCM;
    d->fmt.wf.nChannels = 1;
    d->fmt.wf.nSamplesPerSec = 11025;
    d->fmt.wf.nAvgBytesPerSec = 11025;
    d->fmt.wf.nBlockAlign = 1;
    d->fmt.wBitsPerSample = 8;
}

/** @brief Reads a RIFF WAVE file's format and samples.
 *  @return 0 or an MCIERR_ value */
static DWORD load(DEV *d, LPCSTR name)
{
    OFSTRUCT of;
    HMMIO h;
    MMCKINFO riff, ck;
    char fmt[64];
    LONG n;
    if (OpenFile(name, &of, OF_EXIST) == HFILE_ERROR)
        return MCIERR_FILE_NOT_FOUND;
    lstrcpyn(d->path, of.szPathName, sizeof d->path);
    AnsiUpper(d->path);
    h = mmioOpen(d->path, NULL, MMIO_READ | MMIO_DENYWRITE);
    if (!h)
        h = mmioOpen(d->path, NULL, MMIO_READ);
    if (!h)
        return MCIERR_FILE_NOT_FOUND;
    riff.fccType = mmioFOURCC('W', 'A', 'V', 'E');
    if (mmioDescend(h, &riff, NULL, MMIO_FINDRIFF))
        goto bad;
    ck.ckid = mmioFOURCC('f', 'm', 't', ' ');
    if (mmioDescend(h, &ck, &riff, MMIO_FINDCHUNK) || ck.cksize < sizeof(WAVEFORMAT))
        goto bad;
    n = ck.cksize < sizeof fmt ? ck.cksize : sizeof fmt;
    if (mmioRead(h, fmt, n) != n)
        goto bad;
    _fmemset(&d->fmt, 0, sizeof d->fmt);
    _fmemcpy(&d->fmt, fmt, n < (LONG)sizeof d->fmt ? (UINT)n : sizeof d->fmt);
    if (!d->fmt.wf.nBlockAlign || !d->fmt.wf.nAvgBytesPerSec)
        goto bad;
    mmioAscend(h, &ck, 0);
    ck.ckid = mmioFOURCC('d', 'a', 't', 'a');
    if (mmioDescend(h, &ck, &riff, MMIO_FINDCHUNK))
        goto bad;
    d->len = ck.cksize - ck.cksize % d->fmt.wf.nBlockAlign;
    if (!room(d, d->len)) {
        mmioClose(h, 0);
        return MCIERR_OUT_OF_MEMORY;
    }
    if (d->len) {
        n = mmioRead(h, (HPSTR)samples(d), d->len);
        unsamples(d);
        if (n < 0)
            n = 0;
        if ((DWORD)n < d->len)
            d->len = (DWORD)n - (DWORD)n % d->fmt.wf.nBlockAlign;
    }
    mmioClose(h, 0);
    return 0;
bad:
    mmioClose(h, 0);
    return MCIERR_INVALID_FILE;
}

/** @brief Writes the element as a RIFF WAVE file.
 *  @return 0 or an MCIERR_ value */
static DWORD save(DEV *d, LPCSTR name)
{
    OFSTRUCT of;
    HMMIO h;
    MMCKINFO riff, ck;
    char path[144];
    if (OpenFile(name, &of, OF_PARSE) == HFILE_ERROR)
        return MCIERR_FILE_NOT_SAVED;
    lstrcpyn(path, of.szPathName, sizeof path);
    AnsiUpper(path);
    h = mmioOpen(path, NULL, MMIO_CREATE | MMIO_WRITE | MMIO_EXCLUSIVE);
    if (!h)
        return MCIERR_FILE_NOT_SAVED;
    riff.fccType = mmioFOURCC('W', 'A', 'V', 'E');
    riff.cksize = 0;
    mmioCreateChunk(h, &riff, MMIO_CREATERIFF);
    ck.ckid = mmioFOURCC('f', 'm', 't', ' ');
    ck.cksize = sizeof(PCMWAVEFORMAT);
    mmioCreateChunk(h, &ck, 0);
    mmioWrite(h, (HPSTR)&d->fmt, sizeof(PCMWAVEFORMAT));
    mmioAscend(h, &ck, 0);
    ck.ckid = mmioFOURCC('d', 'a', 't', 'a');
    ck.cksize = d->len;
    mmioCreateChunk(h, &ck, 0);
    if (d->len) {
        LONG n = mmioWrite(h, (HPSTR)samples(d), d->len);
        unsamples(d);
        if (n != (LONG)d->len) {
            mmioClose(h, 0);
            return MCIERR_FILE_NOT_SAVED;
        }
    }
    mmioAscend(h, &ck, 0);
    mmioAscend(h, &riff, 0);
    mmioClose(h, 0);
    lstrcpy(d->path, path);
    d->isnew = FALSE;
    return 0;
}

/* ---- the commands ---- */

/* the [mci] line's options: a number, the buffer seconds */
static UINT bufsecs(LPCSTR p)
{
    UINT n = 0;
    while (p && *p == ' ')
        p++;
    while (p && *p >= '0' && *p <= '9')
        n = n * 10 + (*p++ - '0');
    return n >= 2 && n <= MAXBUF ? n : 4;
}

static DWORD c_open(DWORD id, DWORD fl, LPMCI_WAVE_OPEN_PARMS p)
{
    DEV *d;
    UINT k;
    DWORD r;
    for (k = 0; k < NDEV && devs[k]; k++)
        ;
    if (k == NDEV)
        return MCIERR_OUT_OF_MEMORY;
    if ((fl & MCI_WAVE_OPEN_BUFFER) && (p->dwBufferSeconds < 2 || p->dwBufferSeconds > MAXBUF))
        return MCIERR_OUTOFRANGE;
    d = &devtab[k];
    _fmemset(d, 0, sizeof *d);
    d->id = (UINT)id;
    d->in = d->out = (UINT)WAVE_MAPPER;
    d->nbuf = (fl & MCI_WAVE_OPEN_BUFFER) ? (UINT)p->dwBufferSeconds : defbuf;
    d->tfmt = MCI_FORMAT_MILLISECONDS;
    d->state = ST_STOPPED;
    defformat(d);
    if (fl & MCI_OPEN_ELEMENT) {
        d->element = TRUE;
        if (!p->lpstrElementName || !*p->lpstrElementName) {
            d->isnew = TRUE;
        } else if ((r = load(d, p->lpstrElementName)) != 0) {
            if (d->hdata)
                GlobalFree(d->hdata);
            return r;
        }
        if (!room(d, d->len))
            return MCIERR_OUT_OF_MEMORY;
        devs[k] = d;
        if (mmTaskCreate((FARPROC)mw_task, &d->task, k + 1)) {
            devs[k] = 0;
            GlobalFree(d->hdata);
            return MCIERR_OUT_OF_MEMORY;
        }
        Yield();                        /* the task starts */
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
    halt(d);
    if (d->task) {
        d->quit = TRUE;
        mmTaskSignal(d->task);
        while (!d->taskdone && IsTask(d->task))
            Yield();
    }
    if (d->hdata)
        GlobalFree(d->hdata);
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
    case MCI_GETDEVCAPS_CAN_RECORD:
    case MCI_GETDEVCAPS_CAN_SAVE:
    case MCI_GETDEVCAPS_COMPOUND_DEVICE:
    case MCI_GETDEVCAPS_HAS_AUDIO:
    case MCI_GETDEVCAPS_USES_FILES:
        p->dwReturn = MCIRES(TRUE, S_TRUE);
        return MCI_RESOURCE_RETURNED;
    case MCI_GETDEVCAPS_CAN_EJECT:
    case MCI_GETDEVCAPS_HAS_VIDEO:
        p->dwReturn = MCIRES(FALSE, S_FALSE);
        return MCI_RESOURCE_RETURNED;
    case MCI_GETDEVCAPS_DEVICE_TYPE:
        p->dwReturn = MCIRES(MCI_DEVTYPE_WAVEFORM_AUDIO, MCI_DEVTYPE_WAVEFORM_AUDIO);
        return MCI_RESOURCE_RETURNED;
    case MCI_WAVE_GETDEVCAPS_INPUTS:
        p->dwReturn = waveInGetNumDevs();
        return 0;
    case MCI_WAVE_GETDEVCAPS_OUTPUTS:
        p->dwReturn = waveOutGetNumDevs();
        return 0;
    }
    return MCIERR_UNSUPPORTED_FUNCTION;
}

static DWORD put_string(LPMCI_INFO_PARMS p, LPCSTR s)
{
    DWORD n = lstrlen(s);
    /* the whole buffer cleared first (3.1's, observed) */
    if (p->lpstrReturn && p->dwRetSize)
        _fmemset(p->lpstrReturn, 0, (UINT)p->dwRetSize);
    if (!p->lpstrReturn || p->dwRetSize <= n) {
        if (p->lpstrReturn && p->dwRetSize)
            lstrcpyn(p->lpstrReturn, s, (int)p->dwRetSize);
        return MCIERR_PARAM_OVERFLOW;
    }
    lstrcpy(p->lpstrReturn, s);
    p->dwRetSize = n;
    return 0;
}

static DWORD c_info(DEV *d, DWORD fl, LPMCI_INFO_PARMS p)
{
    char s[64];
    if (p->lpstrReturn && p->dwRetSize)
        _fmemset(p->lpstrReturn, 0, (UINT)p->dwRetSize);
    if (fl & MCI_INFO_PRODUCT) {
        LoadString(mw_hinst, 0, s, sizeof s);
        return put_string(p, s);
    }
    if (!d || !d->element)
        return MCIERR_UNSUPPORTED_FUNCTION;
    if (fl & MCI_INFO_FILE)
        return d->isnew ? MCIERR_NONAPPLICABLE_FUNCTION : put_string(p, d->path);
    if (fl & MCI_WAVE_INPUT) {
        WAVEINCAPS c;
        if (waveInGetDevCaps(d->in, &c, sizeof c))
            return MCIERR_NONAPPLICABLE_FUNCTION;
        return put_string(p, c.szPname);
    }
    if (fl & MCI_WAVE_OUTPUT) {
        WAVEOUTCAPS c;
        if (waveOutGetDevCaps(d->out, &c, sizeof c))
            return MCIERR_NONAPPLICABLE_FUNCTION;
        return put_string(p, c.szPname);
    }
    return MCIERR_MISSING_PARAMETER;
}

/** @brief The current position in bytes (from the device while playing). */
static DWORD curpos(DEV *d)
{
    if (d->wo && (d->state == ST_PLAYING || d->state == ST_PAUSED)) {
        MMTIME t;
        t.wType = TIME_BYTES;
        t.u.cb = 0;
        waveOutGetPosition(d->wo, &t, sizeof t);
        return d->start + t.u.cb > d->end ? d->end : d->start + t.u.cb;
    }
    if (d->wi && d->state == ST_RECORDING)
        return d->cur;
    return d->pos;
}

static DWORD c_status(DEV *d, DWORD fl, LPMCI_STATUS_PARMS p)
{
    if (!(fl & MCI_STATUS_ITEM))
        return MCIERR_MISSING_PARAMETER;
    switch (p->dwItem) {
    case MCI_STATUS_LENGTH:
        p->dwReturn = to_fmt(d, d->len);
        return 0;
    case MCI_STATUS_POSITION:
        p->dwReturn = (fl & MCI_STATUS_START) ? 0 : to_fmt(d, curpos(d));
        return 0;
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
        p->dwReturn = MCIRES(d->tfmt, S_FMT_MS + d->tfmt);
        return MCI_RESOURCE_RETURNED;
    case MCI_WAVE_STATUS_FORMATTAG:
        if (d->fmt.wf.wFormatTag == WAVE_FORMAT_PCM) {
            p->dwReturn = MCIRES(WAVE_FORMAT_PCM, S_PCM);
            return MCI_RESOURCE_RETURNED;
        }
        p->dwReturn = d->fmt.wf.wFormatTag;
        return 0;
    case MCI_WAVE_STATUS_CHANNELS:
        p->dwReturn = d->fmt.wf.nChannels;
        return 0;
    case MCI_WAVE_STATUS_SAMPLESPERSEC:
        p->dwReturn = d->fmt.wf.nSamplesPerSec;
        return 0;
    case MCI_WAVE_STATUS_AVGBYTESPERSEC:
        p->dwReturn = d->fmt.wf.nAvgBytesPerSec;
        return 0;
    case MCI_WAVE_STATUS_BLOCKALIGN:
        p->dwReturn = d->fmt.wf.nBlockAlign;
        return 0;
    case MCI_WAVE_STATUS_BITSPERSAMPLE:
        p->dwReturn = d->fmt.wBitsPerSample;
        return 0;
    case MCI_WAVE_STATUS_LEVEL:
        /* UNVERIFIED: the level outside a recording (0 here) */
        if (d->state == ST_RECORDING)
            return MCIERR_WAVE_INPUTSINUSE;
        p->dwReturn = 0;
        return 0;
    case MCI_WAVE_INPUT:
    case MCI_WAVE_OUTPUT: {
        UINT v = p->dwItem == MCI_WAVE_INPUT ? d->in : d->out;
        if (v == (UINT)WAVE_MAPPER) {
            p->dwReturn = MCIRES(0xFFFF, S_MAPPER);
            return MCI_RESOURCE_RETURNED;
        }
        p->dwReturn = v;
        return 0;
    }
    }
    return MCIERR_UNSUPPORTED_FUNCTION;
}

/* a format the wave devices take (play or record) */
static BOOL format_ok(DEV *d, PCMWAVEFORMAT *f)
{
    (void)d;
    return !waveOutOpen(NULL, (UINT)WAVE_MAPPER, (LPWAVEFORMAT)f, 0, 0, WAVE_FORMAT_QUERY) ||
           !waveInOpen(NULL, (UINT)WAVE_MAPPER, (LPWAVEFORMAT)f, 0, 0, WAVE_FORMAT_QUERY);
}

static DWORD c_set(DEV *d, DWORD fl, LPMCI_WAVE_SET_PARMS p)
{
    if (fl & (MCI_SET_AUDIO | MCI_SET_DOOR_OPEN | MCI_SET_DOOR_CLOSED | MCI_SET_VIDEO |
              MCI_SET_ON | MCI_SET_OFF))
        return MCIERR_UNSUPPORTED_FUNCTION;
    if (fl & MCI_SET_TIME_FORMAT) {
        if (p->dwTimeFormat != MCI_FORMAT_MILLISECONDS && p->dwTimeFormat != MCI_FORMAT_BYTES &&
            p->dwTimeFormat != MCI_FORMAT_SAMPLES)
            return MCIERR_BAD_TIME_FORMAT;
        d->tfmt = p->dwTimeFormat;
    }
    if (fl & MCI_WAVE_INPUT) {
        if (p->wInput >= waveInGetNumDevs())
            return MCIERR_OUTOFRANGE;
        d->in = p->wInput;
    }
    if (fl & MCI_WAVE_OUTPUT) {
        if (p->wOutput >= waveOutGetNumDevs())
            return MCIERR_OUTOFRANGE;
        d->out = p->wOutput;
    }
    if (fl & MCI_WAVE_SET_ANYINPUT)
        d->in = (UINT)WAVE_MAPPER;
    if (fl & MCI_WAVE_SET_ANYOUTPUT)
        d->out = (UINT)WAVE_MAPPER;
    if (fl & (MCI_WAVE_SET_FORMATTAG | MCI_WAVE_SET_CHANNELS | MCI_WAVE_SET_SAMPLESPERSEC |
              MCI_WAVE_SET_AVGBYTESPERSEC | MCI_WAVE_SET_BLOCKALIGN | MCI_WAVE_SET_BITSPERSAMPLE)) {
        PCMWAVEFORMAT f = d->fmt;
        if (d->len || !d->isnew)
            return MCIERR_NONAPPLICABLE_FUNCTION;
        if (fl & MCI_WAVE_SET_FORMATTAG)
            f.wf.wFormatTag = p->wFormatTag;
        if (fl & MCI_WAVE_SET_CHANNELS)
            f.wf.nChannels = p->nChannels;
        if (fl & MCI_WAVE_SET_SAMPLESPERSEC)
            f.wf.nSamplesPerSec = p->nSamplesPerSec;
        if (fl & MCI_WAVE_SET_AVGBYTESPERSEC)
            f.wf.nAvgBytesPerSec = p->nAvgBytesPerSec;
        if (fl & MCI_WAVE_SET_BLOCKALIGN)
            f.wf.nBlockAlign = p->nBlockAlign;
        if (fl & MCI_WAVE_SET_BITSPERSAMPLE)
            f.wBitsPerSample = p->wBitsPerSample;
        if (!f.wf.nBlockAlign || !f.wf.nAvgBytesPerSec || !format_ok(d, &f))
            return MCIERR_OUTOFRANGE;
        d->fmt = f;
    }
    return 0;
}

static DWORD c_seek(DEV *d, DWORD fl, LPMCI_SEEK_PARMS p)
{
    DWORD to;
    if (fl & MCI_SEEK_TO_START)
        to = 0;
    else if (fl & MCI_SEEK_TO_END)
        to = d->len;
    else if (fl & MCI_TO) {
        to = from_fmt(d, p->dwTo);
        if (to > d->len)
            return MCIERR_OUTOFRANGE;
    } else
        return MCIERR_MISSING_PARAMETER;
    halt(d);
    d->pos = to;
    return 0;
}

/* waits for a play or recording that the caller asked to wait for; a
   break (the yield procedure's answer) stops it */
static void waitfor(DEV *d)
{
    while (d->state == ST_PLAYING || d->state == ST_RECORDING) {
        if (mciDriverYield(d->id)) {
            finish(d, MCI_NOTIFY_ABORTED);
            break;
        }
        mmTaskYield();
        Yield();
    }
}

static DWORD c_play(DEV *d, DWORD fl, LPMCI_PLAY_PARMS p)
{
    DWORD from = d->pos, to = d->len;
    UINT i;
    if (fl & MCI_FROM) {
        from = from_fmt(d, p->dwFrom);
        if (from > d->len)
            return MCIERR_OUTOFRANGE;
    }
    if (fl & MCI_TO) {
        to = from_fmt(d, p->dwTo);
        if (to > d->len)
            return MCIERR_OUTOFRANGE;
    }
    if (from > to)
        return MCIERR_OUTOFRANGE;
    halt(d);
    d->pos = from;
    if (from == to) {
        notify((fl & MCI_NOTIFY) ? cbwnd((LPARAM)p) : 0, d->id, MCI_NOTIFY_SUCCESSFUL);
        return 0;
    }
    if (!bufs_alloc(d)) {
        bufs_free(d);
        return MCIERR_OUT_OF_MEMORY;
    }
    if (waveOutOpen(&d->wo, d->out, (LPWAVEFORMAT)&d->fmt, (DWORD)(UINT)d->task, 0, CALLBACK_TASK)) {
        d->wo = 0;
        bufs_free(d);
        return MCIERR_WAVE_OUTPUTSINUSE;
    }
    for (i = 0; i < d->nbuf; i++)
        waveOutPrepareHeader(d->wo, &d->hdr[i], sizeof(WAVEHDR));
    d->start = d->cur = from;
    d->end = to;
    d->queued = 0;
    d->state = ST_PLAYING;
    d->notify = (fl & MCI_NOTIFY) ? cbwnd((LPARAM)p) : 0;
    for (i = 0; i < d->nbuf; i++)
        d->hdr[i].dwUser = play_next(d, i) ? 1 : 0;
    if (fl & MCI_WAIT)
        waitfor(d);
    return 0;
}

static DWORD c_record(DEV *d, DWORD fl, LPMCI_RECORD_PARMS p)
{
    DWORD from = d->pos, to = 0xFFFFFFFFUL;
    UINT i;
    DWORD q;
    if (fl & MCI_RECORD_INSERT)
        return MCIERR_FILE_READ;
    if (fl & MCI_FROM) {
        from = from_fmt(d, p->dwFrom);
        if (from > d->len)
            return MCIERR_OUTOFRANGE;
    }
    if (fl & MCI_TO) {
        to = from_fmt(d, p->dwTo);
        if (to <= from) {               /* nothing to record (3.1: 0) */
            notify((fl & MCI_NOTIFY) ? cbwnd((LPARAM)p) : 0, d->id, MCI_NOTIFY_SUCCESSFUL);
            return 0;
        }
    }
    halt(d);
    if (!bufs_alloc(d)) {
        bufs_free(d);
        return MCIERR_OUT_OF_MEMORY;
    }
    if (waveInOpen(&d->wi, d->in, (LPWAVEFORMAT)&d->fmt, (DWORD)(UINT)d->task, 0, CALLBACK_TASK)) {
        d->wi = 0;
        bufs_free(d);
        return MCIERR_WAVE_INPUTSINUSE;
    }
    d->start = d->cur = d->pos = from;
    d->end = to;
    d->queued = 0;
    d->state = ST_RECORDING;
    d->notify = (fl & MCI_NOTIFY) ? cbwnd((LPARAM)p) : 0;
    q = from;
    for (i = 0; i < d->nbuf; i++) {
        waveInPrepareHeader(d->wi, &d->hdr[i], sizeof(WAVEHDR));
        d->hdr[i].dwUser = rec_next(d, i, q) ? 1 : 0;
        if (d->hdr[i].dwUser)
            q += d->hdr[i].dwBufferLength;
    }
    waveInStart(d->wi);
    if (fl & MCI_WAIT)
        waitfor(d);
    return 0;
}

static DWORD c_delete(DEV *d, DWORD fl, LPMCI_WAVE_DELETE_PARMS p)
{
    DWORD from = 0, to = d->len;
    HGLOBAL h;
    if (fl & MCI_FROM) {
        from = from_fmt(d, p->dwFrom);
        if (from > d->len)
            return MCIERR_OUTOFRANGE;
    }
    if (fl & MCI_TO) {
        to = from_fmt(d, p->dwTo);
        if (to > d->len)
            return MCIERR_OUTOFRANGE;
    }
    if (from > to)
        return MCIERR_OUTOFRANGE;
    halt(d);
    if (to > from) {
        DWORD n = d->len - (to - from);
        h = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, n ? n : 1);
        if (!h)
            return MCIERR_OUT_OF_MEMORY;
        if (n) {
            char _huge *s = samples(d);
            char _huge *t = (char _huge *)GlobalLock(h);
            if (from)
                hmemcpy(t, s, from);
            if (d->len > to)
                hmemcpy(t + from, s + to, d->len - to);
            GlobalUnlock(h);
            unsamples(d);
        }
        GlobalFree(d->hdata);
        d->hdata = h;
        d->len = n;
    }
    if (d->pos > d->len)
        d->pos = d->len;
    return 0;
}

static DWORD c_save(DEV *d, DWORD fl, LPMCI_SAVE_PARMS p)
{
    LPCSTR name = (fl & MCI_SAVE_FILE) ? p->lpfilename : 0;
    if (!name || !*name) {
        if (d->isnew)
            return MCIERR_FILENAME_REQUIRED;
        name = d->path;
    }
    if (d->state == ST_RECORDING)
        halt(d);
    return save(d, name);
}

static DWORD c_cue(DEV *d, DWORD fl)
{
    if (fl & MCI_WAVE_INPUT) {
        halt(d);
        d->cuedin = TRUE;
        d->state = ST_PAUSED;
        return 0;
    }
    if (d->cuedin)
        return MCIERR_NONAPPLICABLE_FUNCTION;
    return 0;
}

/** @brief One MCI command for device id (its parameter block p2).
 *  @return 0, an MCIERR_ value, or MCI_RESOURCE_RETURNED */
static DWORD command(DWORD id, UINT msg, DWORD fl, LPARAM p2)
{
    DEV *d = devof(id);
    DWORD r;
    HWND w = (fl & MCI_NOTIFY) ? cbwnd(p2) : 0;
    if (msg == MCI_OPEN_DRIVER)
        r = c_open(id, fl, (LPMCI_WAVE_OPEN_PARMS)p2);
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
    case MCI_SET: r = c_set(d, fl, (LPMCI_WAVE_SET_PARMS)p2); break;
    case MCI_SEEK: r = c_seek(d, fl, (LPMCI_SEEK_PARMS)p2); break;
    case MCI_PLAY:
        r = c_play(d, fl, (LPMCI_PLAY_PARMS)p2);
        return r;                       /* notifies when it ends */
    case MCI_RECORD:
        r = c_record(d, fl, (LPMCI_RECORD_PARMS)p2);
        return r;
    case MCI_STOP: halt(d); r = 0; break;
    case MCI_PAUSE:
        if (d->state == ST_PLAYING && d->wo) {
            waveOutPause(d->wo);
            d->state = ST_PAUSED;
        } else if (d->state == ST_RECORDING && d->wi) {
            waveInStop(d->wi);
            d->state = ST_PAUSED;
        }
        r = 0;
        break;
    case MCI_RESUME:
        if (d->state == ST_PAUSED && d->wo) {
            waveOutRestart(d->wo);
            d->state = ST_PLAYING;
        } else if (d->state == ST_PAUSED && d->wi) {
            waveInStart(d->wi);
            d->state = ST_RECORDING;
        }
        r = 0;
        break;
    case MCI_CUE: r = c_cue(d, fl); break;
    case MCI_DELETE: r = c_delete(d, fl, (LPMCI_WAVE_DELETE_PARMS)p2); break;
    case MCI_SAVE: r = c_save(d, fl, (LPMCI_SAVE_PARMS)p2); break;
    default: return MCIERR_UNSUPPORTED_FUNCTION;
    }
    if (!(r & 0xFFFF) && w)
        notify(w, (UINT)id, MCI_NOTIFY_SUCCESSFUL);
    return r;
}

/* ---- configuration: the buffer seconds on the [mci] line ---- */

#define IDC_SECS 100

static char cfgsect[32], cfgkey[32];

/** @brief The Configure dialog: seconds of audio to buffer, 2 to 9. */
BOOL FAR PASCAL __loadds mw_cfgproc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    char line[80], *p;
    UINT n;
    BOOL ok;
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        GetPrivateProfileString(cfgsect, cfgkey, "", line, sizeof line, "system.ini");
        for (p = line; *p && *p != ' '; p++)
            ;
        SetDlgItemInt(dlg, IDC_SECS, bufsecs(p), FALSE);
        return TRUE;
    case WM_COMMAND:
        if (wp == IDOK) {
            n = GetDlgItemInt(dlg, IDC_SECS, &ok, FALSE);
            if (!ok || n < 2 || n > MAXBUF) {
                MessageBeep(0);
                SetFocus(GetDlgItem(dlg, IDC_SECS));
                return TRUE;
            }
            wsprintf(line, "mciwave.drv %u", n);
            WritePrivateProfileString(cfgsect, cfgkey, line, "system.ini");
            defbuf = n;
            EndDialog(dlg, DRVCNF_OK);
            return TRUE;
        }
        if (wp == IDCANCEL) {
            EndDialog(dlg, DRVCNF_CANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static LRESULT configure(HWND parent, DRVCONFIG FAR *c)
{
    FARPROC fp;
    int r;
    lstrcpy(cfgsect, "mci");
    lstrcpy(cfgkey, "waveaudio");
    if (c && c->dwDCISize >= sizeof(DRVCONFIG)) {
        if (c->lpszDCISectionName)
            lstrcpyn(cfgsect, c->lpszDCISectionName, sizeof cfgsect);
        if (c->lpszDCIAliasName)
            lstrcpyn(cfgkey, c->lpszDCIAliasName, sizeof cfgkey);
    }
    fp = MakeProcInstance((FARPROC)mw_cfgproc, mw_hinst);
    r = DialogBox(mw_hinst, MAKEINTRESOURCE(1), parent, (DLGPROC)fp);
    FreeProcInstance(fp);
    return r == DRVCNF_OK ? DRVCNF_OK : DRVCNF_CANCEL;
}

/** @brief The driver's entry point (installable driver, MCI driver).
 *  @param id the driver ID (the MCI device ID once open) @param h the
 *  driver's handle @param msg the message @param p1, p2 its parameters
 *  @return what the message answers */
LRESULT FAR PASCAL __loadds DriverProc(DWORD id, HANDLE h, UINT msg, LPARAM p1, LPARAM p2)
{
    switch (msg) {
    case DRV_LOAD:
        table = mciLoadCommandResource(mw_hinst, "mciwave", 0);
        return 1;
    case DRV_FREE:
        if (table != (UINT)-1)
            mciFreeCommandResource(table);
        table = (UINT)-1;
        return 1;
    case DRV_ENABLE:
    case DRV_DISABLE:
        return 1;
    case DRV_OPEN: {
        OPENDRV FAR *o = (OPENDRV FAR *)p2;
        if (!o)
            return 1;
        defbuf = bufsecs(o->lpstrParams);
        o->wCustomCommandTable = table;
        o->wType = MCI_DEVTYPE_WAVEFORM_AUDIO;
        return o->wDeviceID;
    }
    case DRV_CLOSE:
        return 1;
    case DRV_QUERYCONFIGURE:
        return 1;
    case DRV_CONFIGURE:
        return configure((HWND)LOWORD(p1), (DRVCONFIG FAR *)p2);
    case DRV_INSTALL:
    case DRV_REMOVE:
        return DRVCNF_OK;
    }
    if (msg >= 0x800 && msg < 0xC00 && id)
        return command(id, msg, (DWORD)p1, p2);
    return DefDriverProc(id, (HDRVR)h, msg, p1, p2);
}
