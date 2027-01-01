/**
 * @file sbf.c
 * @brief SBF.EXE: does digital sound play when the program that Windows
 *        started first has ended (GitHub issue 9)? As the shell it starts
 *        itself once more and ends; the second one waits for that, plays a
 *        second of 440 Hz and writes C:\SBF.LOG. After the FIRSTEND.C of
 *        the issue (CC0). Boot-test case sb16first.
 */
#include <windows.h>
#include <mmsystem.h>

static WAVEHDR h;
static HWAVEOUT w;

static void log_line(LPCSTR t)
{
    HFILE f = _lopen("C:\\SBF.LOG", 1);
    if (f == HFILE_ERROR)
        f = _lcreat("C:\\SBF.LOG", 0);
    _llseek(f, 0, 2);
    _lwrite(f, t, lstrlen(t));
    _lclose(f);
}

static void pump(void)
{
    MSG m;
    if (PeekMessage(&m, 0, 0, 0, PM_REMOVE))
        DispatchMessage(&m);
}

int PASCAL WinMain(HINSTANCE me, HINSTANCE before, LPSTR words, int show)
{
    char t[200];
    PCMWAVEFORMAT f;
    DWORD at;
    HGLOBAL g;
    unsigned i;
    UINT r;
    before = before, show = show;
    if (!*words) {
        log_line("first\r\n");
        GetModuleFileName(me, t, 128);
        lstrcat(t, " 2");
        WinExec(t, SW_SHOW);
        return 0;
    }
    for (at = GetTickCount(); GetTickCount() - at < 1500; )
        pump();
    wsprintf(t, "tasks %u\r\n", GetNumTasks());
    log_line(t);
    g = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, 11025);
    h.lpData = GlobalLock(g);
    h.dwBufferLength = 11025;
    for (i = 0; i < 11025; i++)
        h.lpData[i] = (char)((unsigned long)i * 880 / 11025 & 1 ? 96 : 160);
    f.wf.wFormatTag = WAVE_FORMAT_PCM;
    f.wf.nChannels = 1;
    f.wf.nSamplesPerSec = f.wf.nAvgBytesPerSec = 11025;
    f.wf.nBlockAlign = 1;
    f.wBitsPerSample = 8;
    r = waveOutOpen(&w, WAVE_MAPPER, (LPWAVEFORMAT)&f, 0, 0, 0);
    if (!r) {
        waveOutPrepareHeader(w, &h, sizeof h);
        r = waveOutWrite(w, &h, sizeof h);
    }
    for (at = GetTickCount(); !r && !(h.dwFlags & WHDR_DONE); )
        if (GetTickCount() - at > 10000)
            r = 999;
        else
            pump();
    if (!r) {
        waveOutUnprepareHeader(w, &h, sizeof h);
        waveOutClose(w);
    }
    wsprintf(t, "played %u\r\n", r);
    log_line(t);
    return 0;
}
