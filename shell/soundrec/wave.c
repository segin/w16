/**
 * @file wave.c
 * @brief w16 Sound Recorder: playing and recording through the wave
 *        devices.
 *
 * As 3.1's: one wave header for the whole play, from the position to the
 * end, the device's callback to the main window (CALLBACK_WINDOW); a
 * recording into one buffer from the position, up to 60 seconds past it
 * (less when there is not the memory: 75 per cent of the extra each try,
 * down to a second); the display polled every 50 ms meanwhile (the
 * device's position in bytes). Stop resets the device and waits for its
 * header to come back. A device that cannot take the format: string 124
 * (playing), 122 or 123 (recording: no recording at all, or not in this
 * format); one in use: 113.
 */
#include "soundrec.h"

HWAVEOUT ghWaveOut;
HWAVEIN ghWaveIn;
BOOL gfStopping;

static HGLOBAL hhdr;
static LPWAVEHDR hdr;
static long startpos;           /* where the play or recording began */
static BOOL paused;             /* PauseWave stopped it to move */

#define TIMER_ID 1

static LPWAVEHDR header(void)
{
    if (!hdr) {
        hhdr = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE | GMEM_ZEROINIT, sizeof(WAVEHDR));
        if (hhdr)
            hdr = (LPWAVEHDR)GlobalLock(hhdr);
    }
    return hdr;
}

BOOL CanPlay(void)
{
    return gpWaveFormat && !waveOutOpen(NULL, (UINT)WAVE_MAPPER, gpWaveFormat, 0, 0,
                                        WAVE_FORMAT_QUERY | WAVE_ALLOWSYNC);
}

BOOL CanRecord(void)
{
    /* (no WAVE_ALLOWSYNC: 3.1's Record is enabled for DING.WAV on its
       Sound Blaster driver) */
    return gpWaveFormat && !waveInOpen(NULL, (UINT)WAVE_MAPPER, gpWaveFormat, 0, 0, WAVE_FORMAT_QUERY);
}

/** @brief Plays from the position to the end. @return FALSE if it could
 *  not start */
BOOL PlayWave(void)
{
    UINT r;
    if (!header() || !gpWaveData || glWavePosition >= glWaveSamples)
        return FALSE;
    r = waveOutOpen(&ghWaveOut, (UINT)WAVE_MAPPER, gpWaveFormat, (DWORD)(UINT)ghwndApp, 0,
                    CALLBACK_WINDOW | WAVE_ALLOWSYNC);
    if (r) {
        ghWaveOut = 0;
        ErrorBox(r == WAVERR_BADFORMAT ? IDS_BADFORMAT : IDS_DEVICEBUSY, NULL, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    _fmemset(hdr, 0, sizeof *hdr);
    hdr->lpData = (LPSTR)(gpWaveData + SamplesToBytes(glWavePosition));
    hdr->dwBufferLength = SamplesToBytes(glWaveSamples - glWavePosition);
    startpos = glWavePosition;
    gfStopping = FALSE;
    waveOutPrepareHeader(ghWaveOut, hdr, sizeof *hdr);
    waveOutWrite(ghWaveOut, hdr, sizeof *hdr);
    SetTimer(ghwndApp, TIMER_ID, 50, NULL);
    return TRUE;
}

/** @brief Records from the position, up to a minute past it. */
BOOL RecordWave(void)
{
    UINT r;
    long target, min, rate;
    PCMWAVEFORMAT f;
    if (!header() || !gpWaveFormat)
        return FALSE;
    r = waveInOpen(&ghWaveIn, (UINT)WAVE_MAPPER, gpWaveFormat, (DWORD)(UINT)ghwndApp, 0, CALLBACK_WINDOW);
    if (r) {
        ghWaveIn = 0;
        if (r == WAVERR_BADFORMAT) {
            /* does the device record at all (11 kHz, 8 bits, mono)? */
            CreateWaveFormat(&f, 1);
            ErrorBox(waveInOpen(NULL, (UINT)WAVE_MAPPER, (LPWAVEFORMAT)&f, 0, 0, WAVE_FORMAT_QUERY) ?
                     IDS_CANTRECORD : IDS_CANTRECFILE,
                     NULL, MB_OK | MB_ICONEXCLAMATION);
        } else
            ErrorBox(IDS_DEVICEBUSY, NULL, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    rate = gpWaveFormat->nSamplesPerSec;
    target = glWavePosition + 60L * rate;
    if (target < glWaveSamples)
        target = glWaveSamples;
    min = glWavePosition + rate;
    for (;;) {
        if (AllocWaveBuffer(target, TRUE)) {
            _fmemset(hdr, 0, sizeof *hdr);
            hdr->lpData = (LPSTR)(gpWaveData + SamplesToBytes(glWavePosition));
            hdr->dwBufferLength = SamplesToBytes(target - glWavePosition);
            if (!waveInPrepareHeader(ghWaveIn, hdr, sizeof *hdr))
                break;
        }
        target = glWavePosition + (target - glWavePosition) * 75 / 100;
        if (target < min) {
            waveInClose(ghWaveIn);
            ghWaveIn = 0;
            AllocWaveBuffer(glWaveSamples, TRUE);
            ErrorBox(IDS_OUTOFMEM, NULL, MB_OK | MB_ICONEXCLAMATION);
            return FALSE;
        }
    }
    startpos = glWavePosition;
    gfStopping = FALSE;
    waveInAddBuffer(ghWaveIn, hdr, sizeof *hdr);
    BeginEdit();
    waveInStart(ghWaveIn);
    SetTimer(ghwndApp, TIMER_ID, 50, NULL);
    return TRUE;
}

/** @brief A header back from the device (MM_WOM_DONE, MM_WIM_DATA): the
 *  play or recording over. */
void WaveDone(BOOL out, LPWAVEHDR h)
{
    if (out && ghWaveOut) {
        if (!gfStopping)
            glWavePosition = glWaveSamples;
        else
            PollPosition();
        waveOutUnprepareHeader(ghWaveOut, h, sizeof *h);
        waveOutClose(ghWaveOut);
        ghWaveOut = 0;
        KillTimer(ghwndApp, TIMER_ID);
        UpdateDisplay(FALSE);
        if (gfCloseAtEndOfPlay) {
            gfCloseAtEndOfPlay = FALSE;
            ShowWindow(ghwndApp, SW_HIDE);
        }
        if (!gfStopping && !IsWindowVisible(ghwndApp))
            PostMessage(ghwndApp, WM_CLOSE, 0, 0);
    } else if (!out && ghWaveIn) {
        long n = BytesToSamples(h->dwBytesRecorded);
        waveInUnprepareHeader(ghWaveIn, h, sizeof *h);
        waveInClose(ghWaveIn);
        ghWaveIn = 0;
        KillTimer(ghwndApp, TIMER_ID);
        glWavePosition = startpos + n;
        if (glWavePosition > glWaveSamples)
            glWaveSamples = glWavePosition;
        AllocWaveBuffer(glWaveSamples, TRUE);
        EndEdit();
        UpdateDisplay(TRUE);
    }
}

/** @brief Stops a play or recording and waits for its header. */
void StopWave(void)
{
    MSG m;
    if (!ghWaveOut && !ghWaveIn)
        return;
    gfStopping = TRUE;
    if (ghWaveOut)
        waveOutReset(ghWaveOut);
    if (ghWaveIn)
        waveInReset(ghWaveIn);
    while ((ghWaveOut || ghWaveIn) && GetMessage(&m, NULL, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    gfStopping = FALSE;
}

/** @brief Stops a play or recording to move the position (pause TRUE),
 *  and starts it again from there (FALSE). */
void PauseWave(BOOL pause)
{
    if (pause) {
        if (ghWaveOut) {
            StopWave();
            paused = TRUE;
        } else if (ghWaveIn) {
            StopWave();
            paused = 2;
        }
    } else if (paused) {
        BOOL rec = paused == 2;
        paused = FALSE;
        if (rec)
            RecordWave();
        else if (glWavePosition < glWaveSamples)
            PlayWave();
        UpdateDisplay(FALSE);
    }
}

/** @brief The position from the device while it plays or records. */
void PollPosition(void)
{
    MMTIME t;
    t.wType = TIME_BYTES;
    t.u.cb = 0;
    if (ghWaveOut && !waveOutGetPosition(ghWaveOut, &t, sizeof t) && t.wType == TIME_BYTES)
        glWavePosition = startpos + BytesToSamples(t.u.cb);
    else if (ghWaveIn && !waveInGetPosition(ghWaveIn, &t, sizeof t) && t.wType == TIME_BYTES) {
        glWavePosition = startpos + BytesToSamples(t.u.cb);
        if (glWavePosition > glWaveSamples)
            glWaveSamples = glWavePosition;
    }
    if (glWavePosition > glWaveSamples)
        glWavePosition = glWaveSamples;
}
