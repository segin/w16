/**
 * @file play.c
 * @brief w16 Media Player: the device that is open. Every command to it, and what the window shows of it.
 *
 * Nothing is told of when it is done (no MCI_NOTIFY): the device is asked twice a second, every two seconds while
 * another window is active or the player is an icon (whose title tells the state, too). The order of the questions is 3.1's.
 */
#include "mplayer.h"

UINT player;
enum state now;
struct medium medium;
BOOL in_frames;

static UINT mode;               /* as the device last said, 0: ask for everything again */
static BOOL can_eject, no_pause;
static char medium_name[148];
static BOOL scrolling;          /* the user has hold of the position bar */
static UINT bar_pos;
static DWORD target;            /* where the bar's position is */
static BOOL was_playing;        /* before it began to seek */
static UINT track;              /* while the bar is held, in tracks; 0xFFFF: not asked yet */
static DWORD last_back;         /* when Page Up was last used */

/* ---- commands ---- */

/** @brief Sends one; an error is shown, but "not ready". @return the error */
static DWORD order(UINT msg, DWORD flags, LPVOID p)
{
    DWORD e = mciSendCommand(player, msg, flags, (DWORD)p);
    char b[200];
    if (LOWORD(e) && LOWORD(e) != MCIERR_DEVICE_NOT_READY) {
        if (LOWORD(e) == MCIERR_DEVICE_OPEN || LOWORD(e) == MCIERR_MUST_USE_SHAREABLE)
            say(text(TXT_INUSE));
        else {
            b[0] = 0;
            mciGetErrorString(e, b, sizeof b);
            say(b);
        }
    }
    return LOWORD(e);
}

/** @brief A number the device has. @return FALSE: it has none */
static BOOL status(DWORD item, DWORD more, DWORD of, DWORD *v)
{
    MCI_STATUS_PARMS p;
    p.dwCallback = 0;
    p.dwReturn = 0;
    p.dwItem = item;
    p.dwTrack = of;
    *v = 0;
    if (mciSendCommand(player, MCI_STATUS, MCI_STATUS_ITEM | more, (DWORD)(LPVOID)&p))
        return FALSE;
    *v = p.dwReturn;
    return TRUE;
}

static BOOL capability(DWORD item, DWORD *v)
{
    MCI_GETDEVCAPS_PARMS p;
    DWORD e;
    p.dwCallback = 0;
    p.dwReturn = 0;
    p.dwItem = item;
    e = mciSendCommand(player, MCI_GETDEVCAPS, MCI_GETDEVCAPS_ITEM, (DWORD)(LPVOID)&p);
    *v = e ? 0 : p.dwReturn;
    return !e;
}

static BOOL set_format(DWORD f)
{
    MCI_SET_PARMS p;
    p.dwCallback = 0;
    p.dwTimeFormat = f;
    p.dwAudio = 0;
    return !mciSendCommand(player, MCI_SET, MCI_SET_TIME_FORMAT, (DWORD)(LPVOID)&p);
}

/* ---- what is in it ---- */

static void forget_medium(void)
{
    if (medium.at)
        GlobalFree(medium.at);
    _fmemset(&medium, 0, sizeof medium);
}

/** @brief Asks for the medium's length and tracks, once it is ready. */
static void ask_medium_data(void)
{
    DWORD v, FAR *at;
    UINT i;
    forget_medium();
    medium.known = TRUE;
    capability(MCI_GETDEVCAPS_CAN_EJECT, &v);
    can_eject = v != 0;
    if (now == ST_NOTREADY || now == ST_OPEN || now == ST_NONE)
        return;
    if (!set_format(in_frames ? MCI_FORMAT_FRAMES : MCI_FORMAT_MILLISECONDS))
        return;
    status(MCI_STATUS_LENGTH, 0, 0, &medium.length);
    status(MCI_STATUS_NUMBER_OF_TRACKS, 0, 0, &v);
    medium.tracks = (UINT)v;
    if (!status(MCI_STATUS_POSITION, MCI_STATUS_START, 0, &medium.start))
        medium.tracks = 0;
    if (medium.tracks) {
        medium.first = status(MCI_STATUS_POSITION, MCI_TRACK, 0, &v) ? 0 : 1;
        medium.at = GlobalAlloc(GMEM_MOVEABLE, (DWORD)medium.tracks * sizeof(DWORD));
        at = medium.at ? (DWORD FAR *)GlobalLock(medium.at) : NULL;
        if (!at) {
            say(text(TXT_MEMORY));
            medium.tracks = 0;
        } else {
            for (i = 0; i < medium.tracks; i++) {
                status(MCI_STATUS_POSITION, MCI_TRACK, medium.first + i, &v);
                at[i] = v;
            }
            GlobalUnlock(medium.at);
        }
    }
    InvalidateRect(GetDlgItem(wnd, ID_SCALE), NULL, FALSE);
}

static DWORD track_start(UINT i)
{
    DWORD FAR *at = (DWORD FAR *)GlobalLock(medium.at), v = at ? at[i] : 0;
    GlobalUnlock(medium.at);
    return v;
}

/* ---- the window ---- */

static void enable(int id, BOOL on) { EnableWindow(GetDlgItem(wnd, id), on); }

/** @brief The button to go on with has the focus. With the door open Eject keeps it: the same key closes it again. */
void focus(void)
{
    int id = now == ST_NONE || now == ST_NOTREADY || now == ST_OPEN ? ID_BAR : now == ST_PLAYING ? no_pause ? ID_STOP : ID_PAUSE : ID_PLAY;
    if (window_active && !(now == ST_OPEN && GetFocus() == GetDlgItem(wnd, ID_EJECT)))
        SendMessage(wnd, WM_NEXTDLGCTL, (WPARAM)GetDlgItem(wnd, id), 1L);
}

static void buttons(void)
{
    BOOL moves = now == ST_PAUSED || now == ST_PLAYING || now == ST_SEEKING || now == ST_OTHER;
    enable(ID_PLAY, now == ST_STOPPED || now == ST_PAUSED || now == ST_SEEKING || now == ST_OTHER);
    enable(ID_PAUSE, moves && !no_pause);
    enable(ID_STOP, moves);
    enable(ID_EJECT, player && can_eject);
}

static void title(void)
{
    char b[260], word[40];
    if (!player)
        lstrcpy(b, app_name);
    else if (now == ST_NOTREADY)
        wsprintf(b, text(TXT_NOTREADY), (LPSTR)app_name, (LPSTR)medium_name);
    else {
        word[0] = 0;
        mciSendString("status zyzsmag mode", word, sizeof word, NULL);
        wsprintf(b, text(TXT_TITLE), (LPSTR)app_name, (LPSTR)medium_name, (LPSTR)word);
    }
    SetWindowText(wnd, b);
}

static enum state state_of(DWORD m)
{
    switch ((UINT)m) {
    case MCI_MODE_NOT_READY:
    case MCI_MODE_RECORD: return ST_NOTREADY;
    case MCI_MODE_STOP: return ST_STOPPED;
    case MCI_MODE_PLAY: return ST_PLAYING;
    case MCI_MODE_PAUSE: return ST_PAUSED;
    case MCI_MODE_OPEN: return ST_OPEN;
    case MCI_MODE_SEEK: return ST_SEEKING;
    }
    return ST_OTHER;
}

/** @brief Asks the device and shows what has changed. @param all everything is shown again */
void refresh(BOOL all)
{
    DWORD m, pos;
    enum state before = now;
    BOOL changed;
    if (!player) {
        now = ST_NONE;
        if (all || before != now) {
            title();
            buttons();
            focus();
            ShowWindow(GetDlgItem(wnd, ID_UNIT), SW_HIDE);
            SendDlgItemMessage(wnd, ID_BAR, BARM_SETPOS, bar_pos = 0, 0);
            InvalidateRect(GetDlgItem(wnd, ID_SCALE), NULL, FALSE);
        }
        return;
    }
    if (!medium.known)
        ask_medium_data();
    if (!status(MCI_STATUS_MODE, 0, 0, &m))
        m = MCI_MODE_NOT_READY;
    now = state_of(m);
    changed = (UINT)m != mode;
    if (changed || all) {
        HWND had = GetFocus();
        mode = (UINT)m;
        if (changed)
            title();
        buttons();
        /* (it stays where the user has it, but a button that is greyed has lost it) */
        if (changed || (had && !IsWindowEnabled(had)))
            focus();
        /* another medium may be in it: asked for at the next look */
        if (now != before && (now == ST_OPEN || before == ST_OPEN || before == ST_NOTREADY || before == ST_NONE)) {
            medium.known = FALSE;
            InvalidateRect(GetDlgItem(wnd, ID_SCALE), NULL, FALSE);
        }
    }
    if (now == ST_NOTREADY || now == ST_OPEN) {
        if (now == ST_OPEN && !scrolling)
            SendDlgItemMessage(wnd, ID_BAR, BARM_SETPOS, bar_pos = 0, 0);
        return;
    }
    status(MCI_STATUS_POSITION, 0, 0, &pos);
    if (!medium.length || scrolling)
        return;
    if (pos < medium.start)
        pos = medium.start;
    if (pos - medium.start > medium.length)
        pos = medium.start + medium.length;
    if (now == ST_SEEKING)
        pos = target;
    bar_pos = (UINT)mp_muldiv(pos - medium.start, BAR_RANGE, medium.length);
    SendDlgItemMessage(wnd, ID_BAR, BARM_SETPOS, bar_pos, 0);
    /* played to its end: back to the start */
    if (now != before && (now == ST_STOPPED || now == ST_PAUSED) && pos && pos - medium.start >= medium.length) {
        PostMessage(wnd, WM_HSCROLL, SB_THUMBPOSITION, MAKELONG(0, GetDlgItem(wnd, ID_BAR)));
        PostMessage(wnd, WM_HSCROLL, SB_ENDSCROLL, MAKELONG(0, GetDlgItem(wnd, ID_BAR)));
    }
}

/** @brief Starts asking, or stops: less often in the background and as an icon. */
void player_timer(void)
{
    KillTimer(wnd, 1);
    if (player)
        SetTimer(wnd, 1, window_active && !IsIconic(wnd) ? 500 : 2000, NULL);
}

/* ---- opening and closing ---- */

void player_close(void)
{
    if (!player)
        return;
    KillTimer(wnd, 1);
    mciSendCommand(player, MCI_CLOSE, 0, 0);
    player = 0;
    mode = 0;
    scrolling = FALSE;
    forget_medium();
    refresh(TRUE);
    check_device();
}

/**
 * @brief Opens a device in place of the one that is open.
 * @param type its name in [mci], NULL: found by the file's
 * @param file NULL: none @param name the device's, for the title
 */
BOOL player_open(LPCSTR type, LPCSTR file, LPCSTR name)
{
    MCI_OPEN_PARMS o;
    DWORD v;
    LPCSTR p, base;
    HCURSOR old;
    player_close();
    _fmemset(&o, 0, sizeof o);
    o.lpstrDeviceType = type;
    o.lpstrElementName = file;
    o.lpstrAlias = "zyzsmag";
    old = SetCursor(LoadCursor(NULL, IDC_WAIT));
    v = order(MCI_OPEN, (type ? MCI_OPEN_TYPE : 0L) | (file ? MCI_OPEN_ELEMENT : 0L) | MCI_OPEN_ALIAS, &o);
    SetCursor(old);
    if (v)
        return FALSE;
    player = o.wDeviceID;
    if (!capability(MCI_GETDEVCAPS_CAN_PLAY, &v) || !v) {
        player_close();
        say(text(TXT_CANTPLAY));
        return FALSE;
    }
    in_frames = !set_format(MCI_FORMAT_MILLISECONDS);
    if (in_frames && !set_format(MCI_FORMAT_FRAMES)) {
        player_close();
        say(text(TXT_NOFORMAT));
        return FALSE;
    }
    /* a file's name without its directory */
    for (base = p = file ? file : name; *p; p = AnsiNext(p))
        if (file && (*p == '\\' || *p == '/' || *p == ':'))
            base = p + 1;
    lstrcpyn(medium_name, base, sizeof medium_name);
    now = ST_NOTREADY;
    mode = 0;
    no_pause = FALSE;
    track = 0xFFFF;
    last_back = 0;
    ShowWindow(GetDlgItem(wnd, ID_UNIT), SW_SHOW);
    refresh(TRUE);
    check_device();
    player_timer();
    return TRUE;
}

/* ---- the buttons ---- */

static void simple(UINT msg)
{
    MCI_GENERIC_PARMS p;
    p.dwCallback = (DWORD)wnd;
    if (order(msg, 0, &p) == MCIERR_UNSUPPORTED_FUNCTION && msg == MCI_PAUSE)
        no_pause = TRUE;                /* (3.1 greys the button only when something else changes) */
    refresh(TRUE);
}

static void door(BOOL open)
{
    MCI_SET_PARMS p;
    _fmemset(&p, 0, sizeof p);
    p.dwCallback = (DWORD)wnd;
    order(MCI_SET, open ? MCI_SET_DOOR_OPEN : MCI_SET_DOOR_CLOSED, &p);
    refresh(TRUE);
}

void command(UINT id)
{
    if (!player)
        return;
    switch (id) {
    case ID_PLAY: simple(MCI_PLAY); break;
    case ID_PAUSE: simple(now == ST_PAUSED ? MCI_PLAY : MCI_PAUSE); break;
    case ID_STOP: simple(MCI_STOP); break;
    case ID_EJECT:
        if (now == ST_PLAYING || now == ST_PAUSED) {
            MCI_GENERIC_PARMS p;
            p.dwCallback = (DWORD)wnd;
            order(MCI_STOP, 0, &p);
        }
        door(now != ST_OPEN);
        break;
    }
}

/* ---- the position ---- */

static void go(DWORD to)
{
    BOOL playing = now == ST_PLAYING || (now == ST_SEEKING && was_playing);
    was_playing = playing;
    target = to;
    if (playing) {
        MCI_PLAY_PARMS p;
        p.dwCallback = (DWORD)wnd;
        p.dwFrom = to;
        p.dwTo = 0;
        order(MCI_PLAY, MCI_FROM, &p);
    } else {
        MCI_SEEK_PARMS p;
        p.dwCallback = (DWORD)wnd;
        p.dwTo = to;
        order(MCI_SEEK, MCI_TO, &p);
    }
    refresh(TRUE);
}

/** @brief To the next track, or the start of this one, a second time within three seconds of the one before. */
static void skip(BOOL forward)
{
    DWORD v, t = GetTickCount();
    if (track == 0xFFFF) {
        if (!medium.tracks || !status(MCI_STATUS_CURRENT_TRACK, 0, 0, &v)) {
            MessageBeep(0);
            return;
        }
        track = v < medium.first ? 0 : (UINT)v - medium.first;
    }
    if (forward) {
        if (track + 1 < medium.tracks)
            track++;
    } else {
        if (last_back && t - last_back < 3000 && track)
            track--;
        last_back = t ? t : 1;
    }
    if (track >= medium.tracks)
        track = medium.tracks - 1;
    target = track_start(track);
    bar_pos = target < medium.start ? 0 : (UINT)mp_muldiv(target - medium.start, BAR_RANGE, medium.length);
    if (bar_pos > BAR_RANGE)
        bar_pos = BAR_RANGE;
    scrolling = TRUE;
    SendDlgItemMessage(wnd, ID_BAR, BARM_SETPOS, bar_pos, 0);
}

/** @brief The position bar's messages: the device is told when the bar is let go. */
void scrolled(UINT code, UINT pos)
{
    int p = (int)bar_pos;
    if (!player || !medium.length)
        return;
    switch (code) {
    case SB_LINEUP: p -= BAR_RANGE / 128; break;
    case SB_LINEDOWN: p += BAR_RANGE / 128; break;
    case SB_PAGEUP:
    case SB_PAGEDOWN:
        if (show_tracks) {
            skip(code == SB_PAGEDOWN);
            return;
        }
        p += code == SB_PAGEUP ? -(BAR_RANGE / 16) : BAR_RANGE / 16;
        break;
    case SB_TOP: p = 0; break;
    case SB_BOTTOM: p = BAR_RANGE; break;
    case SB_THUMBTRACK:
        scrolling = TRUE;
        return;
    case SB_THUMBPOSITION: p = (int)pos; break;
    case SB_ENDSCROLL:
        if (scrolling) {
            scrolling = FALSE;
            track = 0xFFFF;
            go(target);
        }
        return;
    default: return;
    }
    if (p < 0) p = 0;
    if (p > BAR_RANGE) p = BAR_RANGE;
    scrolling = TRUE;
    bar_pos = p;
    target = medium.start + mp_muldiv(medium.length, p, BAR_RANGE);
    SendDlgItemMessage(wnd, ID_BAR, BARM_SETPOS, bar_pos, 0);
}
