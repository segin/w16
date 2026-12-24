/**
 * @file tcp32ui.c
 * @brief w16's TCP32UI.DLL: TCP/IP-32's settings, for Windows for Workgroups'
 * Network Setup (ARCHITECTURE.md 15.25). WFWSETUP.DLL calls NWSPROC; what the
 * two say to each other was recorded with tests/nwslog.sh.
 *
 * Setup works on copies of SYSTEM.INI and PROTOCOL.INI and puts them in place
 * at the end: we ask for the copies' names and use KERNEL's own functions for
 * such files on them. What the user enters is kept until message 204.
 */
#include <windows.h>
#include <ddeml.h>
#include <string.h>
#include "tcp32ui.h"

/* WFWSETUP.DLL's; nws is its handle for the session */
typedef struct { WORD type, media, modes, msid, instance; char text[80]; DWORD driver; } MACINFO;
typedef struct { WORD style, id, inf; char key[24], install[24], section[24], name[24]; } MACINFOEX;
typedef struct { WORD type, transport, modes, binding, msid, net, reserved; char text[80]; DWORD driver; } STACKINFO;
LPSTR FAR PASCAL NWSGETPROTOCOLINI(WORD nws);
LPSTR FAR PASCAL NWSGETSYSTEMINI(WORD nws);
WORD FAR PASCAL NWSGETLANA(WORD nws, WORD n, LPWORD card, LPWORD stack);
WORD FAR PASCAL NWSGETMACINFOEX(WORD nws, WORD card, MACINFO FAR *i, MACINFOEX FAR *x);
WORD FAR PASCAL NWSGETSTACKINFO(WORD nws, WORD stack, STACKINFO FAR *i);
#define MSID_TCPIP  302
/* its messages; what is answered in the low word stops it if not 0 */
#define NWS_VERSION 10
#define NWS_BEGIN   200
#define NWS_END     201
#define NWS_SETUP   203                 /* 0, or 912: nothing changed */
#define NWS_WRITE   204                 /* lParam 1: just installed, 2: kept, 3: removed */
#define NWS_BOUND   205                 /* 1: to a card, 2: no longer; before OK */
#define CANSETUP    0x10
#define CANCELLED   912
#define E_SYSTEM    105
#define E_LANABASE  108
#define E_WRITE     602
#define RESTART     0x00040000L

#define MAXCARD 8
#define MAXIP   5
#define MAXGW   4
#define MAXSRV  3
#define MAXSUF  6
#define NAMELEN 64
#define DOMLEN  256
typedef char IPTEXT[16];
typedef struct {
    char name[24], text[80];
    BOOL dhcp, isnew;                   /* isnew: not in SYSTEM.INI yet */
    int nip, ngw;
    IPTEXT ip[MAXIP], mask[MAXIP], gw[MAXGW], wins[2];
} CARD;
typedef struct {                        /* (compared as a whole: strings have only 0 behind them) */
    int ncard, nsrv, nsuf;
    CARD card[MAXCARD];
    char host[NAMELEN], domain[DOMLEN], suf[MAXSUF][DOMLEN], scope[DOMLEN];
    IPTEXT srv[MAXSRV];
    BOOL dns, lmhosts, routing, proxy;
} SETTINGS;

HINSTANCE inst;
static SETTINGS set, work;              /* as they are; as the dialogs have them */
static int cur;                         /* the card shown */
static HFONT small;
static DWORD topic;                     /* in the help file */
static char sys[144], prot[144], def[144];
static BOOL inside;                     /* the dialogs are open */
static WORD nws;

/** @brief A string into SETTINGS, zeros behind it. */
static void copy(LPSTR to, LPCSTR s, int size)
{
    int i = 0;
    for (; i < size - 1 && s[i]; i++) to[i] = s[i];
    for (; i < size; i++) to[i] = 0;
}

/* ---- texts and messages ---- */

static int say(HWND w, int id, LPCSTR arg, UINT flags)
{
    char f[300], b[600], t[40];
    LoadString(inst, id, f, sizeof f); LoadString(inst, IDS_TITLE, t, sizeof t);
    wsprintf(b, f, arg ? arg : (LPCSTR)"");
    return MessageBox(w, b, t, flags);
}
static BOOL wrong(HWND d, int ctl, int id, LPCSTR arg)
{
    MessageBeep(0);
    say(d, id, arg, MB_OK | MB_ICONSTOP);
    SetFocus(GetDlgItem(d, ctl));
    return FALSE;
}
/** @brief 1.2.3.4 as a number, the first part on top. @return FALSE: it is none */
static BOOL number(LPCSTR s, DWORD FAR *v)
{
    int k, n;
    WORD x;
    *v = 0;
    for (k = 0; k < 4; k++) {
        for (x = 0, n = 0; *s >= '0' && *s <= '9' && n < 4; s++, n++) x = x * 10 + *s - '0';
        if (!n || x > 255 || k < 3 && *s++ != '.') return FALSE;
        *v = *v << 8 | x;
    }
    return !*s;
}
static void dotted(DWORD v, LPSTR to) { wsprintf(to, "%d.%d.%d.%d", HIBYTE(HIWORD(v)), LOBYTE(HIWORD(v)), HIBYTE(LOWORD(v)), LOBYTE(LOWORD(v))); }
/** @brief The mask an address of its class has. */
static DWORD classmask(DWORD ip) { return !(ip & 0x80000000) ? 0xFF000000 : !(ip & 0x40000000) ? 0xFFFF0000 : 0xFFFFFF00; }

/** @brief May a computer have this address, with this mask? */
static BOOL goodpair(HWND d, int ipctl, int maskctl, LPCSTR ip, LPCSTR mask)
{
    DWORD a, m;
    if (!number(ip, &a)) return wrong(d, ipctl, *ip ? IDS_BADADDR : IDS_NOIP, *ip ? NULL : (LPCSTR)work.card[cur].text);
    if (HIBYTE(HIWORD(a)) < 1 || HIBYTE(HIWORD(a)) > 223 || HIBYTE(HIWORD(a)) == 127) return wrong(d, ipctl, IDS_BADIP, ip);
    if (!number(mask, &m)) return wrong(d, maskctl, IDS_BADADDR, NULL);
    if (~m & (~m + 1) || !m) return wrong(d, maskctl, IDS_BADMASK, mask);
    if ((m & classmask(a)) != classmask(a)) return wrong(d, maskctl, IDS_MASK255, NULL);
    if (!(a & ~m) || (a & ~m) == ~m) return wrong(d, ipctl, IDS_HOSTPART, ip);
    return TRUE;
}
/** @brief A name with its dots: a domain, a scope. */
static BOOL goodname(LPCSTR s, BOOL dots)
{
    int n = 0;
    char last = '.';
#define ALNUM(c) ((c) >= '0' && (c) <= '9' || ((c) | 32) >= 'a' && ((c) | 32) <= 'z')
    for (; *s; last = *s++) {
        if (*s == '.') { if (!dots || !ALNUM(last)) return FALSE; n = 0; continue; }
        if (!ALNUM(*s) && (*s != '-' && *s != '_' || last == '.')) return FALSE;
        if (++n > 63) return FALSE;
    }
    return ALNUM(last);
}

/* ---- SYSTEM.INI ---- */

static void get(LPCSTR sec, LPCSTR key, LPSTR to, int size) { GetPrivateProfileString(sec, key, "", to, size, sys); }
/** @brief The next one of a list with commas. @return FALSE: there is none */
static BOOL next(LPSTR FAR *p, LPSTR to, int size)
{
    int n = 0;
    LPSTR s = *p;
    while (*s == ' ' || *s == ',') s++;
    while (*s && *s != ',' && *s != ' ') { if (n < size - 1) to[n++] = *s; s++; }
    to[n] = 0;
    *p = s;
    return n;
}
/** @brief The cards TCP/IP is bound to now; what is known of each stays. A
 *         new one has what MSTCP32.DEF says.
 *  @return how many new ones that need an address */
static int cards(SETTINGS *s)
{
    static MACINFO mac;
    static MACINFOEX ex;
    static STACKINFO stack;
    static CARD old[MAXCARD];
    int k, i, n = s->ncard, fresh = 0;
    WORD card, proto;
    char b[160];
    LPSTR p;
    memcpy(old, s->card, sizeof old);
    memset(s->card, 0, sizeof s->card);
    for (s->ncard = 0, k = 0; k < 8 && s->ncard < MAXCARD; k++) {
        CARD *c = &s->card[s->ncard];
        card = proto = 0;
        if (NWSGETLANA(nws, k, &card, &proto) || !proto) continue;
        if (NWSGETSTACKINFO(nws, proto, &stack) || stack.msid != MSID_TCPIP) continue;
        if (NWSGETMACINFOEX(nws, card, &mac, &ex)) continue;
        AnsiLower(ex.name);
        for (i = 0; i < n && lstrcmpi(old[i].name, ex.name); i++) ;
        if (i < n) *c = old[i];
        copy(c->name, ex.name, sizeof c->name);
        copy(c->text, mac.text, sizeof c->text);
        s->ncard++;
        if (i < n) continue;
        c->isnew = TRUE;
        GetPrivateProfileString("MISC", "DHCPEnabled", "0", b, sizeof b, def);
        c->dhcp = b[0] != '0';
        if (!c->dhcp) fresh++;
        GetPrivateProfileString("MISC", "IPMask", "", b, sizeof b, def); p = b; next(&p, c->mask[0], sizeof(IPTEXT));
        GetPrivateProfileString("MISC", "DefaultGateway", "", b, sizeof b, def);
        for (p = b; c->ngw < MAXGW && next(&p, c->gw[c->ngw], sizeof(IPTEXT)); ) c->ngw++;
        for (i = 0; i < 2; i++) { GetPrivateProfileString("NBT", i ? "NameServer2" : "NameServer1", "", b, sizeof b, def); copy(c->wins[i], b, sizeof(IPTEXT)); }
    }
    return fresh;
}
/** @brief The settings as they are; without any, MSTCP32.DEF's. */
static void load(SETTINGS *s)
{
    static char list[MAXSUF * DOMLEN];
    char sec[40], b[160];
    LPSTR p, q;
    LPCSTR from;
    int i;
    memset(s, 0, sizeof *s);
    get("MSTCP", "Interfaces", list, sizeof list);
    from = list[0] ? sys : def;         /* installed before? */
    for (p = list; next(&p, sec, sizeof sec); ) {
        CARD *c;
        get(sec, "Binding", b, sizeof b);
        if (!b[0]) continue;
        for (i = 0; i < s->ncard && lstrcmpi(b, s->card[i].name); i++) ;
        if (i == MAXCARD) continue;
        c = &s->card[i];
        if (i == s->ncard) {            /* its first section has everything */
            s->ncard++;
            copy(c->name, b, sizeof c->name);
            get(sec, "Description", b, sizeof b); copy(c->text, b, sizeof c->text);
            get(sec, "DefaultGateway", b, sizeof b); for (q = b; c->ngw < MAXGW && next(&q, c->gw[c->ngw], sizeof(IPTEXT)); ) c->ngw++;
            get(sec, "NameServer1", b, sizeof b); copy(c->wins[0], b, sizeof(IPTEXT));
            get(sec, "NameServer2", b, sizeof b); copy(c->wins[1], b, sizeof(IPTEXT));
            get(sec, "IPAddress", b, sizeof b);
            c->dhcp = !lstrcmp(b, "0.0.0.0");
        }
        get(sec, "IPAddress", b, sizeof b);
        if (c->dhcp || !b[0] || c->nip == MAXIP) continue;
        copy(c->ip[c->nip], b, sizeof(IPTEXT));
        get(sec, "IPMask", b, sizeof b); copy(c->mask[c->nip++], b, sizeof(IPTEXT));
    }
    get("DNS", "HostName", b, sizeof b); copy(s->host, b, sizeof s->host);
#define FROM(sec, key, to) GetPrivateProfileString(sec, key, "", to, sizeof to, from)
    FROM("DNS", "DomainName", list); copy(s->domain, list, sizeof s->domain);
    FROM("DNS", "DNSServers", b); for (p = b; s->nsrv < MAXSRV && next(&p, s->srv[s->nsrv], sizeof(IPTEXT)); ) s->nsrv++;
    FROM("DNS", "DNSDomains", list); for (p = list; s->nsuf < MAXSUF && next(&p, s->suf[s->nsuf], DOMLEN); ) s->nsuf++;
    FROM("NBT", "ScopeID", list); copy(s->scope, list, sizeof s->scope);
    s->routing = GetPrivateProfileInt("MSTCP", "EnableRouting", 0, sys) == 1;
    s->dns = GetPrivateProfileInt("NBT", "EnableDNS", 0, sys) == 1;
    s->proxy = GetPrivateProfileInt("NBT", "EnableProxy", 0, sys) == 1;
    get("NBT", "LmHostFile", b, sizeof b); s->lmhosts = b[0] != 0;
}
/** @brief A key; nothing in it: none. */
static void put(LPCSTR sec, LPCSTR key, LPCSTR v) { WritePrivateProfileString(sec, key, v && *v ? v : (LPCSTR)NULL, sys); }
static void putn(LPCSTR sec, LPCSTR key, int v) { char b[8]; wsprintf(b, "%d", v); WritePrivateProfileString(sec, key, b, sys); }
/** @brief The sections of the interfaces go. */
static void noifs(void)
{
    static char list[1100];
    char sec[40];
    LPSTR p;
    get("MSTCP", "Interfaces", list, sizeof list);
    for (p = list; next(&p, sec, sizeof sec); ) WritePrivateProfileString(sec, NULL, NULL, sys);
}
/** @brief The settings into SYSTEM.INI. @return 0 or an error's number */
static WORD store(SETTINGS *s)
{
    static char list[MAXSUF * DOMLEN];
    char sec[40], b[160], lmhosts[160];
    int i, k, n, base;
    if ((base = (int)GetPrivateProfileInt("MSTCP32", "LANABASE", -1, prot)) == -1) return E_LANABASE;
    get("NBT", "LmHostFile", lmhosts, sizeof lmhosts);
    noifs();
    WritePrivateProfileString("NBT", NULL, NULL, sys);
    for (list[0] = 0, i = 0; i < s->ncard; i++) {
        CARD *c = &s->card[i];
        if (!c->dhcp && !c->nip) continue;
        for (n = c->dhcp ? 1 : c->nip, k = 0; k < n; k++) {
            wsprintf(sec, "%s%d", (LPSTR)c->name, k);
            if (list[0]) lstrcat(list, ",");
            lstrcat(list, sec);
            put(sec, "Binding", c->name);
            put(sec, "IPAddress", c->dhcp ? "0.0.0.0" : c->ip[k]);
            put(sec, "IPMask", c->dhcp ? "0.0.0.0" : c->mask[k]);
        }
        wsprintf(sec, "%s0", (LPSTR)c->name);
        put(sec, "Description", c->text);
        for (b[0] = 0, k = 0; k < c->ngw; k++) { if (k) lstrcat(b, ","); lstrcat(b, c->gw[k]); }
        put(sec, "DefaultGateway", b);
        for (k = 0; k < 2; k++) if (c->wins[k][0]) {
            LPCSTR key = k ? "NameServer2" : "NameServer1";
            put(sec, key, c->wins[k]);
            put("NBT", key, c->wins[k]);        /* (the last card's stay there) */
        }
        c->isnew = FALSE;
    }
    if (!WritePrivateProfileString("MSTCP", "Interfaces", list, sys)) return E_WRITE;
    putn("MSTCP", "EnableRouting", s->routing);
    for (k = 0; k < 2; k++) {           /* (3.11b's goes over what somebody set) */
        LPCSTR key = k ? "pmtudiscovery" : "deadgwdetect";
        get("MSTCP", key, b, sizeof b);
        if (b[0]) continue;
        GetPrivateProfileString("MSTCP", key, "1", b, sizeof b, def);
        put("MSTCP", key, b);
    }
    get("Network", "ComputerName", b, sizeof b);
    put("DNS", "HostName", strcmp(b, s->host) ? s->host : "");
    for (b[0] = 0, k = 0; k < s->nsrv; k++) { if (k) lstrcat(b, ","); lstrcat(b, s->srv[k]); }
    put("DNS", "DNSServers", b);
    WritePrivateProfileString("DNS", "DomainName", s->domain, sys);
    for (list[0] = 0, k = 0; k < s->nsuf; k++) { if (k) lstrcat(list, ","); lstrcat(list, s->suf[k]); }
    WritePrivateProfileString("DNS", "DNSDomains", list, sys);
    putn("NBT", "EnableDNS", s->dns); putn("NBT", "EnableProxy", s->proxy); putn("NBT", "LANABASE", base);
    if (s->lmhosts && !lmhosts[0]) {    /* (3.11b's changes a name somebody set to its own) */
        GetWindowsDirectory(lmhosts, sizeof lmhosts - 9);
        lstrcat(lmhosts, lmhosts[lstrlen(lmhosts) - 1] == '\\' ? "lmhosts" : "\\lmhosts");
    }
    put("NBT", "LmHostFile", s->lmhosts ? lmhosts : "");
    put("NBT", "ScopeID", s->scope);
    WritePrivateProfileString(NULL, NULL, NULL, sys);           /* (out of KERNEL's cache: Setup reads the file) */
    return 0;
}
/** @brief TCP/IP goes: all sections that are only its own. */
static void removed(void)
{
    noifs();
    WritePrivateProfileString("MSTCP", NULL, NULL, sys); WritePrivateProfileString("DNS", NULL, NULL, sys); WritePrivateProfileString("NBT", NULL, NULL, sys);
    WritePrivateProfileString(NULL, NULL, NULL, sys);
}

/* ---- what all dialogs have ---- */

/** @brief The line at the bottom says what the control with the focus is. */
static void explain(HWND d)
{
    static HWND last;
    HWND f = GetFocus();
    char b[250];
    if (f == last && !IsWindowVisible(d)) return;
    if (!f || !IsChild(d, f)) return;
    if (GetParent(f) != d) f = GetParent(f);
    if (f == last) return;
    last = f;
    b[0] = 0;
    LoadString(inst, 1000 + GetDlgCtrlID(f), b, sizeof b);
    SetDlgItemText(d, IDC_HELPTEXT, b);
}
static void begin(HWND d)
{
    SendDlgItemMessage(d, IDC_HELPTEXT, WM_SETFONT, (WPARAM)small, 0);
    SetTimer(d, 1, 100, NULL);
}
/** @brief An arrow button. */
static void arrow(const DRAWITEMSTRUCT FAR *i, BOOL up)
{
    RECT r = i->rcItem;
    HDC dc = i->hDC;
    BOOL in = (i->itemState & ODS_SELECTED) != 0;
    HBRUSH face = CreateSolidBrush(GetSysColor(COLOR_BTNFACE)), dark = CreateSolidBrush(GetSysColor(COLOR_BTNSHADOW)),
        ink = CreateSolidBrush(GetSysColor(i->itemState & ODS_DISABLED ? COLOR_BTNSHADOW : COLOR_BTNTEXT)), o;
    int k, x = (r.left + r.right) / 2 + in, y = (r.top + r.bottom) / 2 + in, w = r.right - r.left, h = r.bottom - r.top;
    FillRect(dc, &r, face);
    FrameRect(dc, &r, GetStockObject(BLACK_BRUSH));
    o = SelectObject(dc, in ? dark : GetStockObject(WHITE_BRUSH));
    PatBlt(dc, r.left + 1, r.top + 1, w - 2, 1, PATCOPY); PatBlt(dc, r.left + 1, r.top + 1, 1, h - 2, PATCOPY);
    if (!in) { SelectObject(dc, dark); PatBlt(dc, r.left + 1, r.bottom - 2, w - 2, 1, PATCOPY); PatBlt(dc, r.right - 2, r.top + 1, 1, h - 2, PATCOPY); }
    SelectObject(dc, ink);
    for (k = 0; k < 4; k++) PatBlt(dc, x - k, up ? y - 5 + k : y + 4 - k, 2 * k + 1, 1, PATCOPY);
    PatBlt(dc, x, y - 4, 1, 9, PATCOPY);
    if (i->itemState & ODS_FOCUS) { SetRect(&r, r.left + 3, r.top + 3, r.right - 3, r.bottom - 3); DrawFocusRect(dc, &r); }
    SelectObject(dc, o);
    DeleteObject(face); DeleteObject(dark); DeleteObject(ink);
}
static BOOL common(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    OFSTRUCT of;
    if (msg == WM_ERASEBKGND) {         /* the field for the explanations, with a line above */
        RECT r, t;
        HBRUSH b = CreateSolidBrush(GetSysColor(COLOR_WINDOW)), g = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
        GetClientRect(d, &r);
        GetWindowRect(GetDlgItem(d, IDC_HELPTEXT), &t);
        ScreenToClient(d, (LPPOINT)&t);
        FillRect((HDC)wp, &r, b);
        r.top = t.top - 4; FillRect((HDC)wp, &r, g);
        r.bottom = r.top + 1; FillRect((HDC)wp, &r, GetStockObject(BLACK_BRUSH));
        DeleteObject(b); DeleteObject(g);
        return TRUE;
    }
    if (msg == WM_TIMER) { explain(d); return TRUE; }
    if (msg == WM_DESTROY) { KillTimer(d, 1); return FALSE; }
    if (msg == WM_DRAWITEM) { arrow((const DRAWITEMSTRUCT FAR *)lp, wp == IDC_SRVUP || wp == IDC_SUFUP || wp == IDC_GWUP); return TRUE; }
    if (msg == WM_COMMAND && wp == IDC_HELP) {
        if (OpenFile("MTCPIP32.HLP", &of, OF_EXIST) == HFILE_ERROR) say(d, IDS_NOHELP, NULL, MB_OK | MB_ICONINFORMATION);
        else WinHelp(d, "MTCPIP32.HLP", HELP_CONTEXT, topic);
        return TRUE;
    }
    return FALSE;
}
/** @brief The bottom line in grey. */
static HBRUSH grey(HWND d, HDC dc, LPARAM lp)
{
    if (HIWORD(lp) != CTLCOLOR_STATIC || LOWORD(lp) != (WORD)GetDlgItem(d, IDC_HELPTEXT)) return 0;
    SetBkColor(dc, GetSysColor(COLOR_BTNFACE)); SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    return GetStockObject(LTGRAY_BRUSH);
}
static void enable(HWND d, int id, BOOL on)
{
    HWND w = GetDlgItem(d, id);
    if (!on && GetFocus() == w) SendMessage(d, WM_NEXTDLGCTL, 0, 0L);
    EnableWindow(w, on);
}

/* ---- lists that have an order ---- */

typedef struct { int field, add, del, list, up, down, max; } LISTIDS;
static const LISTIDS srvl = { IDC_SRV, IDC_SRVADD, IDC_SRVDEL, IDC_SRVLIST, IDC_SRVUP, IDC_SRVDOWN, MAXSRV },
    sufl = { IDC_SUF, IDC_SUFADD, IDC_SUFDEL, IDC_SUFLIST, IDC_SUFUP, IDC_SUFDOWN, MAXSUF },
    gwl = { IDC_AGW, IDC_GWADD, IDC_GWDEL, IDC_GWLIST, IDC_GWUP, IDC_GWDOWN, MAXGW },
    ipl = { IDC_AIP, IDC_IPADD, IDC_IPDEL, IDC_IPLIST, 0, 0, MAXIP };
#define LB(d, l, m, w, p) ((int)SendDlgItemMessage(d, (l)->list, m, w, (LPARAM)(p)))

static void buttons(HWND d, const LISTIDS *l)
{
    int n = LB(d, l, LB_GETCOUNT, 0, 0), at = LB(d, l, LB_GETCURSEL, 0, 0);
    enable(d, l->del, at >= 0);
    enable(d, l->add, n < l->max && IsWindowEnabled(GetDlgItem(d, l->field)));
    if (l->up) { enable(d, l->up, at > 0); enable(d, l->down, at >= 0 && at < n - 1); }
}
static void addto(HWND d, const LISTIDS *l, LPCSTR s)
{
    LB(d, l, LB_SETCURSEL, LB(d, l, LB_ADDSTRING, 0, s), 0);
    buttons(d, l);
}
/** @brief One of a list's own buttons. @param address IP addresses, not names @return TRUE: it was one */
static BOOL listcommand(HWND d, const LISTIDS *l, WPARAM id, LPARAM lp, BOOL address)
{
    char b[DOMLEN];
    int at = LB(d, l, LB_GETCURSEL, 0, 0), n = LB(d, l, LB_GETCOUNT, 0, 0);
    DWORD v;
    if ((int)id == l->list) { if (HIWORD(lp) == LBN_SELCHANGE) buttons(d, l); return TRUE; }
    if (address && (int)id == l->add) {
        GetDlgItemText(d, l->field, b, 20);
        if (!*b) { MessageBeep(0); SetFocus(GetDlgItem(d, l->field)); return TRUE; }
        if (!number(b, &v)) { wrong(d, l->field, IDS_BADADDR, NULL); return TRUE; }
        if (HIBYTE(HIWORD(v)) < 1 || HIBYTE(HIWORD(v)) > 223 || HIBYTE(HIWORD(v)) == 127) { wrong(d, l->field, IDS_BADIP, b); return TRUE; }
    } else if ((int)id == l->add) {
        GetDlgItemText(d, l->field, b, DOMLEN);
        if (!*b) { MessageBeep(0); SetFocus(GetDlgItem(d, l->field)); return TRUE; }
        if (!goodname(b, TRUE)) { wrong(d, l->field, IDS_BADNAME, b); return TRUE; }
    }
    if ((int)id == l->add) {
        if (n >= l->max) { wrong(d, l->field, IDS_FULL, NULL); return TRUE; }
        if (LB(d, l, LB_FINDSTRINGEXACT, -1, (LPSTR)b) >= 0) { wrong(d, l->field, IDS_TWICE, b); return TRUE; }
        addto(d, l, b);
        SetDlgItemText(d, l->field, "");
        SetFocus(GetDlgItem(d, l->field));
        return TRUE;
    }
    if ((int)id == l->del) {
        if (at < 0) return TRUE;
        LB(d, l, LB_GETTEXT, at, (LPSTR)b);
        LB(d, l, LB_DELETESTRING, at, 0);
        LB(d, l, LB_SETCURSEL, at < n - 1 ? at : n - 2, 0);
        if (l->up) SetDlgItemText(d, l->field, b);              /* (there to be changed) */
        buttons(d, l);
        return TRUE;
    }
    if (l->up && ((int)id == l->up || (int)id == l->down)) {
        int to = (int)id == l->up ? at - 1 : at + 1;
        if (at < 0 || to < 0 || to >= n) return TRUE;
        LB(d, l, LB_GETTEXT, at, (LPSTR)b);
        LB(d, l, LB_DELETESTRING, at, 0);
        LB(d, l, LB_INSERTSTRING, to, (LPSTR)b);
        LB(d, l, LB_SETCURSEL, to, 0);
        buttons(d, l);
        return TRUE;
    }
    return FALSE;
}

/* ---- DNS ---- */

BOOL FAR PASCAL __export __loadds DnsProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    char b[DOMLEN];
    int i;
    switch (msg) {
    case WM_INITDIALOG:
        begin(d);
        SendDlgItemMessage(d, IDC_HOST, EM_LIMITTEXT, NAMELEN - 1, 0); SendDlgItemMessage(d, IDC_DOMAIN, EM_LIMITTEXT, DOMLEN - 1, 0);
        SendDlgItemMessage(d, IDC_SUF, EM_LIMITTEXT, DOMLEN - 1, 0);
        topic = 50280L;
        lstrcpy(b, work.host);
        if (!b[0]) { get("Network", "ComputerName", b, NAMELEN); AnsiLower(b); }
        SetDlgItemText(d, IDC_HOST, b); SetDlgItemText(d, IDC_DOMAIN, work.domain);
        for (i = 0; i < work.nsrv; i++) LB(d, &srvl, LB_ADDSTRING, 0, (LPSTR)work.srv[i]);
        for (i = 0; i < work.nsuf; i++) LB(d, &sufl, LB_ADDSTRING, 0, (LPSTR)work.suf[i]);
        LB(d, &srvl, LB_SETCURSEL, 0, 0); LB(d, &sufl, LB_SETCURSEL, 0, 0);
        buttons(d, &srvl); buttons(d, &sufl);
        return TRUE;
    case WM_CTLCOLOR: return (BOOL)grey(d, (HDC)wp, lp);
    case WM_COMMAND:
        if (listcommand(d, &srvl, wp, lp, TRUE) || listcommand(d, &sufl, wp, lp, FALSE)) return TRUE;
        if (wp == IDCANCEL) { EndDialog(d, 0); return TRUE; }
        if (wp != IDOK) break;
        /* what stands in a field but not in its list yet is meant */
        if (GetDlgItemText(d, IDC_SRV, b, sizeof b)) { SendMessage(d, WM_COMMAND, IDC_SRVADD, 0); if (GetDlgItemText(d, IDC_SRV, b, sizeof b)) return TRUE; }
        if (GetDlgItemText(d, IDC_SUF, b, sizeof b)) { SendMessage(d, WM_COMMAND, IDC_SUFADD, 0); if (GetDlgItemText(d, IDC_SUF, b, sizeof b)) return TRUE; }
        GetDlgItemText(d, IDC_HOST, b, sizeof b);
        if (!goodname(b, FALSE)) { wrong(d, IDC_HOST, IDS_BADNAME, b); return TRUE; }
        copy(work.host, b, sizeof work.host);
        GetDlgItemText(d, IDC_DOMAIN, b, sizeof b);
        if (*b && !goodname(b, TRUE)) { wrong(d, IDC_DOMAIN, IDS_BADNAME, b); return TRUE; }
        copy(work.domain, b, sizeof work.domain);
        work.nsrv = LB(d, &srvl, LB_GETCOUNT, 0, 0); work.nsuf = LB(d, &sufl, LB_GETCOUNT, 0, 0);
        for (i = 0; i < work.nsrv; i++) { LB(d, &srvl, LB_GETTEXT, i, (LPSTR)b); copy(work.srv[i], b, sizeof(IPTEXT)); }
        for (i = 0; i < work.nsuf; i++) { LB(d, &sufl, LB_GETTEXT, i, (LPSTR)b); copy(work.suf[i], b, DOMLEN); }
        for (; i < MAXSUF; i++) memset(work.suf[i], 0, DOMLEN);
        for (i = work.nsrv; i < MAXSRV; i++) memset(work.srv[i], 0, sizeof(IPTEXT));
        EndDialog(d, 1);
        return TRUE;
    }
    return common(d, msg, wp, lp);
}

/* ---- Advanced ---- */

/** @brief The mask that goes with an address, as soon as that begins. */
static void proposemask(HWND d, int ipctl, int maskctl)
{
    char b[20];
    DWORD a, m;
    IPTEXT t;
    if (!GetDlgItemText(d, ipctl, b, sizeof b) || !number(b, &a) || HIBYTE(HIWORD(a)) > 223) return;
    if (GetDlgItemText(d, maskctl, b, sizeof b) && number(b, &m) && (m & classmask(a)) == classmask(a)) return;
    dotted(classmask(a), t);
    SetDlgItemText(d, maskctl, t);
}
/** @brief May routing be turned on at all? */
static BOOL router(void)
{
    char b[8];
    GetPrivateProfileString("MISC", "RouterEnabled", "1", b, sizeof b, def);
    return b[0] != '0';
}
BOOL FAR PASCAL __export __loadds AdvProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    CARD *c = &work.card[cur];
    char b[DOMLEN], m[20], line[48];
    int i, n, tab = 62;
    LPSTR p;
    switch (msg) {
    case WM_INITDIALOG:
        begin(d);
        SetDlgItemText(d, IDC_CARD, c->text);
        SendDlgItemMessage(d, IDC_IPLIST, LB_SETTABSTOPS, 1, (LPARAM)(int FAR *)&tab);
        SendDlgItemMessage(d, IDC_SCOPE, EM_LIMITTEXT, DOMLEN - 1, 0);
        topic = 50370L;
        if (!c->dhcp) for (i = 0; i < c->nip; i++) { wsprintf(line, "%s\t%s", (LPSTR)c->ip[i], (LPSTR)c->mask[i]); LB(d, &ipl, LB_ADDSTRING, 0, (LPSTR)line); }
        for (i = 0; i < c->ngw; i++) LB(d, &gwl, LB_ADDSTRING, 0, (LPSTR)c->gw[i]);
        LB(d, &ipl, LB_SETCURSEL, 0, 0); LB(d, &gwl, LB_SETCURSEL, 0, 0);
        buttons(d, &ipl); buttons(d, &gwl);
        CheckDlgButton(d, IDC_WINDNS, work.dns); CheckDlgButton(d, IDC_LMHOSTS, work.lmhosts);
        CheckDlgButton(d, IDC_ROUTING, work.routing); CheckDlgButton(d, IDC_PROXY, work.proxy);
        SetDlgItemText(d, IDC_SCOPE, work.scope);
        if (c->dhcp) { for (i = IDC_AIPL; i <= IDC_IPLIST; i++) if (GetDlgItem(d, i)) EnableWindow(GetDlgItem(d, i), FALSE); buttons(d, &ipl); }
        for (n = i = 0; i < work.ncard; i++) n += work.card[i].dhcp ? 1 : work.card[i].nip;
        enable(d, IDC_ROUTING, n > 1 && router());
        if (c->dhcp) { SetFocus(GetDlgItem(d, IDC_AGW)); return FALSE; }
        return TRUE;
    case WM_CTLCOLOR: return (BOOL)grey(d, (HDC)wp, lp);
    case WM_COMMAND:
        if (wp == IDC_AIP && HIWORD(lp) == EN_KILLFOCUS) { proposemask(d, IDC_AIP, IDC_AMASK); return TRUE; }
        if (wp == IDC_IPADD) {
            GetDlgItemText(d, IDC_AIP, b, 20); GetDlgItemText(d, IDC_AMASK, m, 20);
            if (!*b) { MessageBeep(0); SetFocus(GetDlgItem(d, IDC_AIP)); return TRUE; }
            if (!goodpair(d, IDC_AIP, IDC_AMASK, b, m)) return TRUE;
            n = LB(d, &ipl, LB_GETCOUNT, 0, 0);
            if (n >= MAXIP) { wrong(d, IDC_AIP, IDS_FULL, NULL); return TRUE; }
            for (i = 0; i < n; i++) {
                LB(d, &ipl, LB_GETTEXT, i, (LPSTR)line);
                for (p = line; *p && *p != '\t'; p++) ;
                *p = 0;
                if (!lstrcmp(line, b)) { wrong(d, IDC_AIP, IDS_TWICE, b); return TRUE; }
            }
            wsprintf(line, "%s\t%s", (LPSTR)b, (LPSTR)m);
            addto(d, &ipl, line);
            SetDlgItemText(d, IDC_AIP, ""); SetDlgItemText(d, IDC_AMASK, "");
            SetFocus(GetDlgItem(d, IDC_AIP));
            enable(d, IDC_ROUTING, router());
            return TRUE;
        }
        if (listcommand(d, &ipl, wp, lp, TRUE) || listcommand(d, &gwl, wp, lp, TRUE)) return TRUE;
        if (wp == IDCANCEL) { EndDialog(d, 0); return TRUE; }
        if (wp != IDOK) break;
        if (GetDlgItemText(d, IDC_AIP, b, sizeof b)) { SendMessage(d, WM_COMMAND, IDC_IPADD, 0); if (GetDlgItemText(d, IDC_AIP, b, sizeof b)) return TRUE; }
        if (GetDlgItemText(d, IDC_AGW, b, sizeof b)) { SendMessage(d, WM_COMMAND, IDC_GWADD, 0); if (GetDlgItemText(d, IDC_AGW, b, sizeof b)) return TRUE; }
        GetDlgItemText(d, IDC_SCOPE, b, sizeof b);
        if (*b && !goodname(b, TRUE)) { wrong(d, IDC_SCOPE, IDS_BADNAME, b); return TRUE; }
        if (IsDlgButtonChecked(d, IDC_WINDNS) && !work.nsrv && !c->dhcp) { wrong(d, IDC_WINDNS, IDS_NEEDDNS, NULL); return TRUE; }
        copy(work.scope, b, sizeof work.scope);
        if (!c->dhcp) {
            c->nip = LB(d, &ipl, LB_GETCOUNT, 0, 0);
            memset(c->ip, 0, sizeof c->ip); memset(c->mask, 0, sizeof c->mask);
            for (i = 0; i < c->nip; i++) {
                LB(d, &ipl, LB_GETTEXT, i, (LPSTR)line);
                for (p = line; *p && *p != '\t'; p++) ;
                if (*p) *p++ = 0;
                copy(c->ip[i], line, sizeof(IPTEXT)); copy(c->mask[i], p, sizeof(IPTEXT));
            }
        }
        c->ngw = LB(d, &gwl, LB_GETCOUNT, 0, 0);
        memset(c->gw, 0, sizeof c->gw);
        for (i = 0; i < c->ngw; i++) { LB(d, &gwl, LB_GETTEXT, i, (LPSTR)b); copy(c->gw[i], b, sizeof(IPTEXT)); }
        work.dns = IsDlgButtonChecked(d, IDC_WINDNS); work.lmhosts = IsDlgButtonChecked(d, IDC_LMHOSTS);
        work.routing = IsWindowEnabled(GetDlgItem(d, IDC_ROUTING)) && IsDlgButtonChecked(d, IDC_ROUTING); work.proxy = IsDlgButtonChecked(d, IDC_PROXY);
        EndDialog(d, 1);
        return TRUE;
    }
    return common(d, msg, wp, lp);
}

/* ---- the first dialog ---- */

static int dialog(HWND parent, int id, BOOL (FAR PASCAL *proc)(HWND, UINT, WPARAM, LPARAM)) { return DialogBox(inst, MAKEINTRESOURCE(id), parent, (DLGPROC)proc); }
static void dhcp(HWND d, BOOL on)
{
    static const int ids[] = { IDC_IP, IDC_IPL, IDC_MASK, IDC_MASKL };
    int i;
    CheckDlgButton(d, IDC_DHCP, on);
    for (i = 0; i < 4; i++) EnableWindow(GetDlgItem(d, ids[i]), !on);
}
/** @brief The card's settings into the fields. */
static void show(HWND d)
{
    CARD *c = &work.card[cur];
    dhcp(d, c->dhcp);
    SetDlgItemText(d, IDC_IP, c->dhcp ? "" : c->ip[0]); SetDlgItemText(d, IDC_MASK, c->dhcp ? "" : c->mask[0]);
    SetDlgItemText(d, IDC_GATEWAY, c->ngw ? c->gw[0] : "");
    SetDlgItemText(d, IDC_WINS1, c->wins[0]); SetDlgItemText(d, IDC_WINS2, c->wins[1]);
}
/** @brief The fields into the card's settings. @param check they have to be
 *         right @return FALSE: they are not, and that was said */
static BOOL take(HWND d, BOOL check)
{
    CARD *c = &work.card[cur];
    char ip[20], mask[20], gw[20], w[2][20];
    DWORD a, m, g;
    int i;
    GetDlgItemText(d, IDC_IP, ip, 20); GetDlgItemText(d, IDC_MASK, mask, 20); GetDlgItemText(d, IDC_GATEWAY, gw, 20);
    GetDlgItemText(d, IDC_WINS1, w[0], 20); GetDlgItemText(d, IDC_WINS2, w[1], 20);
    if (check) {
        if (!c->dhcp) { if (*ip && !*mask) { proposemask(d, IDC_IP, IDC_MASK); GetDlgItemText(d, IDC_MASK, mask, 20); } if (!goodpair(d, IDC_IP, IDC_MASK, ip, mask)) return FALSE; }
        if (*gw) {
            if (!number(gw, &g)) return wrong(d, IDC_GATEWAY, IDS_BADADDR, NULL);
            if (HIBYTE(HIWORD(g)) < 1 || HIBYTE(HIWORD(g)) > 223 || HIBYTE(HIWORD(g)) == 127) return wrong(d, IDC_GATEWAY, IDS_BADIP, gw);
            if (!c->dhcp && number(ip, &a) && number(mask, &m)) {
                if ((a ^ g) & m) return wrong(d, IDC_GATEWAY, IDS_GATEWAY, gw);
                if (a == g && say(d, IDS_OWNGATEWAY, NULL, MB_YESNO | MB_ICONEXCLAMATION) != IDYES) { SetFocus(GetDlgItem(d, IDC_GATEWAY)); return FALSE; }
            }
        }
        for (i = 0; i < 2; i++) if (*w[i] && !number(w[i], &a)) return wrong(d, i ? IDC_WINS2 : IDC_WINS1, IDS_BADADDR, NULL);
        if (*w[1] && !*w[0]) return wrong(d, IDC_WINS1, IDS_WINS1, NULL);
    }
    if (!c->dhcp) {
        if (number(ip, &a)) { copy(c->ip[0], ip, sizeof(IPTEXT)); copy(c->mask[0], mask, sizeof(IPTEXT)); if (!c->nip) c->nip = 1; }
        else if (c->nip == 1) { c->nip = 0; memset(c->ip[0], 0, sizeof(IPTEXT)); memset(c->mask[0], 0, sizeof(IPTEXT)); }
    }
    if (number(gw, &g)) { copy(c->gw[0], gw, sizeof(IPTEXT)); if (!c->ngw) c->ngw = 1; }
    else if (!*gw && c->ngw) { c->ngw--; for (i = 0; i < c->ngw; i++) copy(c->gw[i], c->gw[i + 1], sizeof(IPTEXT)); memset(c->gw[i], 0, sizeof(IPTEXT)); }
    for (i = 0; i < 2; i++) if (!*w[i] || number(w[i], &a)) copy(c->wins[i], w[i], sizeof(IPTEXT));
    return TRUE;
}
BOOL FAR PASCAL __export __loadds MainProc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    int i;
    switch (msg) {
    case WM_INITDIALOG:
        topic = 50270L;
        begin(d);
        for (i = 0; i < work.ncard; i++) SendDlgItemMessage(d, IDC_ADAPTER, CB_ADDSTRING, 0, (LPARAM)(LPSTR)work.card[i].text);
        SendDlgItemMessage(d, IDC_ADAPTER, CB_SETCURSEL, cur, 0);
        show(d);
        return TRUE;
    case WM_CTLCOLOR: return (BOOL)grey(d, (HDC)wp, lp);
    case WM_COMMAND:
        switch (wp) {
        case IDC_ADAPTER:
            if (HIWORD(lp) != CBN_SELCHANGE) return TRUE;
            i = (int)SendDlgItemMessage(d, IDC_ADAPTER, CB_GETCURSEL, 0, 0);
            if (i == cur || i < 0) return TRUE;
            if (!take(d, work.card[cur].nip != 0)) { SendDlgItemMessage(d, IDC_ADAPTER, CB_SETCURSEL, cur, 0); return TRUE; }
            cur = i;
            show(d);
            return TRUE;
        case IDC_DHCP:
            i = IsDlgButtonChecked(d, IDC_DHCP);
            if (i && say(d, IDS_DHCP, NULL, MB_YESNO | MB_ICONEXCLAMATION) != IDYES) i = FALSE;
            take(d, FALSE);
            work.card[cur].dhcp = i;
            show(d);
            return TRUE;
        case IDC_IP: if (HIWORD(lp) == EN_KILLFOCUS) proposemask(d, IDC_IP, IDC_MASK); return TRUE;
        case IDC_DNS: dialog(d, IDD_DNS, DnsProc); topic = 50270L; return TRUE;
        case IDC_ADV: take(d, FALSE); if (dialog(d, IDD_ADV, AdvProc) == 1) show(d); topic = 50270L; return TRUE;
        case IDOK:
            if (!take(d, TRUE)) return TRUE;
            for (i = 0; i < work.ncard; i++) if (!work.card[i].dhcp && !work.card[i].nip) {     /* (one that was not looked at) */
                cur = i;
                SendDlgItemMessage(d, IDC_ADAPTER, CB_SETCURSEL, i, 0);
                show(d);
                wrong(d, IDC_IP, IDS_NOIP, work.card[i].text);
                return TRUE;
            }
            EndDialog(d, 1);
            return TRUE;
        case IDCANCEL: EndDialog(d, 0); return TRUE;
        }
    }
    return common(d, msg, wp, lp);
}
/** @brief The dialogs. @return TRUE: the settings changed */
static BOOL configure(void)
{
    HWND parent = GetActiveWindow();    /* (Setup does not say which) */
    LOGFONT f;
    int r;
    if (!set.ncard) { say(parent, IDS_NOCARD, NULL, MB_OK | MB_ICONEXCLAMATION); return FALSE; }
    memset(&f, 0, sizeof f);
    f.lfHeight = -13; f.lfWeight = 400; f.lfPitchAndFamily = VARIABLE_PITCH | FF_SWISS; lstrcpy(f.lfFaceName, "Helv");
    small = CreateFontIndirect(&f);
    work = set;
    cur = 0;
    inside = TRUE;
    r = dialog(parent, IDD_MAIN, MainProc);
    inside = FALSE;
    DeleteObject(small);
    if (r != 1 || !memcmp(&set, &work, sizeof set)) return FALSE;
    set = work;
    return TRUE;
}

/* ---- Program Manager's group ---- */

HDDEDATA FAR PASCAL __export __loadds DdeProc(UINT t, UINT f, HCONV c, HSZ a, HSZ b, HDDEDATA d, DWORD x, DWORD y)
{
    (void)t; (void)f; (void)c; (void)a; (void)b; (void)d; (void)x; (void)y;
    return 0;
}
/** @brief The group with TCP/IP's programs. @return FALSE: there is none */
static BOOL group(void)
{
    static const char *const cmd[] = { "[CreateGroup(TCP/IP-32)]", "[ShowGroup(TCP/IP-32,1)]", "[ReplaceItem(FTP)]", "[AddItem(ftp.exe,FTP)]", "[ReplaceItem(TELNET)]", "[AddItem(telnet.exe,TELNET)]", 0 };
    DWORD id = 0;
    HSZ s;
    HCONV c;
    BOOL ok = FALSE;
    int i;
    if (DdeInitialize(&id, DdeProc, APPCMD_CLIENTONLY, 0)) return FALSE;
    s = DdeCreateStringHandle(id, "PROGMAN", CP_WINANSI);
    if ((c = DdeConnect(id, s, s, NULL)) != 0) {
        for (i = 0; cmd[i]; i++) {
            BOOL done = DdeClientTransaction((void FAR *)(LPSTR)cmd[i], lstrlen(cmd[i]) + 1, c, 0, 0, XTYP_EXECUTE, 10000, NULL) != 0;
            if (!i) ok = done;
        }
        DdeDisconnect(c);
    }
    DdeFreeStringHandle(id, s);
    DdeUninitialize(id);
    return ok;
}

/** @brief Network Setup's calls. @param session its handle, for its functions
 *  @param unused the protocol's number @return see the messages above */
DWORD FAR PASCAL __export __loadds NWSPROC(WORD session, WORD msg, WORD unused, DWORD lp)
{
    OFSTRUCT of;
    BOOL first;
    LPSTR p;
    (void)unused;
    nws = session;
    if (msg == NWS_VERSION) return CANSETUP;
    if (msg != NWS_BEGIN && msg != NWS_SETUP && msg != NWS_WRITE && msg != NWS_BOUND) return 0;
    if (inside) return msg == NWS_SETUP ? CANCELLED : 0;
    p = NWSGETSYSTEMINI(nws); copy(sys, p ? p : (LPSTR)"", sizeof sys);
    p = NWSGETPROTOCOLINI(nws); copy(prot, p ? p : (LPSTR)"", sizeof prot);
    if (msg == NWS_BEGIN) {
        GetWindowsDirectory(def, sizeof def - 13); lstrcat(def, def[lstrlen(def) - 1] == '\\' ? "MSTCP32.DEF" : "\\MSTCP32.DEF");
        if (!sys[0] || OpenFile(sys, &of, OF_EXIST) == HFILE_ERROR) return E_SYSTEM;
        load(&set);
        return 0;
    }
    if (!ip_register(inst)) return msg == NWS_WRITE ? RESTART : CANCELLED;
    if (msg == NWS_BOUND) {
        first = !set.ncard;             /* (its cards are looked for only at 203 and 204) */
        if (LOWORD(lp) != 1 || !first) return 0;
        return group() || say(GetActiveWindow(), IDS_NOGROUP, NULL, MB_YESNO | MB_ICONEXCLAMATION) == IDYES ? 0 : 904;
    }
    if (msg == NWS_SETUP) {
        cards(&set);
        return configure() ? 0 : CANCELLED;
    }
    if (cards(&set)) configure();       /* a new card without an address */
    if (!set.ncard) { removed(); return RESTART; }
    return RESTART | store(&set);
}

/** @brief The library's start (shell/cpl/libentry.asm). */
int __cdecl __far cpl_libmain(HINSTANCE hi) { inst = hi; return 1; }
