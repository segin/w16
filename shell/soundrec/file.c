/**
 * @file file.c
 * @brief w16 Sound Recorder: the document's memory, RIFF WAVE files
 *        (mmio), File > New, Open, Save, Save As, Revert, and the question
 *        before a changed sound is dropped.
 *
 * As 3.1's: the samples in one global block (GMEM_SHARE, 4 bytes over),
 * locked while the document is open; a file's "fmt " chunk kept whole
 * (any format plays and saves; editing and effects only PCM), its "data"
 * chunk read whole. New makes an empty sound in the first format the
 * recording device takes of 22 kHz 16-bit, 11 kHz 16-bit, 22 kHz 8-bit,
 * else 11 kHz 8-bit, all mono. The open and save boxes are COMMDLG's with
 * "Sounds (*.wav)" and "All Files (*.*)", the extension .wav. A changed
 * sound asks "The file '...' has been changed. Do you want to save these
 * changes?" (Yes, No, Cancel; 3.1's, seen at run time).
 */
#include "soundrec.h"

static PCMWAVEFORMAT newfmt;

/** @brief A PCM format from Sound Recorder's format bits: 1, 2, 4 the
 *  rate in 11025 Hz, 8 16 bits, 10h stereo. */
void CreateWaveFormat(PCMWAVEFORMAT *f, UINT fmt)
{
    f->wf.wFormatTag = WAVE_FORMAT_PCM;
    f->wf.nSamplesPerSec = (DWORD)(fmt & 7) * 11025UL;
    f->wBitsPerSample = (fmt & 8) ? 16 : 8;
    f->wf.nChannels = (fmt & 0x10) ? 2 : 1;
    f->wf.nBlockAlign = ((f->wBitsPerSample + 7) >> 3) * f->wf.nChannels;
    f->wf.nAvgBytesPerSec = f->wf.nSamplesPerSec * f->wf.nBlockAlign;
}

static BOOL can_record(PCMWAVEFORMAT *f)
{
    return !waveInOpen(NULL, (UINT)WAVE_MAPPER, (LPWAVEFORMAT)f, 0, 0, WAVE_FORMAT_QUERY);
}

/** @brief The samples' block made room for n samples (a new block, or
 *  the old one resized: keep). @return FALSE without the memory */
BOOL AllocWaveBuffer(long samples, BOOL keep)
{
    DWORD n = SamplesToBytes(samples) + 4;
    HGLOBAL h;
    if (ghWaveData && keep) {
        GlobalUnlock(ghWaveData);
        h = GlobalReAlloc(ghWaveData, n, GMEM_MOVEABLE | GMEM_SHARE);
        if (!h) {
            gpWaveData = (char _huge *)GlobalLock(ghWaveData);
            return FALSE;
        }
    } else {
        h = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE | GMEM_ZEROINIT, n);
        if (!h)
            return FALSE;
        if (ghWaveData) {
            GlobalUnlock(ghWaveData);
            GlobalFree(ghWaveData);
        }
    }
    ghWaveData = h;
    gpWaveData = (char _huge *)GlobalLock(h);
    return TRUE;
}

void FreeWave(void)
{
    if (ghWaveData) {
        GlobalUnlock(ghWaveData);
        GlobalFree(ghWaveData);
    }
    ghWaveData = 0;
    gpWaveData = 0;
    if (gpWaveFormat)
        LocalFree((HLOCAL)OFFSETOF(gpWaveFormat));
    gpWaveFormat = 0;
    glWaveSamples = glWavePosition = 0;
}

/** @brief A RIFF WAVE from an mmio file: its format (LocalAlloc'd) and
 *  samples (a global block). @return FALSE when it is none or there is no
 *  memory */
BOOL ReadWave(HMMIO h, LPWAVEFORMAT FAR *pfmt, UINT FAR *pcb, HGLOBAL FAR *phdata, long FAR *psamples)
{
    MMCKINFO riff, ck;
    LPWAVEFORMAT f;
    HGLOBAL hd;
    void NEAR *pf;
    riff.fccType = mmioFOURCC('W', 'A', 'V', 'E');
    if (mmioDescend(h, &riff, NULL, MMIO_FINDRIFF))
        return FALSE;
    ck.ckid = mmioFOURCC('f', 'm', 't', ' ');
    if (mmioDescend(h, &ck, &riff, MMIO_FINDCHUNK) || ck.cksize < sizeof(WAVEFORMAT) || ck.cksize > 0x1000)
        return FALSE;
    pf = (void NEAR *)LocalAlloc(LPTR, (UINT)ck.cksize < sizeof(PCMWAVEFORMAT) ?
                                 sizeof(PCMWAVEFORMAT) : (UINT)ck.cksize);
    if (!pf)
        return FALSE;
    f = (LPWAVEFORMAT)(void FAR *)pf;
    if (mmioRead(h, (HPSTR)f, ck.cksize) != (LONG)ck.cksize || !f->nBlockAlign) {
        LocalFree((HLOCAL)(UINT)pf);
        return FALSE;
    }
    mmioAscend(h, &ck, 0);
    ck.ckid = mmioFOURCC('d', 'a', 't', 'a');
    if (mmioDescend(h, &ck, &riff, MMIO_FINDCHUNK)) {
        LocalFree((HLOCAL)(UINT)pf);
        return FALSE;
    }
    hd = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE, ck.cksize + 4);
    if (!hd) {
        LocalFree((HLOCAL)(UINT)pf);
        return FALSE;
    }
    if (ck.cksize && mmioRead(h, (HPSTR)GlobalLock(hd), ck.cksize) != (LONG)ck.cksize) {
        GlobalUnlock(hd);
        GlobalFree(hd);
        LocalFree((HLOCAL)(UINT)pf);
        return FALSE;
    }
    GlobalUnlock(hd);
    *pfmt = f;
    *pcb = (UINT)ck.cksize < sizeof(PCMWAVEFORMAT) ? sizeof(PCMWAVEFORMAT) : (UINT)ck.cksize;
    *phdata = hd;
    *psamples = (long)(ck.cksize / f->nBlockAlign);
    return TRUE;
}

/** @brief The document as a RIFF WAVE into an mmio file. */
BOOL WriteWave(HMMIO h)
{
    MMCKINFO riff, ck;
    DWORD n = SamplesToBytes(glWaveSamples);
    riff.fccType = mmioFOURCC('W', 'A', 'V', 'E');
    riff.cksize = 0;
    if (mmioCreateChunk(h, &riff, MMIO_CREATERIFF))
        return FALSE;
    ck.ckid = mmioFOURCC('f', 'm', 't', ' ');
    ck.cksize = gcbWaveFormat;
    if (mmioCreateChunk(h, &ck, 0) || mmioWrite(h, (HPSTR)gpWaveFormat, gcbWaveFormat) != (LONG)gcbWaveFormat)
        return FALSE;
    mmioAscend(h, &ck, 0);
    ck.ckid = mmioFOURCC('d', 'a', 't', 'a');
    ck.cksize = n;
    if (mmioCreateChunk(h, &ck, 0))
        return FALSE;
    if (n && mmioWrite(h, (HPSTR)gpWaveData, n) != (LONG)n)
        return FALSE;
    if (mmioAscend(h, &ck, 0) || mmioAscend(h, &riff, 0))
        return FALSE;
    return TRUE;
}

/* the document replaced by a new format and samples */
static void adopt(LPWAVEFORMAT f, UINT cb, HGLOBAL hd, long samples)
{
    FreeWave();
    gpWaveFormat = f;
    gcbWaveFormat = cb;
    ghWaveData = hd;
    gpWaveData = (char _huge *)GlobalLock(hd);
    glWaveSamples = samples;
    glWavePosition = 0;
}

/** @brief File > New: an empty sound (fmt: Sound Recorder's format bits,
 *  0 the first the recording device takes). @param ask unused (asked
 *  before) @return TRUE */
BOOL FileNew(UINT fmt, BOOL ask)
{
    static const UINT tries[] = { 10, 9, 2, 1 };
    UINT i;
    LPWAVEFORMAT f;
    HGLOBAL hd;
    (void)ask;
    if (fmt)
        CreateWaveFormat(&newfmt, fmt);
    else
        for (i = 0; i < 4; i++) {
            CreateWaveFormat(&newfmt, tries[i]);
            if (can_record(&newfmt))
                break;
        }
    f = (LPWAVEFORMAT)(void FAR *)(void NEAR *)LocalAlloc(LPTR, sizeof(PCMWAVEFORMAT));
    hd = GlobalAlloc(GMEM_MOVEABLE | GMEM_SHARE | GMEM_ZEROINIT, 4);
    if (!f || !hd)
        return FALSE;
    _fmemcpy(f, &newfmt, sizeof newfmt);
    adopt(f, sizeof(PCMWAVEFORMAT), hd, 0);
    lstrcpy(gachFileName, gachUntitled);
    SetDirty(FALSE);
    if (ghwndApp) {
        SetTitle();
        ServerRenamed();
        UpdateDisplay(TRUE);
    }
    return TRUE;
}

static BOOL name_dialog(char *path, BOOL save)
{
    OPENFILENAME o;
    char filter[80], *p;
    lstrcpy(filter, LoadStr(IDS_FILTER));
    for (p = filter; *p; p++)
        if (*p == '#')
            *p = 0;
    _fmemset(&o, 0, sizeof o);
    o.lStructSize = sizeof o;
    o.hwndOwner = ghwndApp;
    o.lpstrFilter = filter;
    o.nFilterIndex = 1;
    o.lpstrFile = path;
    o.nMaxFile = 144;
    o.lpstrDefExt = "wav";
    o.Flags = save ? OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST :
              OFN_HIDEREADONLY | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    return save ? GetSaveFileName(&o) : GetOpenFileName(&o);
}

/** @brief A file opened as the document (name NULL: asked for).
 *  @return FALSE if it was not */
BOOL FileOpen(LPCSTR name)
{
    char path[144];
    OFSTRUCT of;
    HMMIO h;
    LPWAVEFORMAT f;
    UINT cb;
    HGLOBAL hd;
    long n;
    if (!name) {
        path[0] = 0;
        if (!name_dialog(path, FALSE))
            return FALSE;
        name = path;
    }
    if (OpenFile(name, &of, OF_EXIST) == HFILE_ERROR) {
        ErrorBox(IDS_ERRORREAD, name, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    h = mmioOpen(of.szPathName, NULL, MMIO_READ | MMIO_ALLOCBUF);
    if (!h) {
        ErrorBox(IDS_ERRORREAD, of.szPathName, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    if (!ReadWave(h, &f, &cb, &hd, &n)) {
        mmioClose(h, 0);
        ErrorBox(IDS_NOTWAVE, of.szPathName, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    mmioClose(h, 0);
    adopt(f, cb, hd, n);
    lstrcpy(gachFileName, of.szPathName);
    AnsiUpper(gachFileName);
    SetDirty(FALSE);
    if (ghwndApp) {
        SetTitle();
        ServerRenamed();
        UpdateDisplay(TRUE);
    }
    return TRUE;
}

/** @brief File > Save (as: Save As, also for an untitled sound); while
 *  embedded, Save updates the object. @return FALSE if not saved */
BOOL FileSave(BOOL as)
{
    char path[144];
    HMMIO h;
    OFSTRUCT of;
    if (gfEmbedded && !as) {
        ServerSaved();
        SetDirty(FALSE);
        return TRUE;
    }
    if (as || !lstrcmp(gachFileName, gachUntitled)) {
        lstrcpy(path, lstrcmp(gachFileName, gachUntitled) ? gachFileName : "");
        if (!name_dialog(path, TRUE))
            return FALSE;
        if (gfEmbedded && ErrorBox(IDS_UPDATEOBJ, NULL, MB_YESNO | MB_ICONQUESTION) == IDYES)
            ServerSaved();
    } else
        lstrcpy(path, gachFileName);
    OpenFile(path, &of, OF_PARSE);
    h = mmioOpen(of.szPathName, NULL, MMIO_CREATE | MMIO_WRITE | MMIO_ALLOCBUF);
    if (!h || !WriteWave(h)) {
        if (h)
            mmioClose(h, 0);
        ErrorBox(IDS_ERRORWRITE, of.szPathName, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    if (mmioClose(h, 0)) {
        ErrorBox(IDS_ERRORWRITE, of.szPathName, MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    lstrcpy(gachFileName, of.szPathName);
    AnsiUpper(gachFileName);
    if (gfEmbedded) {
        gfEmbedded = FALSE;
        ServerRevokeDoc();
        ServerRegisterDoc();
    }
    SetDirty(FALSE);
    SetTitle();
    ServerRenamed();
    return TRUE;
}

/** @brief File > Revert: the saved file again, after asking. */
BOOL FileRevert(void)
{
    char name[144];
    if (ErrorBox(IDS_REVERT, NULL, MB_YESNO | MB_ICONQUESTION) != IDYES)
        return FALSE;
    lstrcpy(name, gachFileName);
    StopWave();
    return FileOpen(name);
}

/** @brief A changed sound: saved, dropped or kept (Cancel) after asking.
 *  @return FALSE to keep it */
BOOL CheckDirty(void)
{
    int r;
    StopWave();
    if (!gfDirty || gfEmbedded)
        return TRUE;
    r = ErrorBox(IDS_SAVECHANGES, gachFileName, MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL)
        return FALSE;
    if (r == IDYES)
        return FileSave(FALSE);
    return TRUE;
}

void BeginEdit(void)
{
    SetDirty(TRUE);
}

void EndEdit(void)
{
    SetDirty(TRUE);
    if (ghwndApp)
        UpdateDisplay(TRUE);
}
