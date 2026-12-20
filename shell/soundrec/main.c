/**
 * @file main.c
 * @brief w16 Sound Recorder: WinMain, the main dialog and its commands,
 *        the display (status, position, length, the position bar).
 *
 * As 3.1's: a modeless dialog of class "SoundRec" (180 x 80 dialog units,
 * menu AppMenu) is the main window; TranslateAccelerator, then
 * IsDialogMessage, run in the message loop; F1 in a menu or a dialog
 * opens Help (a message-filter hook). The command line: -Embedding or
 * /Embedding (started by OLE), and a file to open. WIN.INI [intl] sDecimal
 * is the decimal sign of the times ("0.52 sec."). Dropping a file on the
 * window opens and plays it.
 */
#include "soundrec.h"

HINSTANCE ghInst;
HWND ghwndApp;
LPWAVEFORMAT gpWaveFormat;
UINT gcbWaveFormat;
HGLOBAL ghWaveData;
char _huge *gpWaveData;
long glWaveSamples;
long glWavePosition;
BOOL gfDirty;
BOOL gfEmbedded;
BOOL gfCloseAtEndOfPlay;
char gachFileName[144];
char gachUntitled[32];
char gachApp[40];
char gchDecimal = '.';

static HACCEL haccel;
static HHOOK hhook;
static FARPROC hookproc;
static char strbuf[256];
static BOOL scrolling;

/** @brief A string resource (a static buffer, overwritten by the next). */
LPSTR LoadStr(UINT id)
{
    strbuf[0] = 0;
    LoadString(ghInst, id, strbuf, sizeof strbuf);
    return strbuf;
}

/** @brief A message box titled Sound Recorder.
 *  @param id the text's string (a %s for arg) @param arg its argument or
 *  NULL @param flags MB_* @return MessageBox's answer */
int ErrorBox(UINT id, LPCSTR arg, UINT flags)
{
    char fmt[256], msg[400];
    LoadString(ghInst, id, fmt, sizeof fmt);
    wsprintf(msg, fmt, arg ? arg : "");
    return MessageBox(ghwndApp, msg, gachApp, flags);
}

BOOL IsPCM(LPWAVEFORMAT f)
{
    PCMWAVEFORMAT FAR *p = (PCMWAVEFORMAT FAR *)f;
    return f && f->wFormatTag == WAVE_FORMAT_PCM && (f->nChannels == 1 || f->nChannels == 2) &&
           (p->wBitsPerSample == 8 || p->wBitsPerSample == 16);
}

long BytesToSamples(DWORD b)
{
    return gpWaveFormat && gpWaveFormat->nBlockAlign ? (long)(b / gpWaveFormat->nBlockAlign) : 0;
}

DWORD SamplesToBytes(long s)
{
    return gpWaveFormat ? (DWORD)s * gpWaveFormat->nBlockAlign : 0;
}

/** @brief a * b / c, the product in 64 bits (no C runtime).
 *  @return the quotient, truncated */
DWORD MulDiv32(DWORD a, DWORD b, DWORD c)
{
    DWORD hi = 0, lo = 0, q = 0, r = 0;
    int i;
    if (!c)
        return 0;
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

/** @brief "s.hh sec." for a number of samples, with WIN.INI's decimal
 *  sign. */
void FormatSeconds(char *buf, long samples)
{
    DWORD rate = gpWaveFormat ? gpWaveFormat->nSamplesPerSec : 0, hs;
    char fmt[32];
    hs = MulDiv32(samples > 0 ? samples : 0, 100, rate);
    LoadString(ghInst, IDS_SECFMT, fmt, sizeof fmt);
    wsprintf(buf, fmt, (int)(hs / 100), gchDecimal, (int)(hs % 100));
}

void SetDirty(BOOL dirty)
{
    gfDirty = dirty;
}

/** @brief The title: "Sound Recorder - FILE" (the file's name alone), or
 *  while embedded "Sound in DOCUMENT" (server.c). */
void SetTitle(void)
{
    char t[200];
    LPCSTR n = gachFileName, p;
    if (gfEmbedded)
        return;
    for (p = gachFileName; *p; p++)
        if (*p == '\\' || *p == ':')
            n = p + 1;
    wsprintf(t, "%s - %s", (LPSTR)gachApp, (LPSTR)n);
    SetWindowText(ghwndApp, t);
}

static void EnableButton(UINT id, BOOL on)
{
    HWND w = GetDlgItem(ghwndApp, id);
    if (IsWindowEnabled(w) != on) {
        /* the focus off a button being disabled (to the next one that is
           enabled, else the position bar) */
        if (!on && GetFocus() == w)
            SetFocus(GetDlgItem(ghwndApp, ID_CURPOSSB));
        EnableWindow(w, on);
    }
}

/** @brief The status, position, length, wave display, position bar and
 *  buttons from the document's state. @param all also the length */
void UpdateDisplay(BOOL all)
{
    char b[120], fmt[80];
    BOOL busy = ghWaveOut || ghWaveIn;
    long pos;
    if (!ghwndApp)
        return;
    PollPosition();
    pos = glWavePosition;
    if (ghWaveIn) {
        long max = 0;
        char t[32];
        LoadString(ghInst, IDS_RECORDING, fmt, sizeof fmt);
        if (gpWaveFormat && gpWaveFormat->nSamplesPerSec)
            max = (long)(GlobalSize(ghWaveData) / (gpWaveFormat->nBlockAlign ? gpWaveFormat->nBlockAlign : 1));
        FormatSeconds(t, max);
        {
            DWORD hs = gpWaveFormat ? MulDiv32(max, 100, gpWaveFormat->nSamplesPerSec) : 0;
            wsprintf(b, fmt, (int)(hs / 100), gchDecimal, (int)(hs % 100));
        }
    } else
        lstrcpy(b, LoadStr(ghWaveOut ? IDS_PLAYING : IDS_STOPPED));
    SetDlgItemText(ghwndApp, ID_STATUSTXT, b);
    FormatSeconds(b, pos);
    SetDlgItemText(ghwndApp, ID_CURPOSTXT, b);
    if (all || busy) {
        FormatSeconds(b, glWaveSamples);
        SetDlgItemText(ghwndApp, ID_FILELENTXT, b);
    }
    if (!scrolling)
        SetScrollPos(GetDlgItem(ghwndApp, ID_CURPOSSB), SB_CTL,
                     (int)MulDiv32(pos, 10000, glWaveSamples), TRUE);
    WaveDisplayChanged(GetDlgItem(ghwndApp, ID_WAVEDISPLAY));
    EnableButton(ID_REWINDBTN, !ghWaveIn && pos > 0);
    EnableButton(ID_FORWARDBTN, !ghWaveIn && pos < glWaveSamples);
    EnableButton(ID_PLAYBTN, !busy && glWaveSamples > 0 && CanPlay());
    EnableButton(ID_STOPBTN, busy);
    EnableButton(ID_RECORDBTN, !busy && CanRecord());
}

/* ---- the position bar ---- */

static void SetPosition(long pos)
{
    if (pos < 0)
        pos = 0;
    if (pos > glWaveSamples)
        pos = glWaveSamples;
    PauseWave(TRUE);
    glWavePosition = pos;
    UpdateDisplay(FALSE);
}

static void OnScroll(UINT code, int thumb)
{
    long rate = gpWaveFormat ? (long)gpWaveFormat->nSamplesPerSec : 0;
    switch (code) {
    case SB_LINEUP: SetPosition(glWavePosition - rate / 10); break;
    case SB_LINEDOWN: SetPosition(glWavePosition + rate / 10); break;
    case SB_PAGEUP: SetPosition(glWavePosition - rate); break;
    case SB_PAGEDOWN: SetPosition(glWavePosition + rate); break;
    case SB_THUMBTRACK:
    case SB_THUMBPOSITION:
        scrolling = code == SB_THUMBTRACK;
        SetPosition((long)MulDiv32(glWaveSamples, thumb, 10000));
        if (code == SB_THUMBTRACK)
            SetScrollPos(GetDlgItem(ghwndApp, ID_CURPOSSB), SB_CTL, thumb, TRUE);
        break;
    case SB_TOP: SetPosition(0); break;
    case SB_BOTTOM: SetPosition(glWaveSamples); break;
    case SB_ENDSCROLL:
        scrolling = FALSE;
        PauseWave(FALSE);
        UpdateDisplay(FALSE);
        break;
    }
}

/* ---- menus ---- */

static void InitMenu(HMENU m)
{
    BOOL pcm = glWaveSamples == 0 || IsPCM(gpWaveFormat);
    BOOL clip = IsClipboardFormatAvailable(CF_WAVE);
    UINT i;
    EnableMenuItem(m, IDM_INSERTFILE, pcm ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_MIXWITHFILE, pcm ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_PASTE_INSERT, pcm && clip ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_PASTE_MIX, pcm && clip ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_DELETEBEFORE, glWavePosition > 0 ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_DELETEAFTER, glWavePosition < glWaveSamples ? MF_ENABLED : MF_GRAYED);
    for (i = IDM_INCREASEVOLUME; i <= IDM_REVERSE; i++)
        EnableMenuItem(m, i, IsPCM(gpWaveFormat) ? MF_ENABLED : MF_GRAYED);
    EnableMenuItem(m, IDM_REVERT, lstrcmp(gachFileName, gachUntitled) && gfDirty && !gfEmbedded ?
                   MF_ENABLED : MF_GRAYED);
}

static void Help(UINT cmd, DWORD data)
{
    char f[32];
    LoadString(ghInst, IDS_HELPFILE, f, sizeof f);
    WinHelp(ghwndApp, f, cmd, data);
}

static void About(void)
{
    char b[80], fmt[40];
    PCMWAVEFORMAT FAR *p = (PCMWAVEFORMAT FAR *)gpWaveFormat;
    DWORD r = gpWaveFormat ? gpWaveFormat->nSamplesPerSec : 0;
    b[0] = 0;
    if (gpWaveFormat && IsPCM(gpWaveFormat)) {
        LoadString(ghInst, IDS_FMTABOUT, fmt, sizeof fmt);
        wsprintf(b, fmt, LoadStr(gpWaveFormat->nChannels == 2 ? IDS_STEREO : IDS_MONO), (int)(r / 1000),
                 gchDecimal, (int)(r % 1000), p->wBitsPerSample);
    }
    ShellAbout(ghwndApp, gachApp, b, LoadIcon(ghInst, MAKEINTRESOURCE(IDI_SOUNDREC)));
}

/** @brief A menu command or a button. */
static void OnCommand(UINT id)
{
    if (id >= IDM_NEW && id <= IDM_NEW + 28) {
        if (CheckDirty())
            FileNew(id - IDM_NEW, TRUE);
        return;
    }
    switch (id) {
    case IDM_OPEN:
        if (CheckDirty())
            FileOpen(NULL);
        break;
    case IDM_SAVE: FileSave(FALSE); break;
    case IDM_SAVEAS: FileSave(TRUE); break;
    case IDM_REVERT: FileRevert(); break;
    case IDM_EXIT: PostMessage(ghwndApp, WM_CLOSE, 0, 0); break;
    case IDM_COPY: CopyToClipboard(); break;
    case IDM_PASTE_INSERT: InsertOrMix(FALSE, TRUE); break;
    case IDM_PASTE_MIX: InsertOrMix(TRUE, TRUE); break;
    case IDM_INSERTFILE: InsertOrMix(FALSE, FALSE); break;
    case IDM_MIXWITHFILE: InsertOrMix(TRUE, FALSE); break;
    case IDM_DELETEBEFORE: DeleteBefore(); break;
    case IDM_DELETEAFTER: DeleteAfter(); break;
    case IDM_INCREASEVOLUME:
    case IDM_DECREASEVOLUME:
    case IDM_INCREASESPEED:
    case IDM_DECREASESPEED:
    case IDM_ADDECHO:
    case IDM_REVERSE:
        Effect(id);
        break;
    case IDM_INDEX: Help(HELP_INDEX, 0); break;
    case IDM_SEARCH: Help(HELP_PARTIALKEY, (DWORD)(LPSTR)""); break;
    case IDM_HELPONHELP: Help(HELP_HELPONHELP, 0); break;
    case IDM_ABOUT: About(); break;
    case ID_REWINDBTN:
        PauseWave(TRUE);
        glWavePosition = 0;
        PauseWave(FALSE);
        UpdateDisplay(FALSE);
        break;
    case ID_FORWARDBTN:
        PauseWave(TRUE);
        glWavePosition = glWaveSamples;
        PauseWave(FALSE);
        UpdateDisplay(FALSE);
        break;
    case ID_PLAYBTN:
        if (ghWaveOut || ghWaveIn)
            break;
        if (glWavePosition >= glWaveSamples)
            glWavePosition = 0;
        PlayWave();
        UpdateDisplay(FALSE);
        break;
    case ID_STOPBTN:
    case IDCANCEL:
        StopWave();
        UpdateDisplay(FALSE);
        break;
    case ID_RECORDBTN:
        if (ghWaveOut || ghWaveIn)
            break;
        gfCloseAtEndOfPlay = FALSE;
        RecordWave();
        UpdateDisplay(TRUE);
        break;
    }
}

/** @brief The International settings: the decimal sign. */
static void ReadIntl(void)
{
    char b[4];
    GetProfileString("intl", "sDecimal", ".", b, sizeof b);
    gchDecimal = b[0] ? b[0] : '.';
}

/** @brief Opens a dropped file and plays it. */
static void OnDrop(HDROP h)
{
    char name[144];
    DragQueryFile(h, 0, name, sizeof name);
    DragFinish(h);
    if (!CheckDirty())
        return;
    if (FileOpen(name)) {
        SetActiveWindow(ghwndApp);
        gfCloseAtEndOfPlay = FALSE;
        ServerRegisterDoc();
        PostMessage(ghwndApp, WM_COMMAND, ID_PLAYBTN, 0);
    }
}

/** @brief The main dialog's procedure. */
BOOL FAR PASCAL __export SoundRecDlgProc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_INITDIALOG: {
        HMENU m;
        ghwndApp = w;
        m = GetMenu(w);
        /* Edit's Paste Insert and Paste Mix: taken off the menu, their
           keys still work (3.1's) */
        DeleteMenu(m, IDM_PASTE_INSERT, MF_BYCOMMAND);
        DeleteMenu(m, IDM_PASTE_MIX, MF_BYCOMMAND);
        {
            /* the position bar as high as a standard one (3.1's: 17
               pixels on VGA, its dialog units notwithstanding) */
            HWND sb = GetDlgItem(w, ID_CURPOSSB);
            RECT r;
            GetWindowRect(sb, &r);
            SetWindowPos(sb, NULL, 0, 0, r.right - r.left, GetSystemMetrics(SM_CYHSCROLL),
                         SWP_NOMOVE | SWP_NOZORDER);
            SetScrollRange(sb, SB_CTL, 0, 10000, FALSE);
        }
        DragAcceptFiles(w, TRUE);
        return TRUE;
    }
    case WM_CTLCOLOR:
        /* the dialog's background in button face (3.1's: tests/mmsystem/
           mprog.sh srec), not the window colour */
        if (HIWORD(lp) == CTLCOLOR_DLG) {
            static HBRUSH face;
            if (!face)
                face = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
            SetBkColor((HDC)wp, GetSysColor(COLOR_BTNFACE));
            return (BOOL)face;
        }
        return FALSE;
    case WM_SYSCOLORCHANGE:
        InvalidateRect(w, NULL, TRUE);
        return FALSE;
    case WM_COMMAND:
        OnCommand(wp);
        return TRUE;
    case WM_HSCROLL:
        OnScroll(wp, LOWORD(lp));
        return TRUE;
    case WM_INITMENU:
        InitMenu((HMENU)wp);
        return TRUE;
    case WM_TIMER:
        UpdateDisplay(FALSE);
        return TRUE;
    case MM_WOM_DONE:
        WaveDone(TRUE, (LPWAVEHDR)lp);
        return TRUE;
    case MM_WIM_DATA:
        WaveDone(FALSE, (LPWAVEHDR)lp);
        return TRUE;
    case WM_DROPFILES:
        OnDrop((HDROP)wp);
        return TRUE;
    case WM_WININICHANGE:
        if (!lp || !lstrcmpi((LPCSTR)lp, "intl")) {
            ReadIntl();
            UpdateDisplay(TRUE);
        }
        return TRUE;
    case WM_RENDERFORMAT:
        SetClipboardData(wp, RenderFormat(wp));
        return TRUE;
    case WM_RENDERALLFORMATS:
        RenderAll();
        return TRUE;
    case WM_DESTROYCLIPBOARD:
        gfClipboard = FALSE;
        return TRUE;
    case WM_SR_KILL:
        DestroyWindow(w);
        return TRUE;
    case WM_CLOSE:
        StopWave();
        if (!gfEmbedded && !CheckDirty())
            return TRUE;
        if (gfEmbedded && gfDirty)
            ServerSaved();
        ServerEnd();
        DestroyWindow(w);
        return TRUE;
    case WM_QUERYENDSESSION:
        StopWave();
        SetWindowLong(w, DWL_MSGRESULT, gfEmbedded || CheckDirty());
        return TRUE;
    case WM_DESTROY:
        StopWave();
        if (gfClipboard)
            RenderAll();
        Help(HELP_QUIT, 0);
        DragAcceptFiles(w, FALSE);
        FreeWave();
        PostQuitMessage(0);
        return TRUE;
    }
    return FALSE;
}

/** @brief F1 in a menu or a dialog box: Help's contents. */
LRESULT FAR PASCAL __export HelpMsgFilter(int code, WPARAM wp, LPARAM lp)
{
    MSG FAR *m = (MSG FAR *)lp;
    if (code >= 0 && m->message == WM_KEYDOWN && m->wParam == VK_F1) {
        PostMessage(ghwndApp, WM_COMMAND, IDM_INDEX, 0);
        return 1;
    }
    return CallNextHookEx(hhook, code, wp, lp);
}

/** @brief The command line: -Embedding or /Embedding, then a file. */
static void ProcessCmdLine(LPSTR cmd)
{
    char tok[100], emb[16];
    LoadString(ghInst, IDS_EMBEDDING, emb, sizeof emb);
    while (*cmd) {
        int n = 0;
        while (*cmd == ' ')
            cmd++;
        if (!*cmd)
            break;
        while (*cmd && *cmd != ' ' && n < (int)sizeof tok - 1)
            tok[n++] = *cmd++;
        while (*cmd && *cmd != ' ')
            cmd++;
        tok[n] = 0;
        if (tok[0] == '-' || tok[0] == '/') {
            if (!lstrcmpi(tok + 1, emb))
                gfEmbedded = TRUE;
        } else if (FileOpen(tok))
            gfEmbedded = FALSE;
    }
}

/** @brief The program. */
int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    MSG m;
    FARPROC dlg;
    ghInst = inst;
    SetMessageQueue(24);
    LoadString(inst, IDS_APPTITLE, gachApp, sizeof gachApp);
    LoadString(inst, IDS_UNTITLED, gachUntitled, sizeof gachUntitled);
    lstrcpy(gachFileName, gachUntitled);
    ReadIntl();
    if (!prev) {
        WNDCLASS wc;
        _fmemset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = DefDlgProc;
        wc.cbWndExtra = DLGWINDOWEXTRA;
        wc.hInstance = inst;
        wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(IDI_SOUNDREC));
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = "SoundRec";
        if (!RegisterClass(&wc) || !RegisterControls(inst))
            return 0;
    }
    haccel = LoadAccelerators(inst, IDA_SOUNDREC);
    hookproc = MakeProcInstance((FARPROC)HelpMsgFilter, inst);
    hhook = SetWindowsHookEx(WH_MSGFILTER, (HOOKPROC)hookproc, inst, GetCurrentTask());
    dlg = MakeProcInstance((FARPROC)SoundRecDlgProc, inst);
    if (!CreateDialogParam(inst, MAKEINTRESOURCE(IDD_SOUNDREC), NULL, (DLGPROC)dlg, 0))
        return 0;
    FileNew(0, FALSE);
    ServerInit();
    ProcessCmdLine(cmd);
    if (!gfEmbedded)
        ServerRegisterDoc();
    SetTitle();
    UpdateDisplay(TRUE);
    if (!gfEmbedded) {
        HWND f;
        ShowWindow(ghwndApp, show);
        if (!waveInGetNumDevs() && !waveOutGetNumDevs())
            ErrorBox(IDS_NODEVICE, NULL, MB_OK | MB_ICONEXCLAMATION);
        f = GetDlgItem(ghwndApp, glWaveSamples == 0 ? ID_RECORDBTN : ID_PLAYBTN);
        if (!IsWindowEnabled(f))
            f = GetDlgItem(ghwndApp, ID_CURPOSSB);
        SendMessage(ghwndApp, WM_NEXTDLGCTL, (WPARAM)f, 1L);
    }
    while (GetMessage(&m, NULL, 0, 0)) {
        if (ghwndApp && TranslateAccelerator(ghwndApp, haccel, &m))
            continue;
        if (ghwndApp && IsDialogMessage(ghwndApp, &m))
            continue;
        TranslateMessage(&m);
        DispatchMessage(&m);
    }
    UnhookWindowsHookEx(hhook);
    return m.wParam;
}
