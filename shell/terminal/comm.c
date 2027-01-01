/**
 * @file comm.c
 * @brief w16 Terminal: the serial port, what is typed, function keys' texts,
 * the modem (ARCHITECTURE.md 15.38).
 */
#include "terminal.h"

#define RXQUEUE 4096
#define TXQUEUE 1024
static int cid = -1;
static TBYTE outq[2048];                /* what the driver had no room for yet */
static int nout;

/* ---- the port ---- */

BOOL comm_is_open(void) { return cid >= 0; }

/**
 * @brief The port set as the settings say.
 * @param binary for XMODEM: eight bits, nothing else, no flow control
 */
BOOL comm_mode(BOOL binary)
{
    DCB d;
    char s[32];
    int flow = trm[T_FLOW];
    if (cid < 0)
        return FALSE;
    if (GetCommState(cid, &d) < 0)
        return FALSE;
    wsprintf(s, "COM%d:1200,n,8,1", trm[T_PORT]);
    d.BaudRate = trm_word(trm, T_BAUD);
    d.ByteSize = (BYTE)(binary ? 8 : trm[T_DATABITS] - 0x16 + 5);
    d.Parity = (BYTE)(binary ? NOPARITY : trm[T_PARITY] - 0x29);
    d.StopBits = (BYTE)(binary ? ONESTOPBIT : trm[T_STOPBITS] - 0x1F);
    d.fBinary = TRUE;
    d.fParity = d.fPeChar = !binary && (trm[T_COMM] & 1);
    d.PeChar = '?';
    d.fNull = FALSE;
    d.fDtrflow = d.fOutxDsrFlow = FALSE;
    d.fOutX = d.fInX = !binary && flow == 0x33;
    d.fOutxCtsFlow = d.fRtsflow = !binary && flow == 0x34;
    d.fRtsDisable = d.fDtrDisable = FALSE;
    d.XonChar = 0x11;
    d.XoffChar = 0x13;
    d.XonLim = 256;
    d.XoffLim = 256;
    d.EofChar = 0x1A;
    d.EvtChar = 0;
    d.RlsTimeout = d.DsrTimeout = 0;
    d.CtsTimeout = (UINT)(!binary && flow == 0x34 ? 5 : 0);
    return SetCommState(&d) >= 0;
}

void comm_close(void)
{
    if (cid < 0)
        return;
    FlushComm(cid, 0);
    CloseComm(cid);
    cid = -1;
    nout = 0;
}

/** @brief Opens the port the settings name. @param tell a message when it
 * cannot be */
BOOL comm_open(BOOL tell)
{
    char s[8], t[160];
    comm_close();
    if (!trm[T_CONNECT])
        return TRUE;
    wsprintf(s, "COM%d", trm[T_PORT]);
    cid = OpenComm(s, RXQUEUE, TXQUEUE);
    if (cid >= 0) {
        if (!comm_mode(FALSE)) {
            comm_close();
        } else {
            EscapeCommFunction(cid, SETDTR);
            EscapeCommFunction(cid, SETRTS);
            SetCommEventMask(cid, EV_RLSD);
            /* (no EnableCommNotification: with it Windows 3.1 ends in 386
             * Enhanced mode as soon as something comes in) */
            return TRUE;
        }
    }
    if (tell) {
        wsprintf(t, "%s cannot be opened. Another program may be using it, or it is not there.\n\nChoose another connector with Communications on the Settings menu.", (LPSTR)s);
        say(t, MB_ICONEXCLAMATION);
    }
    return FALSE;
}

/** @brief What has come. @return how many bytes */
int comm_read(TBYTE *s, int n)
{
    COMSTAT st;
    int got, e;
    if (cid < 0)
        return 0;
    got = ReadComm(cid, s, n);
    if (got <= 0) {
        e = GetCommError(cid, &st);     /* (an error stops the port until it is asked for) */
        (void)e;
        got = -got;
    }
    return got;
}

/** @brief How many bytes can still be given to comm_send. */
int comm_room(void)
{
    return sizeof outq - nout;
}

/** @brief Gives the driver what it has room for. */
void comm_pump(void)
{
    COMSTAT st;
    int n, i;
    if (cid < 0 || !nout)
        return;
    GetCommError(cid, &st);
    n = TXQUEUE - 1 - (int)st.cbOutQue;
    if (n > nout)
        n = nout;
    if (n <= 0)
        return;
    n = WriteComm(cid, outq, n);
    if (n < 0) {
        GetCommError(cid, &st);
        n = -n;
    }
    nout -= n;
    for (i = 0; i < nout; i++)
        outq[i] = outq[i + n];
}

/** @brief Bytes to the other side, as they are. */
void comm_send(const TBYTE *s, int n)
{
    DWORD t0 = GetTickCount();
    if (cid < 0)
        return;
    while (n-- > 0) {
        while (nout == sizeof outq) {   /* (held up: not for ever) */
            comm_pump();
            if (GetTickCount() - t0 > 5000)
                return;
        }
        outq[nout++] = *s++;
    }
    comm_pump();
}

/** @brief The screen's answers. */
void em_reply(const char *s, int n)
{
    if (busy != BUSY_TEXTVIEW)
        comm_send((const TBYTE *)s, n);
}

/** @brief Holds the line in a break. @param units 117 milliseconds each */
void comm_break(int units)
{
    DWORD t0 = GetTickCount(), ms = (DWORD)units * 117;
    if (cid < 0)
        return;
    if (units > 2) {
        EscapeCommFunction(cid, CLRDTR);
        EscapeCommFunction(cid, CLRRTS);
    }
    SetCommBreak(cid);
    while (GetTickCount() - t0 < ms)
        ;
    ClearCommBreak(cid);
    EscapeCommFunction(cid, SETDTR);
    EscapeCommFunction(cid, SETRTS);
}

/** @brief Is there a carrier? The driver keeps the modem's lines 35 bytes
 * behind its event word (how programs of the time find out). */
BOOL comm_carrier(void)
{
    UINT FAR *ev = cid < 0 ? NULL : SetCommEventMask(cid, EV_RLSD);
    return ev && (((BYTE FAR *)ev)[35] & 0x80);
}

/* ---- what is typed ---- */

/** @brief Characters for the other side: on our screen too, when it does
 * not send them back. */
void type_bytes(const TBYTE *s, int n)
{
    comm_send(s, n);
    if (trm[T_ECHO])
        view_take(s, n);
}

/** @brief One character typed, or from a text. */
void type_char(int c)
{
    TBYTE b[3];
    int n = 1;
    if (c == 8 && trm[T_ECHO]) {
        b[0] = 8;
        comm_send(b, 1);
        view_take((const TBYTE *)"\b \b", 3);
        return;
    }
    b[0] = (TBYTE)em_national_out(trm_word(trm, T_COUNTRY), c);
    if (b[0] >= 0x80 && trm[T_TERM] & 0x40)
        AnsiToOemBuff((LPCSTR)b, (LPSTR)b, 1);
    if (c == 13 && (trm[T_CROUT] || em.newline))
        b[n++] = 10;
    type_bytes(b, n);
}

/** @brief ^M and the like made into characters. @return how many */
int unhat(const char *s, TBYTE *out, int room)
{
    int n = 0;
    for (; *s && n < room; s++) {
        if (*s == '^' && s[1]) {
            s++;
            if (*s == '^')
                out[n++] = '^';
            else if (*s == '~')
                out[n++] = 0x1E;
            else if (*s >= 'A' && *s <= '_' || *s >= 'a' && *s <= 'z')
                out[n++] = (TBYTE)(*s & 0x1F);
            else {
                out[n++] = '^';
                if (n < room)
                    out[n++] = (TBYTE)*s;
            }
        } else
            out[n++] = (TBYTE)*s;
    }
    return n;
}

/** @brief Two digits at most. */
static int number(const char **s, int def)
{
    int v = 0, k;
    for (k = 0; k < 2 && **s >= '0' && **s <= '9'; k++)
        v = v * 10 + *(*s)++ - '0';
    return k ? v : def;
}

/**
 * @brief A function key's text: characters, ^M and the like, and ^$ with
 * B (a break), C (dial), D (a delay), H (hang up), L (another level).
 */
void run_command(const char *s)
{
    char one[3];
    TBYTE b[4];
    int n, i;
    if (busy)
        return;
    set_busy(BUSY_SCRIPT);
    while (*s && busy == BUSY_SCRIPT) {
        if (s[0] == '^' && s[1] == '$' && s[2]) {
            n = s[2] & 0xDF;
            s += 3;
            switch (n) {
            case 'B': comm_break(number(&s, 2)); break;
            case 'C':
                set_busy(BUSY_NO);
                dial();
                set_busy(BUSY_SCRIPT);
                break;
            case 'D':
                if (!pause_ms(number(&s, 1) * 1000UL))
                    return;
                break;
            case 'H': hang_up(); break;
            case 'L':
                n = number(&s, 1);
                if (n >= 1 && n <= 4) {
                    level = n - 1;
                    keys_titles();
                }
                break;
            }
            continue;
        }
        one[0] = *s;
        one[1] = one[2] = 0;
        if (*s == '^' && s[1])
            one[1] = *++s;
        s++;
        n = unhat(one, b, sizeof b);
        for (i = 0; i < n; i++)
            type_char(b[i]);
    }
    if (busy == BUSY_SCRIPT)
        set_busy(BUSY_NO);
}

/* ---- the modem ---- */

/** @brief One of the modem's texts, with CR behind it when it says something. */
void modem_text(int which)
{
    TBYTE b[64];
    int n = unhat((char *)trm + T_MODEM + 32 * which, b, 60);
    if (n) {
        b[n++] = 13;
        comm_send(b, n);
    }
}

static int left;                        /* seconds to wait for it */
static DWORD since;
static BOOL connected, behind_lf;

/** @brief The number with what goes before and behind it. */
static void send_number(void)
{
    TBYTE b[PHONE_LEN + 80];
    char s[PHONE_LEN + 1];
    int n = unhat((char *)trm + T_MODEM + 32 * M_DIAL, b, 32);
    LPSTR p = trm_phone(trm, s);
    while (*p)
        b[n++] = *p++;
    n += unhat((char *)trm + T_MODEM + 32 * (M_DIAL + 1), b + n, 32);
    b[n++] = 13;
    comm_send(b, n);
    left = trm[T_TIMEOUT];
    since = GetTickCount();
    behind_lf = FALSE;
}

/** @brief What the modem says while dialing: a line that begins with C says
 * CONNECT. */
void dial_take(const TBYTE *s, int n)
{
    for (; n-- > 0; s++) {
        int c = *s & 0x7F;
        if (behind_lf && c == 'C')
            connected = TRUE;
        behind_lf = c == 10;
    }
}

static void beeps(int n)
{
    while (n-- > 0) {
        MessageBeep(0);
        pause_ms(200);
    }
}

/** @brief Dialing: ends with 1 when connected. */
BOOL FAR PASCAL __export DialDlg(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    char s[PHONE_LEN + 1];
    (void)lp;
    switch (msg) {
    case WM_INITDIALOG:
        center(dlg);
        SetDlgItemText(dlg, IDC_WHAT, trm_phone(trm, s));
        SetDlgItemInt(dlg, IDC_HOWMUCH, left, FALSE);
        SetTimer(dlg, 1, 100, NULL);
        return TRUE;
    case WM_TIMER:
        poll();
        if (trm[T_COMM] & 2)
            connected = comm_carrier();
        if (connected) {
            EndDialog(dlg, 1);
            return TRUE;
        }
        if (GetTickCount() - since >= 1000) {
            since += 1000;
            if (--left <= 0) {
                if (!trm[T_REDIAL]) {
                    EndDialog(dlg, 0);
                    return TRUE;
                }
                comm_send((const TBYTE *)"\r", 1);
                if (trm[T_SIGNAL])
                    MessageBeep(0);
                since = GetTickCount();
                while (GetTickCount() - since < 1000)
                    ;
                send_number();
            }
            SetDlgItemInt(dlg, IDC_HOWMUCH, left, FALSE);
        }
        return TRUE;
    case WM_COMMAND:
        if (wp == IDCANCEL || wp == IDOK) {
            comm_send((const TBYTE *)"\r", 1);      /* (that ends the call) */
            EndDialog(dlg, 0);
        }
        return TRUE;
    case WM_DESTROY:
        KillTimer(dlg, 1);
        break;
    }
    return FALSE;
}

/** @brief Phone, Dial. */
void dial(void)
{
    char s[PHONE_LEN + 1];
    if (busy)
        return;
    if (!*trm_phone(trm, s)) {
        settings_dialog(IDM_PHONE);
        if (!*trm_phone(trm, s))
            return;
    }
    if (cid < 0 && !comm_open(TRUE) || cid < 0)
        return;
    set_busy(BUSY_DIAL);
    connected = FALSE;
    modem_text(M_ORIGINATE);
    if (pause_ms(1000)) {
        connected = FALSE;
        send_number();
        if (run_dialog(IDD_DIAL, (FARPROC)DialDlg) == 1 && trm[T_SIGNAL])
            beeps(3);
    }
    if (busy == BUSY_DIAL)
        set_busy(BUSY_NO);
}

/** @brief Phone, Hangup: the sign that the modem is meant needs silence
 * around it. */
void hang_up(void)
{
    TBYTE b[32];
    int n, i, was = busy;
    if (cid < 0)
        return;
    set_busy(BUSY_SCRIPT);
    n = unhat((char *)trm + T_MODEM + 32 * M_HANGUP, b, sizeof b);
    if (pause_ms(1100)) {
        for (i = 0; i < n; i++) {
            comm_send(b + i, 1);
            if (!pause_ms(60))
                return;
        }
        if (!pause_ms(1100))
            return;
        modem_text(M_HANGUP + 1);
    }
    set_busy(was);
}
