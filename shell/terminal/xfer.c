/**
 * @file xfer.c
 * @brief w16 Terminal: text files sent, received and shown, pasting, and
 * the binary transfers' frame (ARCHITECTURE.md 15.38).
 */
#include "terminal.h"
#include <commdlg.h>

static HFILE hf = HFILE_ERROR;
static char name[128];
BOOL paused;
static BOOL sending;
static DWORD done, told;
static DWORD t0;

/* ---- the file dialogs ---- */

static int *boxes3;

/** @brief COMMDLG's dialog with boxes of ours: two or three. */
UINT FAR PASCAL __export FileHook(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    int i;
    (void)lp;
    if (msg == WM_INITDIALOG)
        for (i = 0; i < 3; i++)
            CheckDlgButton(dlg, IDC_LF_ADD + i, boxes3[i]);
    else if (msg == WM_COMMAND && (wp == IDC_LF_ADD || wp == IDC_LF_STRIP) && !GetDlgItem(dlg, IDC_TABLE)) {
        if (IsDlgButtonChecked(dlg, wp))        /* one or the other */
            CheckDlgButton(dlg, wp == IDC_LF_ADD ? IDC_LF_STRIP : IDC_LF_ADD, 0);
    } else if (msg == WM_COMMAND && wp == IDOK)
        for (i = 0; i < 3; i++)
            boxes3[i] = GetDlgItem(dlg, IDC_LF_ADD + i) && IsDlgButtonChecked(dlg, IDC_LF_ADD + i);
    return 0;
}

/**
 * @brief Asks for a file.
 * @param id a dialog with boxes, or 0
 * @param file receives the name, 128 bytes
 * @param boxes the three boxes, as they are and will be
 */
BOOL file_dialog(BOOL save, int id, char *file, LPCSTR title, LPCSTR filter, LPCSTR ext, int *boxes)
{
    OPENFILENAME o;
    FARPROC p = MakeProcInstance((FARPROC)FileHook, hinst);
    BOOL ok;
    boxes3 = boxes;
    mem_zero(&o, sizeof o);
    o.lStructSize = sizeof o;
    o.hwndOwner = hwndMain;
    o.hInstance = hinst;
    o.lpstrFilter = filter;
    o.nFilterIndex = 1;
    o.lpstrFile = file;
    o.nMaxFile = 128;
    o.lpstrTitle = title;
    o.lpstrDefExt = ext;
    o.Flags = OFN_HIDEREADONLY | (save ? OFN_PATHMUSTEXIST | OFN_NOREADONLYRETURN : OFN_FILEMUSTEXIST);
    if (id) {
        o.Flags |= OFN_ENABLETEMPLATE | OFN_ENABLEHOOK;
        o.lpTemplateName = MAKEINTRESOURCE(id);
        o.lpfnHook = (UINT (CALLBACK *)(HWND, UINT, WPARAM, LPARAM))p;
    }
    ok = save ? GetSaveFileName(&o) : GetOpenFileName(&o);
    FreeProcInstance(p);
    return ok;
}

/* ---- the bar ---- */

static char *base_name(void)
{
    LPSTR p = name;
    char *b = name;
    for (; *p; p = AnsiNext(p))
        if (*p == '\\' || *p == ':')
            b = name + (int)(p - (LPSTR)name) + 1;
    return b;
}

static void tell(BOOL now)
{
    char s[40];
    if (!now && GetTickCount() - told < 250)
        return;
    told = GetTickCount();
    wsprintf(s, "Bytes: %lu", done);
    SetDlgItemText(hwndStat, IDC_HOWMUCH, s);
    s[0] = 0;
    if (busy == BUSY_BINARY)
        wsprintf(s, "Retries: %d", px.retries);
    SetDlgItemText(hwndStat, IDC_ERRORS, s);
}

static void begin(int what)
{
    t0 = told = GetTickCount();
    done = 0;
    paused = FALSE;
    SetDlgItemText(hwndStat, IDC_WHAT, base_name());
    SetDlgItemText(hwndStat, IDC_PAUSE, "Pause");
    ShowWindow(GetDlgItem(hwndStat, IDC_PAUSE), what == BUSY_BINARY ? SW_HIDE : SW_SHOW);
    set_busy(what);
    tell(TRUE);
}

static void finish(void)
{
    if (hf != HFILE_ERROR)
        _lclose(hf);
    hf = HFILE_ERROR;
    set_busy(BUSY_NO);
}

static BOOL open_it(BOOL write, BOOL add)
{
    char s[200];
    hf = !write ? _lopen(name, OF_READ | OF_SHARE_DENY_WRITE) : add ? _lopen(name, OF_READWRITE) : HFILE_ERROR;
    if (write && hf == HFILE_ERROR)
        hf = _lcreat(name, 0);
    if (hf == HFILE_ERROR) {
        wsprintf(s, write ? "%s cannot be written." : "%s cannot be opened.", (LPSTR)name);
        say(s, MB_ICONEXCLAMATION);
        return FALSE;
    }
    if (add)
        _llseek(hf, 0, 2);
    return TRUE;
}

/* ---- text out: a file to the line, or to the screen; or the clipboard ---- */

static HGLOBAL hclip;
static DWORD at, all;
static char rb[256];                    /* read ahead */
static int nrb, irb;
static TBYTE tl[260];                   /* the line going out */
static int ntl, itl, over;              /* its length and place; what it holds back (word wrap) */
static BOOL ended, cr_last;
static int lf_add, lf_strip;
static DWORD next;                      /* not before then */
static int expect;                      /* the echo waited for, -1 none */
static TBYTE prompt[24];
static int nprompt, iprompt;            /* the text waited for */

/** @brief The next character of the source, -1 at its end. */
static int get(void)
{
    if (busy == BUSY_PASTE) {
        BYTE FAR *p;
        int c;
        if (at >= all)
            return -1;
        p = (BYTE FAR *)GlobalLock(hclip);
        c = p[(UINT)at++];
        GlobalUnlock(hclip);
        return c ? c : -1;
    }
    if (irb == nrb) {
        nrb = _lread(hf, rb, sizeof rb);
        irb = 0;
        if (nrb <= 0) {
            nrb = 0;
            return -1;
        }
    }
    done++;
    return (BYTE)rb[irb++];
}

/** @brief The next line made ready: its end, and where it is to be broken. */
static void next_line(void)
{
    int c, col = trm[T_WORDWRAP] && sending ? trm[T_WRAPCOL] : 0, i;
    BOOL whole = FALSE;
    for (i = 0; i < over; i++)          /* what the last one held back */
        tl[i] = tl[ntl + i];
    ntl = over;
    over = itl = 0;
    while (ntl < 250) {
        c = get();
        if (c < 0) {
            ended = TRUE;
            break;
        }
        if (c == 10) {
            BOOL after = cr_last;
            cr_last = FALSE;
            if (after && (lf_strip || lf_add))
                continue;
            tl[ntl++] = 10;
            whole = TRUE;
            break;
        }
        if (c == 0x1A && busy != BUSY_PASTE) {
            ended = TRUE;
            break;
        }
        cr_last = c == 13;
        tl[ntl++] = (TBYTE)c;
        if (c == 13) {
            if (lf_add)
                tl[ntl++] = 10;
            whole = TRUE;
            break;
        }
        if (col > 1 && ntl > col) {     /* broken at the last blank */
            for (i = ntl - 1; i > 0 && tl[i] != ' '; i--)
                ;
            if (i > 0) {
                over = ntl - i - 1;
                tl[i] = 13;             /* (in the blank's place) */
                ntl = i + 1;
                whole = TRUE;
                break;
            }
        }
    }
    (void)whole;
}

/** @brief As much as may go out now. */
static void text_step(void)
{
    int how = trm[T_TEXTFLOW], n = 0;
    BOOL end;
    while (!paused && n < 256) {
        if (itl == ntl) {
            if (ended && !over) {
                if (busy == BUSY_PASTE) {
                    GlobalFree(hclip);
                    hclip = 0;
                }
                finish();
                return;
            }
            next_line();
            continue;
        }
        if (busy == BUSY_TEXTVIEW) {
            view_take(tl + itl, ntl - itl);
            n += ntl - itl;
            itl = ntl;
            continue;
        }
        if (comm_is_open() && comm_room() < 64 || expect >= 0 || iprompt < nprompt || GetTickCount() < next)
            break;
        end = tl[itl] == 13;
        if (how == 0x0C && trm[T_CHARMODE] == 0x16 && comm_is_open() && tl[itl] >= 32)
            expect = tl[itl];
        if (busy == BUSY_PASTE) {       /* (as if typed) */
            type_char(tl[itl++]);
            if (end && itl < ntl && tl[itl] == 10)
                itl++;
        } else
            type_bytes(tl + itl++, 1);
        n++;
        if (how == 0x0C && trm[T_CHARMODE] == 0x15)
            next = GetTickCount() + trm[T_CHARDELAY] * 100UL;
        else if (how == 0x0D && itl == ntl) {
            if (trm[T_LINEMODE] == 0x1F)
                next = GetTickCount() + trm[T_LINEDELAY] * 100UL;
            else if (comm_is_open()) {
                nprompt = unhat((char *)trm + T_PROMPT, prompt, sizeof prompt);
                iprompt = 0;
            }
        }
    }
    tell(FALSE);
}

static void text_out(int what)
{
    nrb = irb = ntl = itl = over = 0;
    ended = cr_last = FALSE;
    next = 0;
    expect = -1;
    nprompt = iprompt = 0;
    sending = what != BUSY_TEXTVIEW;
    if (what == BUSY_PASTE)
        lstrcpy(name, "");
    begin(what);
}

/** @brief Transfers, Send Text File and View Text File. */
void text_send(BOOL view)
{
    static int send_boxes[3] = { 0, 1, 0 }, view_boxes[3];
    int *b = view ? view_boxes : send_boxes;
    lstrcpy(name, "*.TXT");
    if (!file_dialog(FALSE, IDD_FILESEND, name, view ? "View Text File" : "Send Text File",
                     "Text files(*.TXT)\0*.TXT\0All files(*.*)\0*.*\0", "TXT", b) || !open_it(FALSE, FALSE))
        return;
    lf_add = b[0];
    lf_strip = b[1];
    text_out(view ? BUSY_TEXTVIEW : BUSY_TEXTSEND);
}

/** @brief Edit, Paste. */
void text_paste(void)
{
    HGLOBAL h;
    LPSTR p, q;
    if (!OpenClipboard(hwndMain))
        return;
    h = GetClipboardData(CF_TEXT);
    all = h ? GlobalSize(h) : 0;
    if (all > 65000)                    /* (a segment's) */
        all = 65000;
    hclip = all ? GlobalAlloc(GMEM_MOVEABLE, all) : 0;
    if (hclip) {
        p = GlobalLock(h);
        q = GlobalLock(hclip);
        hmemcpy(q, p, all);
        GlobalUnlock(h);
        GlobalUnlock(hclip);
    }
    CloseClipboard();
    if (!hclip)
        return;
    at = 0;
    lf_add = 0;
    lf_strip = 1;
    text_out(BUSY_PASTE);
}

/* ---- text in ---- */

static int keep_controls, table;
static TBYTE in[256];                   /* the line coming in */
static int nin;

/** @brief The line written, its blanks made into tabs when it is a table. */
static BOOL put_line(void)
{
    static TBYTE o[300];
    int i, n = 0, run = 0;
    if (!table) {
        i = nin;
        nin = 0;
        done += i;
        return (int)_lwrite(hf, (LPCSTR)in, i) == i;
    }
    for (i = 0; i < nin; i++) {
        if (in[i] == ' ') {
            run++;
            continue;
        }
        if (in[i] == 9) {               /* (blanks around it go) */
            run = 0;
            o[n++] = 9;
            continue;
        }
        if (in[i] >= 32) {
            if (n ? run >= 2 : run >= 3)
                o[n++] = 9;
            else if (run && n && o[n - 1] != 9)
                o[n++] = ' ';
        }
        run = 0;
        o[n++] = in[i];
    }
    nin = 0;
    done += n;
    return (int)_lwrite(hf, (LPCSTR)o, n) == n;
}

/** @brief What came while a text file is received (not while paused). */
static void receive(const TBYTE *s, int n)
{
    for (; n > 0; n--, s++) {
        int c = *s;
        if (!keep_controls) {
            if (c == 8 || c == 127) {
                if (nin)
                    nin--;
                continue;
            }
            if (c < 32 && c != 9 && c != 10 && c != 12 && c != 13)
                continue;
        }
        in[nin++] = (TBYTE)c;
        if ((c == 10 || nin == sizeof in) && !put_line()) {
            finish();
            say("The file cannot be written. The disk may be full.", MB_ICONEXCLAMATION);
            return;
        }
    }
    tell(FALSE);
}

/** @brief Transfers, Receive Text File. */
void text_receive(void)
{
    static int b[3];
    name[0] = 0;
    if (!file_dialog(TRUE, IDD_FILERECV, name, "Receive Text File",
                     "Text files(*.TXT)\0*.TXT\0All files(*.*)\0*.*\0", "TXT", b))
        return;
    if (!b[0]) {
        OFSTRUCT of;
        char q[200];
        if (OpenFile(name, &of, OF_EXIST) != HFILE_ERROR) {
            wsprintf(q, "%s is there already. Replace it?", (LPSTR)name);
            if (MessageBox(hwndMain, q, szApp, MB_YESNO | MB_ICONEXCLAMATION) != IDYES)
                return;
        }
    }
    if (!open_it(TRUE, b[0]))
        return;
    keep_controls = b[1];
    table = b[2];
    nin = 0;
    begin(BUSY_TEXTRECV);
}

/** @brief What came from the other side, for whoever waits for it. */
void text_take(const TBYTE *s, int n)
{
    int i;
    if (busy == BUSY_TEXTRECV) {
        if (!paused)
            receive(s, n);
        return;
    }
    for (i = 0; i < n; i++) {
        if (expect >= 0 && s[i] == (TBYTE)expect)
            expect = -1;
        if (iprompt < nprompt)
            iprompt = s[i] == prompt[iprompt] ? iprompt + 1 : s[i] == prompt[0];
    }
}

/* ---- binary files ---- */

void px_send(const TBYTE *s, int n) { comm_send(s, n); }

int px_read(TBYTE *s, int n)
{
    int k = _lread(hf, (LPSTR)s, n);
    return k < 0 ? -1 : k;
}

int px_write(const TBYTE *s, int n)
{
    return (int)_lwrite(hf, (LPCSTR)s, n) == n;
}

/** @brief Over: why, and the port as it was. */
static void binary_end(int how)
{
    static const char *const why[] = { "", "The other computer does not answer.", "There were too many errors on the line.",
        "The other computer has ended the transfer.", "The file cannot be read or written. The disk may be full.",
        "The two computers have lost track of each other." };
    char s[260];
    BOOL was_sending = sending;
    DWORD t = GetTickCount();
    while (comm_room() < 2048 && GetTickCount() - t < 2000)
        comm_pump();
    pause_ms(200);                      /* (what is still on its way out) */
    comm_mode(FALSE);
    modem_text((was_sending ? M_BINTX : M_BINRX) + 1);
    finish();
    if (how == PX_FAILED && !was_sending) {
        OFSTRUCT of;
        OpenFile(name, &of, OF_DELETE); /* (half a file looks like a whole one) */
    }
    if (how == PX_FAILED) {
        wsprintf(s, "%s was not transferred. %s%s%s", (LPSTR)base_name(), (LPSTR)why[px.why],
                 (LPSTR)(px.text[0] ? "\n\n" : ""), (LPSTR)px.text);
        say(s, MB_ICONEXCLAMATION);
    } else
        MessageBeep(0);
}

/** @brief The transfer goes on. */
void binary_take(const TBYTE *s, int n)
{
    int r;
    if (busy != BUSY_BINARY)
        return;
    r = px_step(s, n, GetTickCount());
    done = px.bytes;
    tell(r != PX_GOING);
    if (r != PX_GOING)
        binary_end(r);
}

/** @brief Transfers, Send and Receive Binary File. */
void binary(BOOL send)
{
    int none[3] = { 0, 0, 0 };
    BOOL seven;
    if (!comm_is_open() && (!comm_open(TRUE) || !comm_is_open()))
        return;
    lstrcpy(name, "*.*");
    if (!file_dialog(!send, 0, name, send ? "Send Binary File" : "Receive Binary File",
                     "All files(*.*)\0*.*\0", NULL, none))
        return;
    if (!send) {
        OFSTRUCT of;
        char q[200];
        if (OpenFile(name, &of, OF_EXIST) != HFILE_ERROR) {
            wsprintf(q, "%s is there already. Replace it?", (LPSTR)name);
            if (MessageBox(hwndMain, q, szApp, MB_YESNO | MB_ICONEXCLAMATION) != IDYES)
                return;
        }
    }
    if (!open_it(!send, FALSE))
        return;
    sending = send;
    begin(BUSY_BINARY);
    modem_text(send ? M_BINTX : M_BINRX);
    /* (Kermit gets along with the line as it is) */
    if (trm[T_BINARY] == PX_XMODEM)
        comm_mode(TRUE);
    seven = trm[T_PARITY] != 0x29 || trm[T_DATABITS] < 0x19;
    AnsiUpper(name);
    px_begin(trm[T_BINARY], send, base_name(), seven, GetTickCount());
}

/* ---- all of them ---- */

/** @brief Called often while something is under way. */
void xfer_step(void)
{
    if (busy == BUSY_TEXTSEND || busy == BUSY_TEXTVIEW || busy == BUSY_PASTE)
        text_step();
}

/** @brief Transfers, Stop. */
void xfer_stop(void)
{
    switch (busy) {
    case BUSY_BINARY:
        px_cancel();
        px.why = 0;
        px.text[0] = 0;
        pause_ms(200);
        comm_mode(FALSE);
        finish();
        if (!sending) {
            OFSTRUCT of;
            OpenFile(name, &of, OF_DELETE);
        }
        break;
    case BUSY_TEXTRECV:
        if (nin)
            put_line();
        finish();
        break;
    case BUSY_PASTE:
        GlobalFree(hclip);
        hclip = 0;
    case BUSY_TEXTSEND:
    case BUSY_TEXTVIEW:
        finish();
        break;
    case BUSY_SCRIPT:
        set_busy(BUSY_NO);
        break;
    }
}

void xfer_pause(BOOL on)
{
    if (busy < BUSY_TEXTSEND || busy > BUSY_PASTE)
        return;
    paused = on;
    SetDlgItemText(hwndStat, IDC_PAUSE, on ? "Resume" : "Pause");
}
