/**
 * @file edit.c
 * @brief w16 Sound Recorder: Edit > Insert File, Mix with File (and the
 *        clipboard's Paste Insert, Paste Mix), Delete Before and After
 *        Current Position, and the Effects menu.
 *
 * As 3.1's: a sound inserted or mixed into an empty one is taken as it is;
 * otherwise both must be PCM and the inserted one is converted to the
 * document's rate (MulDiv of its length), bits (8-bit unsigned, 16-bit
 * signed) and channels first, then put in at the position (Insert) or
 * added to what is there from the position on, held within range (Mix).
 * Delete asks first (strings 137, 138). Effects: volume times 125/100 or
 * 75/100; speed doubled (every other frame) or halved (a frame between
 * each two, their mean); an echo of 25 per cent 150 ms later, added from
 * the end backwards; reverse. All of them show the hourglass.
 */
#include "soundrec.h"

/* ---- a sample as an int, and back ---- */

static int bits(void)
{
    return ((PCMWAVEFORMAT FAR *)gpWaveFormat)->wBitsPerSample;
}

/** @brief Frame i, channel c of samples p (format f) as a 16-bit value. */
static int get(char _huge *p, LPWAVEFORMAT f, long i, int c)
{
    PCMWAVEFORMAT FAR *pf = (PCMWAVEFORMAT FAR *)f;
    long at = i * f->nBlockAlign;
    if (pf->wBitsPerSample == 16)
        return *(int _huge *)(p + at + 2 * c);
    return ((int)(unsigned char)p[at + c] - 128) << 8;
}

/** @brief The document's frame i, channel c set from a 16-bit value. */
static void put(long i, int c, long v)
{
    long at = i * gpWaveFormat->nBlockAlign;
    if (v > 32767)
        v = 32767;
    if (v < -32768)
        v = -32768;
    if (bits() == 16)
        *(int _huge *)(gpWaveData + at + 2 * c) = (int)v;
    else
        gpWaveData[at + c] = (char)(((int)v >> 8) + 128);
}

/** @brief Moves n bytes of the samples from offset s to offset d,
 *  overlapping either way. */
static void move(long d, long s, long n)
{
    if (d < s || d >= s + n) {
        while (n > 0) {
            long k = n > 0x4000 ? 0x4000 : n;
            hmemcpy(gpWaveData + d, gpWaveData + s, k);
            d += k;
            s += k;
            n -= k;
        }
    } else {
        while (n > 0) {
            long k = n > 0x4000 ? 0x4000 : n;
            n -= k;
            hmemcpy(gpWaveData + d + n, gpWaveData + s + n, k);
        }
    }
}

static HCURSOR busy(void)
{
    return SetCursor(LoadCursor(NULL, IDC_WAIT));
}

/* ---- insert and mix ---- */

/** @brief A sound to insert or mix: from the clipboard or a file the user
 *  picks. @return FALSE without one */
static BOOL source(BOOL clip, BOOL mix, LPWAVEFORMAT FAR *f, UINT FAR *cb, HGLOBAL FAR *hd, long FAR *n)
{
    HMMIO h;
    MMIOINFO mi;
    BOOL ok;
    if (clip) {
        HGLOBAL hc;
        if (!OpenClipboard(ghwndApp))
            return FALSE;
        hc = GetClipboardData(CF_WAVE);
        if (!hc) {
            CloseClipboard();
            return FALSE;
        }
        _fmemset(&mi, 0, sizeof mi);
        mi.fccIOProc = FOURCC_MEM;
        mi.pchBuffer = (HPSTR)GlobalLock(hc);
        mi.cchBuffer = GlobalSize(hc);
        h = mmioOpen(NULL, &mi, MMIO_READ);
        ok = h && ReadWave(h, f, cb, hd, n);
        if (h)
            mmioClose(h, 0);
        GlobalUnlock(hc);
        CloseClipboard();
    } else {
        char path[144];
        OPENFILENAME o;
        char filter[80], *p;
        lstrcpy(filter, LoadStr(IDS_FILTER));
        for (p = filter; *p; p++)
            if (*p == '#')
                *p = 0;
        path[0] = 0;
        _fmemset(&o, 0, sizeof o);
        o.lStructSize = sizeof o;
        o.hwndOwner = ghwndApp;
        o.lpstrFilter = filter;
        o.nFilterIndex = 1;
        o.lpstrFile = path;
        o.nMaxFile = sizeof path;
        o.lpstrDefExt = "wav";
        o.lpstrTitle = LoadStr(mix ? IDS_MIXTITLE : IDS_INSERTTITLE);
        o.Flags = OFN_HIDEREADONLY | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
        if (!GetOpenFileName(&o))
            return FALSE;
        h = mmioOpen(path, NULL, MMIO_READ | MMIO_ALLOCBUF);
        ok = h && ReadWave(h, f, cb, hd, n);
        if (h)
            mmioClose(h, 0);
        if (!ok)
            ErrorBox(IDS_NOTWAVE, path, MB_OK | MB_ICONEXCLAMATION);
    }
    return ok;
}

/** @brief Edit > Insert File / Mix with File (clip: Paste Insert / Paste
 *  Mix). */
void InsertOrMix(BOOL mix, BOOL clip)
{
    LPWAVEFORMAT sf;
    UINT scb;
    HGLOBAL shd;
    long sn, n, i, at;
    char _huge *sp;
    HCURSOR old;
    int c, chans;
    StopWave();
    if (!source(clip, mix, &sf, &scb, &shd, &sn))
        return;
    old = busy();
    if (glWaveSamples == 0) {
        /* an empty sound takes the other's format and samples */
        LocalFree((HLOCAL)OFFSETOF(gpWaveFormat));
        gpWaveFormat = sf;
        gcbWaveFormat = scb;
        if (ghWaveData) {
            GlobalUnlock(ghWaveData);
            GlobalFree(ghWaveData);
        }
        ghWaveData = shd;
        gpWaveData = (char _huge *)GlobalLock(shd);
        glWaveSamples = sn;
        glWavePosition = 0;
        BeginEdit();
        EndEdit();
        SetCursor(old);
        return;
    }
    if (!IsPCM(gpWaveFormat) || !IsPCM(sf)) {
        GlobalFree(shd);
        LocalFree((HLOCAL)OFFSETOF(sf));
        SetCursor(old);
        ErrorBox(IDS_NOTPCM, NULL, MB_OK | MB_ICONEXCLAMATION);
        return;
    }
    sp = (char _huge *)GlobalLock(shd);
    /* the inserted sound's length at the document's rate */
    n = (long)MulDiv32(sn, gpWaveFormat->nSamplesPerSec, sf->nSamplesPerSec);
    at = glWavePosition;
    chans = gpWaveFormat->nChannels;
    if (!mix) {
        if (!AllocWaveBuffer(glWaveSamples + n, TRUE))
            goto nomem;
        move(SamplesToBytes(at + n), SamplesToBytes(at), SamplesToBytes(glWaveSamples - at));
        glWaveSamples += n;
    } else if (at + n > glWaveSamples) {
        long old_n = glWaveSamples;
        if (!AllocWaveBuffer(at + n, TRUE))
            goto nomem;
        glWaveSamples = at + n;
        /* silence past the old end, to mix into */
        for (i = old_n; i < glWaveSamples; i++)
            for (c = 0; c < chans; c++)
                put(i, c, 0);
    }
    for (i = 0; i < n; i++) {
        long j = (long)MulDiv32(i, sf->nSamplesPerSec, gpWaveFormat->nSamplesPerSec);
        if (j >= sn)
            j = sn - 1;
        for (c = 0; c < chans; c++) {
            long v;
            if (sf->nChannels == chans)
                v = get(sp, sf, j, c);
            else if (sf->nChannels == 1)
                v = get(sp, sf, j, 0);
            else
                v = ((long)get(sp, sf, j, 0) + get(sp, sf, j, 1)) / 2;
            if (mix)
                v += get(gpWaveData, gpWaveFormat, at + i, c);
            put(at + i, c, v);
        }
    }
    GlobalUnlock(shd);
    GlobalFree(shd);
    LocalFree((HLOCAL)OFFSETOF(sf));
    glWavePosition = at + n;
    BeginEdit();
    EndEdit();
    SetCursor(old);
    return;
nomem:
    GlobalUnlock(shd);
    GlobalFree(shd);
    LocalFree((HLOCAL)OFFSETOF(sf));
    SetCursor(old);
    ErrorBox(IDS_OUTOFMEM, NULL, MB_OK | MB_ICONEXCLAMATION);
}

/* ---- delete ---- */

/** @brief Edit > Delete Before Current Position. */
void DeleteBefore(void)
{
    char t[32];
    StopWave();
    if (glWavePosition <= 0)
        return;
    FormatSeconds(t, glWavePosition);
    if (ErrorBox(IDS_DELBEFORE, t, MB_OKCANCEL | MB_ICONEXCLAMATION) != IDOK)
        return;
    move(0, SamplesToBytes(glWavePosition), SamplesToBytes(glWaveSamples - glWavePosition));
    glWaveSamples -= glWavePosition;
    glWavePosition = 0;
    AllocWaveBuffer(glWaveSamples, TRUE);
    BeginEdit();
    EndEdit();
}

/** @brief Edit > Delete After Current Position. */
void DeleteAfter(void)
{
    char t[32];
    StopWave();
    if (glWavePosition >= glWaveSamples)
        return;
    FormatSeconds(t, glWavePosition);
    if (ErrorBox(IDS_DELAFTER, t, MB_OKCANCEL | MB_ICONEXCLAMATION) != IDOK)
        return;
    glWaveSamples = glWavePosition;
    AllocWaveBuffer(glWaveSamples, TRUE);
    BeginEdit();
    EndEdit();
}

/* ---- effects ---- */

/** @brief One of the Effects menu's commands. */
void Effect(UINT id)
{
    long n = glWaveSamples, i, d;
    int c, chans;
    HCURSOR old;
    StopWave();
    if (!IsPCM(gpWaveFormat))
        return;
    chans = gpWaveFormat->nChannels;
    old = busy();
    switch (id) {
    case IDM_INCREASEVOLUME:
    case IDM_DECREASEVOLUME: {
        long f = id == IDM_INCREASEVOLUME ? 125 : 75;
        for (i = 0; i < n; i++)
            for (c = 0; c < chans; c++)
                put(i, c, (long)get(gpWaveData, gpWaveFormat, i, c) * f / 100);
        break;
    }
    case IDM_INCREASESPEED: {
        UINT al = gpWaveFormat->nBlockAlign;
        for (i = 0; 2 * i < n; i++)
            hmemcpy(gpWaveData + (long)i * al, gpWaveData + 2 * i * (long)al, al);
        glWaveSamples = (n + 1) / 2;
        glWavePosition /= 2;
        AllocWaveBuffer(glWaveSamples, TRUE);
        break;
    }
    case IDM_DECREASESPEED: {
        UINT al = gpWaveFormat->nBlockAlign;
        if (!n)
            break;
        if (!AllocWaveBuffer(2 * n, TRUE)) {
            SetCursor(old);
            ErrorBox(IDS_OUTOFMEM, NULL, MB_OK | MB_ICONEXCLAMATION);
            return;
        }
        /* from the end backwards: frame i to 2i, the mean of i and i+1
           to 2i+1 */
        for (i = n - 1; i >= 0; i--) {
            hmemcpy(gpWaveData + 2 * i * (long)al, gpWaveData + i * (long)al, al);
            for (c = 0; c < chans; c++) {
                long a = get(gpWaveData, gpWaveFormat, 2 * i, c);
                long b = i + 1 < n ? get(gpWaveData, gpWaveFormat, 2 * i + 2, c) : a;
                put(2 * i + 1, c, (a + b) / 2);
            }
        }
        glWaveSamples = 2 * n;
        glWavePosition *= 2;
        break;
    }
    case IDM_ADDECHO:
        d = (long)MulDiv32(150, gpWaveFormat->nSamplesPerSec, 1000);    /* 150 ms */
        if (n > d)
            for (i = n - 1; i >= d; i--)
                for (c = 0; c < chans; c++)
                    put(i, c, (long)get(gpWaveData, gpWaveFormat, i, c) +
                              (long)get(gpWaveData, gpWaveFormat, i - d, c) / 4);
        break;
    case IDM_REVERSE: {
        UINT al = gpWaveFormat->nBlockAlign, k;
        for (i = 0; i < n / 2; i++) {
            char _huge *a = gpWaveData + i * (long)al, _huge *b = gpWaveData + (n - 1 - i) * (long)al;
            for (k = 0; k < al; k++) {
                char t = a[k];
                a[k] = b[k];
                b[k] = t;
            }
        }
        glWavePosition = n - glWavePosition;
        break;
    }
    }
    BeginEdit();
    EndEdit();
    SetCursor(old);
}
