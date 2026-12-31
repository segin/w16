/**
 * @file w16net.c
 * @brief W16NET.DRV, w16's network driver (SYSTEM.INI [boot] network.drv=; ARCHITECTURE.md 24a): what USER's
 * WNet functions, File Manager and the Control Panel need of a network: connections made, ended and named, and boxes
 * to look for them.
 *
 * It asks the redirector (VREDIR.386, or one of DOS) through DOS: INT 21h AH=5Fh and INT 2Fh AH=11h, in real mode
 * (DPMI 0300h) with everything they point to in a block of DOS's memory, for DOS's own redirector interface is all
 * that the two have in common. Other computers' lists come by the Remote Administration Protocol.
 *
 * Interface: Windows 3.1 DDK, network drivers. A driver runs on its callers' stacks: SS is not DS.
 */
#include <windows.h>
#include <string.h>
#include "w16net.h"

#ifndef WNTYPE_DRIVE
#define WNTYPE_DRIVE 1
#define WNTYPE_PRINTER 3
#endif

#define NET UINT WINAPI __loadds
#define PATHROOM 128
#define NAMEROOM 16
#define SHAREROOM 13
#define SERVER_TYPE 2L                  /* kinds of computer: those with a server, */
#define DOMAIN_TYPE 0x80000000L         /* or the workgroups instead */
#define LISTROOM 0x3000                 /* for an answer */
#define E_BADPASS 86
#define E_ACCESS 5
#define E_DENIED 65

static HINSTANCE inst;
static WORD last_error;                 /* DOS's or the network's, for WNetGetError */

/* ---- DOS ---- */

#pragma pack(push, 1)
static struct { DWORD di, si, bp, zero, bx, dx, cx, ax; WORD flags, es, ds, fs, gs, ip, cs, sp, ss; } m;
#pragma pack(pop)
static DWORD block;                     /* GlobalDosAlloc's: selector, segment */
static LPSTR mem;                       /* the block */
static WORD mem_size;
#define SEG HIWORD(block)
/** @brief A real-mode address in the block */
#define REAL(at) MAKELONG(at, SEG)
#define PUT_W(at, v) (*(WORD FAR *)(mem + (at)) = (WORD)(v))
#define PUT_D(at, v) (*(DWORD FAR *)(mem + (at)) = (DWORD)(v))
#define GET_W(at) (*(WORD FAR *)(mem + (at)))
#define GET_D(at) (*(DWORD FAR *)(mem + (at)))

static WORD dpmi_int(WORD n, void FAR *regs);
#pragma aux dpmi_int = "xor cx, cx" "mov ax, 0300h" "int 31h" "sbb ax, ax" parm [bx] [es di] value [ax] modify [cx];

/** @brief A block of DOS's memory, zeroed, for the calls up to mem_free(). It is taken only as long as it is needed. */
static BOOL mem_get(WORD size)
{
    if ((block = GlobalDosAlloc(size)) == 0) return FALSE;
    mem = (LPSTR)MAKELP(LOWORD(block), 0);
    mem_size = size;
    _fmemset(mem, 0, size);
    _fmemset(&m, 0, sizeof m);
    m.ds = m.es = SEG;
    m.flags = 0x200;
    return TRUE;
}

static void mem_free(void)
{
    _fmemset(mem, 0, mem_size);         /* (passwords) */
    GlobalDosFree(LOWORD(block));
}

/** @brief @return DOS's error, 0: none */
static WORD ask(WORD number, WORD ax)
{
    m.ax = ax;
    m.sp = m.ss = 0;
    if (dpmi_int(number, &m)) return 8;
    return m.flags & 1 ? (WORD)m.ax : 0;
}

/** @brief The error as the WNet functions have them; the network's own is kept for WNetGetError. */
static WORD wn(WORD e)
{
    if (!e) return WN_SUCCESS;
    last_error = e;
    switch (e) {
    case 8: return WN_OUT_OF_MEMORY;
    case E_BADPASS: return WN_BAD_PASSWORD;
    case E_ACCESS: case E_DENIED: return WN_ACCESS_DENIED;
    case 53: case 67: return WN_BAD_NETNAME;
    case 15: return WN_BAD_LOCALNAME;
    case 85: return WN_ALREADY_CONNECTED;
    case 2250: return WN_NOT_CONNECTED;
    case 2401: return WN_OPEN_FILES;
    }
    return WN_NET_ERROR;
}

static BOOL is_there(void)
{
    BOOL yes;
    if (!mem_get(0x20)) return FALSE;
    yes = !ask(0x21, 0x5F30);           /* the redirector's version */
    mem_free();
    return yes;
}

/** @brief A device's name as DOS has it, capitals, "LPT1" without a colon. @return is it one? */
static BOOL device(LPSTR out, LPCSTR in)
{
    int n;
    if (!in) return FALSE;
    lstrcpyn(out, in, 8);
    AnsiUpper(out);
    n = lstrlen(out);
    if (n == 2 && out[1] == ':' && out[0] >= 'A' && out[0] <= 'Z') return TRUE;
    if (n && out[n - 1] == ':') out[--n] = 0;
    return n == 4 && !_fmemcmp(out, "LPT", 3) && out[3] >= '1' && out[3] <= '9';
}

/* ---- connections ---- */

/** @brief Connection number i. @param name 16, @param path 128 characters @return is there one? */
static BOOL use_get(WORD i, LPSTR name, LPSTR path)
{
    BOOL yes;
    if (!mem_get(0xA0)) return FALSE;
    m.si = 0;
    m.di = 0x10;
    m.bx = i;
    if ((yes = !ask(0x21, 0x5F02)) != 0) {
        lstrcpyn(name, mem, NAMEROOM);
        lstrcpyn(path, mem + 0x10, PATHROOM);
    }
    mem_free();
    return yes;
}

/** @brief @return DOS's error */
static WORD use_add(LPCSTR name, LPCSTR path, LPCSTR password)
{
    WORD e;
    if (!mem_get(0x100)) return 8;
    lstrcpyn(mem, name, 16);
    lstrcpyn(mem + 0x10, path, PATHROOM);
    AnsiUpper(mem + 0x10);
    AnsiToOem(mem + 0x10, mem + 0x10);
    lstrcpyn(mem + 0x10 + lstrlen(mem + 0x10) + 1, password ? password : "", 32);
    m.di = 0x10;
    m.bx = name[1] == ':' ? 4 : 3;
    e = ask(0x21, 0x5F03);
    mem_free();
    return e;
}

/** @brief How many files are open on it (NetUseGetInfo, level 1) */
static WORD use_opens(LPCSTR name)
{
    WORD n;
    if (!mem_get(0x200)) return 0;
    PUT_D(0, REAL(0x20));
    PUT_W(4, 1);
    PUT_D(6, REAL(0x100));
    PUT_W(10, 0x100);
    lstrcpyn(mem + 0x20, name, 16);
    n = ask(0x21, 0x5F49) ? 0 : GET_W(0x100 + 0x16);
    mem_free();
    return n;
}

static WORD use_cancel(LPCSTR name)
{
    WORD e;
    if (!mem_get(0x90)) return 8;
    lstrcpyn(mem, name, PATHROOM);
    e = ask(0x21, 0x5F04);
    mem_free();
    return e;
}

/** @brief Who is logged on; else who SYSTEM.INI says works here */
static void user_name(LPSTR out)
{
    out[0] = 0;
    if (mem_get(0x20)) {
        m.cx = 21;
        if (!ask(0x2F, 0x1180)) lstrcpyn(out, mem, 21);
        mem_free();
    }
    if (!out[0]) GetPrivateProfileString("Network", "UserName", "", out, 21, "SYSTEM.INI");
}

static WORD log_on(LPCSTR name, LPCSTR password)
{
    WORD e;
    if (!mem_get(0x40)) return 8;
    lstrcpyn(mem, name, 21);
    lstrcpyn(mem + lstrlen(mem) + 1, password, 17);
    e = ask(0x2F, 0x1181);
    mem_free();
    return e;
}

/* ---- the DDK's functions ---- */

/** @brief Nobody is logged on here: a server that knows its users (Samba) refuses a name without a password, but shows
 * its lists to nobody in particular. The password box logs on. */
NET Enable(void) { return is_there(); }

NET Disable(void) { return 1; }

NET WNetGetCaps(WORD what)
{
    switch (what) {
    case 1: return 0x030D;              /* the interface's version: with boxes */
    case 2: return 0x0100;              /* a network of MS-Net's kind */
    case 3: return 0x0100;              /* this driver's */
    }
    if (!is_there()) return 0;          /* (no redirector: nothing is offered) */
    switch (what) {
    case 4: return 1;                   /* the user's name */
    case 6: return 0x0017;              /* connections made, ended, named, browsed for */
    case 8: return 0x000C;              /* the boxes to connect and disconnect */
    case 10: return 3;                  /* errors and their words */
    }
    return 0;
}

NET WNetGetConnection(LPSTR local, LPSTR remote, UINT FAR *size)
{
    char want[8], name[NAMEROOM], path[PATHROOM];
    WORD i, n;
    if (!size) return WN_BAD_POINTER;
    if (!device(want, local)) return WN_BAD_VALUE;
    for (i = 0; use_get(i, name, path); i++) {
        if (lstrcmpi(name, want)) continue;
        n = lstrlen(path) + 1;
        if (n > *size) { *size = n; return WN_MORE_DATA; }
        lstrcpy(remote, path);
        *size = n;
        return WN_SUCCESS;
    }
    return WN_NOT_CONNECTED;
}

NET WNetAddConnection(LPSTR path, LPSTR password, LPSTR local)
{
    char name[8];
    if (!path || path[0] != '\\' || path[1] != '\\') { last_error = 67; return WN_BAD_NETNAME; }
    if (!device(name, local)) { last_error = 15; return WN_BAD_LOCALNAME; }
    return wn(use_add(name, path, password));
}

/** @brief One device @param force open files do not matter */
static WORD cancel(LPCSTR name, BOOL force)
{
    if (!force && use_opens(name)) return wn(2401);
    return wn(use_cancel(name));
}

NET WNetCancelConnection(LPSTR name, BOOL force)
{
    char want[8], local[NAMEROOM], path[PATHROOM];
    WORD i, r = WN_NOT_CONNECTED;
    if (!name) return WN_BAD_POINTER;
    if (name[0] != '\\') {
        if (!device(want, name)) return WN_BAD_VALUE;
        for (i = 0; use_get(i, local, path); i++) if (!lstrcmpi(local, want)) return cancel(want, force);
        last_error = 2250;
        return WN_NOT_CONNECTED;
    }
    for (i = 0; use_get(i, local, path); )      /* (all that lead there) */
        if (local[0] && !lstrcmpi(path, name)) {
            if ((r = cancel(local, force)) != WN_SUCCESS) return r;
        } else
            i++;
    return r;
}

NET WNetGetUser(LPSTR out, UINT FAR *size)
{
    char user[24];
    WORD n;
    if (!size) return WN_BAD_POINTER;
    user_name(user);
    if (!user[0]) return WN_BAD_USER;
    n = lstrlen(user) + 1;
    if (n > *size) { *size = n; return WN_MORE_DATA; }
    lstrcpy(out, user);
    *size = n;
    return WN_SUCCESS;
}

NET WNetGetError(UINT FAR *e)
{
    if (!e) return WN_BAD_POINTER;
    *e = last_error;
    return WN_SUCCESS;
}

/** @brief The words for the network's error e */
static void words(WORD e, LPSTR out)
{
    static const struct { WORD e; char text[92]; } all[] = {
        { 5, "You do not have access to this." },
        { 8, "There is not enough memory." },
        { 51, "This computer does not answer." },
        { 53, "There is no computer of this name on the network." },
        { 54, "The network is busy. Try it again." },
        { 55, "What was asked for is no longer there." },
        { 59, "A network error has occurred." },
        { 64, "The other computer has ended the connection." },
        { 65, "You do not have access to this." },
        { 66, "This is not a resource of that kind." },
        { 67, "The computer shares nothing of this name." },
        { 71, "The other computer takes no more connections now." },
        { 85, "This drive or printer port is connected already." },
        { 86, "The password is not right." },
        { 2401, "Files are open on this connection." },
        { 0x17E6, "No computer keeps a list of this workgroup now. Type the path instead." },
    };
    int i;
    for (i = 0; i < sizeof all / sizeof *all; i++) if (all[i].e == e) { lstrcpy(out, all[i].text); return; }
    wsprintf(out, "The network reports error %u.", e);
}

NET WNetGetErrorText(WORD e, LPSTR out, UINT FAR *size)
{
    char t[100];
    WORD n;
    if (!size) return WN_BAD_POINTER;
    words(e, t);
    n = lstrlen(t) + 1;
    if (n > *size) { *size = n; return WN_MORE_DATA; }
    lstrcpy(out, t);
    *size = n;
    return WN_SUCCESS;
}

/* ---- who is there, and what they share ---- */

/** @brief A name, and after a tab what is said of it, as a line of a list */
static void add_line(HWND list, LPCSTR name, LPCSTR text)
{
    char t[80];
    lstrcpyn(t, name, 20);
    OemToAnsi(t, t);
    if (text && *text) {
        int n = lstrlen(t);
        t[n++] = '\t';
        lstrcpyn(t + n, text, sizeof t - n);
        OemToAnsi(t + n, t + n);
    }
    SendMessage(list, LB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
}

/** @brief The computers of a workgroup (or, with DOMAIN_TYPE, the workgroups) into a list.
 * @param group "": this computer's @return the network's error */
static WORD list_hosts(HWND list, LPCSTR group, DWORD kinds)
{
    WORD e, i, n;
    if (!mem_get(0x40 + LISTROOM)) return 8;
    PUT_W(0, 1);
    PUT_D(2, REAL(0x40));
    PUT_W(6, LISTROOM);
    PUT_D(8, kinds);
    if (*group) {
        lstrcpyn(mem + 0x20, group, NAMEROOM);
        PUT_D(0x0C, REAL(0x20));
    }
    e = ask(0x21, 0x5F53);
    n = (WORD)m.bx;
    if (!e || e == 234)
        for (e = 0, i = 0; i < n && 0x40 + (i + 1) * 26 < 0x40 + LISTROOM; i++) {
            WORD at = 0x40 + i * 26, text = LOWORD(GET_D(at + 22));
            if (kinds == DOMAIN_TYPE) {
                char t[20];
                wsprintf(t, "[%s]", (LPSTR)(mem + at));
                add_line(list, t, NULL);
            } else
                add_line(list, mem + at, text >= 0x40 && text < 0x40 + LISTROOM ? mem + text : NULL);
        }
    mem_free();
    return e;
}

/** @brief What a computer shares (NetShareEnum, level 1: LAN Manager's Remote Administration Protocol)
 * @param server "\\COMPUTER" @param type a WNTYPE_ */
static WORD list_shares(HWND list, LPCSTR server, WORD type)
{
    static const char request[] = "\0\0WrLeh\0B13BWz\0\1\0";
    enum { NAME = 0x40, ASK = 0x80, REPLY = 0xC0, DATA = 0x100 };
    WORD e, i, n, base;
    if (!mem_get(DATA + LISTROOM)) return 8;
    wsprintf(mem + NAME, "%s\\PIPE\\LANMAN", server);
    AnsiUpper(mem + NAME);
    AnsiToOem(mem + NAME, mem + NAME);
    _fmemcpy(mem + ASK, request, sizeof request - 1);
    PUT_W(ASK + sizeof request - 1, LISTROOM);
    PUT_D(0, REAL(NAME));
    PUT_D(8, REAL(ASK));
    PUT_D(0x14, REAL(REPLY));
    PUT_D(0x18, REAL(DATA));
    PUT_W(0x1C, sizeof request + 1);
    PUT_W(0x20, 8);
    PUT_W(0x22, LISTROOM);
    PUT_D(0x28, 5000);
    m.bx = 0xFFFF;
    if (!(e = ask(0x21, 0x5F3D))) e = GET_W(REPLY);
    if (!e || e == 234)
        for (e = 0, i = 0, n = GET_W(REPLY + 4), base = GET_W(REPLY + 2); i < n && (i + 1) * 20 < LISTROOM; i++) {
            WORD at = DATA + i * 20, kind = GET_W(at + 14), text = LOWORD(GET_D(at + 16)) - base;
            int l = lstrlen(mem + at);
            if (kind != (type == WNTYPE_PRINTER) || !l || mem[at + l - 1] == '$') continue;
            add_line(list, mem + at, GET_D(at + 16) && text < LISTROOM ? mem + DATA + text : NULL);
        }
    mem_free();
    return e;
}

/* ---- the password box ---- */

static LPSTR pw_path, pw_user, pw_text;

BOOL CALLBACK __loadds __export password_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    char t[PATHROOM + 32];
    (void)lp;
    if (msg == WM_INITDIALOG) {
        wsprintf(t, "%s needs a password.", pw_path);
        SetDlgItemText(h, ID_STATUS, t);
        SendDlgItemMessage(h, ID_USER, EM_LIMITTEXT, 20, 0);
        SendDlgItemMessage(h, ID_PASSWORD, EM_LIMITTEXT, 14, 0);
        SetDlgItemText(h, ID_USER, pw_user);
        SetFocus(GetDlgItem(h, pw_user[0] ? ID_PASSWORD : ID_USER));
        return FALSE;
    }
    if (msg != WM_COMMAND || wp != IDOK && wp != IDCANCEL) return FALSE;
    if (wp == IDOK) {
        GetDlgItemText(h, ID_USER, pw_user, 21);
        GetDlgItemText(h, ID_PASSWORD, pw_text, 15);
    }
    EndDialog(h, wp == IDOK);
    return TRUE;
}

/** @brief Asks for a password, for a share or for the user, and logs on with it. @return FALSE: cancelled */
static BOOL ask_password(HWND owner, LPSTR path, LPSTR password)
{
    char user[24];
    user_name(user);
    pw_path = path;
    pw_user = user;
    pw_text = password;
    if (DialogBox(inst, MAKEINTRESOURCE(DLG_PASSWORD), owner, (DLGPROC)password_proc) != 1) return FALSE;
    if (user[0]) log_on(user, password);
    return TRUE;
}

static BOOL wants_password(WORD e) { return e == E_BADPASS || e == E_ACCESS || e == E_DENIED || e == 2202; }

/* ---- the boxes for a path ---- */

static struct box { WORD type; LPSTR path; char group[NAMEROOM + 4]; char device[8]; BOOL connect; } box;
#define WM_LOOK (WM_USER + 1)
#define HISTORY 8
static const char history[] = "w16 Network Paths";
static int box_tab = 72;                /* where a line's second part begins, in dialog units */

static void tell(HWND h, WORD e)
{
    char t[100];
    t[0] = 0;
    if (e) words(e, t);
    SetDlgItemText(h, ID_STATUS, t);
}

/** @brief A list's selected line up to its tab */
static BOOL chosen(HWND h, int id, LPSTR out)
{
    char t[84];
    int i = (int)SendDlgItemMessage(h, id, LB_GETCURSEL, 0, 0);
    LPSTR p;
    if (i < 0) return FALSE;
    SendDlgItemMessage(h, id, LB_GETTEXT, i, (LPARAM)(LPSTR)t);
    for (p = t; *p && *p != '\t'; p++) ;
    *p = 0;
    lstrcpyn(out, t, 24);
    return TRUE;
}

/** @brief The computers of box.group, then the other workgroups */
static void show_hosts(HWND h)
{
    HWND list = GetDlgItem(h, ID_HOSTS);
    HCURSOR old = SetCursor(LoadCursor(NULL, IDC_WAIT));
    char t[60];
    WORD e;
    SendMessage(list, WM_SETREDRAW, FALSE, 0);
    SendMessage(list, LB_RESETCONTENT, 0, 0);
    SendDlgItemMessage(h, ID_SHARES, LB_RESETCONTENT, 0, 0);
    e = list_hosts(list, box.group, SERVER_TYPE);
    list_hosts(list, "", DOMAIN_TYPE);
    SendMessage(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, NULL, TRUE);
    if (box.group[0]) wsprintf(t, "&Computers of %s:", (LPSTR)box.group); else lstrcpy(t, "&Computers:");
    SetDlgItemText(h, ID_HOSTSLABEL, t);
    tell(h, e);
    SetCursor(old);
}

static void show_shares(HWND h, LPSTR server)
{
    HWND list = GetDlgItem(h, ID_SHARES);
    HCURSOR old = SetCursor(LoadCursor(NULL, IDC_WAIT));
    char password[16];
    WORD e;
    SendMessage(list, LB_RESETCONTENT, 0, 0);
    UpdateWindow(list);
    while ((e = list_shares(list, server, box.type)) != 0 && wants_password(e)) if (!ask_password(h, server, password)) break;
    _fmemset(password, 0, sizeof password);
    tell(h, e);
    SetCursor(old);
}

static void remember(LPSTR path)
{
    char key[4], t[PATHROOM], old[PATHROOM];
    int i;
    lstrcpy(t, path);
    lstrcpy(key, "1");
    for (i = 1; i <= HISTORY; i++) {    /* the newest first; it was somewhere in the list before */
        key[0] = '0' + i;
        GetProfileString(history, key, "", old, sizeof old);
        WriteProfileString(history, key, t);
        if (!lstrcmpi(old, path) || !old[0]) break;
        lstrcpy(t, old);
    }
}

/** @brief Drives, or ports, that are free. @return the first */
static void fill_devices(HWND h)
{
    HWND c = GetDlgItem(h, ID_DEVICE);
    char t[8], name[NAMEROOM], path[PATHROOM];
    BOOL used;
    WORD i, k;
    for (i = 0; i < (box.type == WNTYPE_PRINTER ? 3 : 26); i++) {
        if (box.type == WNTYPE_PRINTER) wsprintf(t, "LPT%d", i + 1);
        else {
            if (i < 2 || GetDriveType(i)) continue;
            wsprintf(t, "%c:", 'A' + i);
        }
        for (used = FALSE, k = 0; use_get(k, name, path); k++) used |= !lstrcmpi(name, t);
        if (!used) SendMessage(c, CB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
    }
    SendMessage(c, CB_SETCURSEL, 0, 0);
}

/** @brief A path that is a computer alone gets its shares listed. @return was it one? */
static BOOL only_computer(HWND h)
{
    char t[PATHROOM];
    int n;
    GetDlgItemText(h, ID_PATH, t, 28);
    n = lstrlen(t);
    if (n > 3 && t[n - 1] == '\\') t[--n] = 0;
    if (n < 3 || t[0] != '\\' || t[1] != '\\' || strchr(t + 2, '\\')) return FALSE;
    AnsiUpper(t);
    SetDlgItemText(h, ID_PATH, t);
    SendDlgItemMessage(h, ID_HOSTS, LB_SETCURSEL, (WPARAM)-1, 0);
    show_shares(h, t);
    SetFocus(GetDlgItem(h, ID_SHARES));
    return TRUE;
}

/** @brief OK in the box to connect. @return is it done? */
static BOOL do_connect(HWND h)
{
    char path[PATHROOM], password[16], t[PATHROOM + 110], key[12];
    WORD e;
    HCURSOR old;
    GetDlgItemText(h, ID_PATH, path, sizeof path);
    GetDlgItemText(h, ID_DEVICE, box.device, sizeof box.device);
    if (!box.device[0] || path[0] != '\\' || path[1] != '\\' || !strchr(path + 2, '\\')) {
        MessageBox(h, box.device[0] ? "Type a path like \\\\COMPUTER\\NAME, or choose one from the lists." : "No drive letter is free.",
                   "Connect", MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    old = SetCursor(LoadCursor(NULL, IDC_WAIT));
    password[0] = 0;
    while ((e = use_add(box.device, path, password)) != 0 && wants_password(e))
        if (!ask_password(h, path, password)) { SetCursor(old); return FALSE; }
    _fmemset(password, 0, sizeof password);
    SetCursor(old);
    if (e) {
        words(e, t);
        MessageBox(h, t, "Connect", MB_OK | MB_ICONEXCLAMATION);
        return FALSE;
    }
    remember(path);
    /* (USER makes WIN.INI [Network]'s connections again when Windows starts) */
    lstrcpy(key, box.device);
    WriteProfileString("Network", key, IsDlgButtonChecked(h, ID_KEEP) ? path : NULL);
    return TRUE;
}

BOOL CALLBACK __loadds __export path_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    char t[PATHROOM], host[28];
    int i;
    switch (msg) {
    case WM_INITDIALOG:
        SendDlgItemMessage(h, ID_HOSTS, LB_SETTABSTOPS, 1, (LPARAM)(int FAR *)&box_tab);
        SendDlgItemMessage(h, ID_SHARES, LB_SETTABSTOPS, 1, (LPARAM)(int FAR *)&box_tab);
        SendDlgItemMessage(h, ID_PATH, CB_LIMITTEXT, PATHROOM - 1, 0);
        for (i = 1; i <= HISTORY; i++) {
            char key[4];
            key[0] = '0' + i;
            key[1] = 0;
            if (GetProfileString(history, key, "", t, sizeof t)) SendDlgItemMessage(h, ID_PATH, CB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
        }
        if (box.connect) {
            if (box.type == WNTYPE_PRINTER) {
                SetWindowText(h, "Connect Network Printer");
                SetDlgItemText(h, ID_DEVLABEL, "&Port:");
            }
            fill_devices(h);
            CheckDlgButton(h, ID_KEEP, 1);
        }
        SetFocus(GetDlgItem(h, ID_PATH));
        PostMessage(h, WM_LOOK, 0, 0L);
        return FALSE;
    case WM_LOOK:                       /* (the box is on the screen first: the network may take a while) */
        UpdateWindow(h);
        show_hosts(h);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case ID_HOSTS:
            if (HIWORD(lp) != LBN_SELCHANGE && HIWORD(lp) != LBN_DBLCLK || !chosen(h, ID_HOSTS, host)) break;
            if (host[0] == '[') {       /* another workgroup */
                if (HIWORD(lp) != LBN_DBLCLK) break;
                i = lstrlen(host);
                host[i - 1] = 0;
                lstrcpyn(box.group, host + 1, sizeof box.group);
                show_hosts(h);
                break;
            }
            if (HIWORD(lp) != LBN_SELCHANGE) break;
            wsprintf(t, "\\\\%s", (LPSTR)host);
            SetDlgItemText(h, ID_PATH, t);
            show_shares(h, t);
            break;
        case ID_SHARES:
            if (HIWORD(lp) != LBN_SELCHANGE && HIWORD(lp) != LBN_DBLCLK || !chosen(h, ID_SHARES, host)) break;
            {
                char server[PATHROOM];
                LPSTR p;
                GetDlgItemText(h, ID_PATH, server, sizeof server);      /* (whose shares these are) */
                for (p = server + 2; *p && *p != '\\'; p++) ;
                *p = 0;
                wsprintf(t, "%s\\%s", (LPSTR)server, (LPSTR)host);
            }
            SetDlgItemText(h, ID_PATH, t);
            if (HIWORD(lp) == LBN_DBLCLK) PostMessage(h, WM_COMMAND, IDOK, 0L);
            break;
        case IDOK:
            if (only_computer(h)) break;
            if (box.connect) {
                if (do_connect(h)) EndDialog(h, 1);
            } else {
                GetDlgItemText(h, ID_PATH, t, sizeof t);
                if (!t[0]) break;
                lstrcpy(box.path, t);
                remember(t);
                EndDialog(h, 1);
            }
            break;
        case IDCANCEL: EndDialog(h, 0); break;
        }
        return TRUE;
    }
    return FALSE;
}

static WORD box_result(int r) { return r == 1 ? WN_SUCCESS : r == 0 ? WN_CANCEL : WN_OUT_OF_MEMORY; }

NET WNetBrowseDialog(HWND owner, WORD type, LPSTR path)
{
    if (!path) return WN_BAD_POINTER;
    if (type != WNTYPE_DRIVE && type != WNTYPE_PRINTER) return WN_BAD_VALUE;
    box.type = type;
    box.path = path;
    box.group[0] = 0;
    box.connect = FALSE;
    return box_result(DialogBox(inst, MAKEINTRESOURCE(DLG_BROWSE), owner, (DLGPROC)path_proc));
}

NET WNetConnectDialog(HWND owner, WORD type)
{
    if (type != WNTYPE_DRIVE && type != WNTYPE_PRINTER) return WN_NOT_SUPPORTED;
    box.type = type;
    box.group[0] = 0;
    box.connect = TRUE;
    return box_result(DialogBox(inst, MAKEINTRESOURCE(DLG_CONNECT), owner, (DLGPROC)path_proc));
}

/* ---- the box to disconnect ---- */

BOOL CALLBACK __loadds __export disconnect_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    char name[NAMEROOM], path[PATHROOM], t[PATHROOM + 100];
    int i, n, done = 0;
    WORD r;
    HWND list = GetDlgItem(h, ID_LIST);
    if (msg == WM_INITDIALOG) {
        n = 20;
        SendMessage(list, LB_SETTABSTOPS, 1, (LPARAM)(int FAR *)&n);
        if (box.type == WNTYPE_PRINTER) SetWindowText(h, "Disconnect Network Printer");
        for (i = 0; use_get(i, name, path); i++) {
            if (!name[0] || (name[1] == ':') != (box.type == WNTYPE_DRIVE)) continue;
            wsprintf(t, "%s\t%s", (LPSTR)name, (LPSTR)path);
            SendMessage(list, LB_ADDSTRING, 0, (LPARAM)(LPSTR)t);
        }
        SendMessage(list, LB_SETSEL, TRUE, 0);
        return TRUE;
    }
    if (msg != WM_COMMAND) return FALSE;
    if (wp == ID_LIST && HIWORD(lp) == LBN_DBLCLK) wp = IDOK;
    if (wp == IDCANCEL) { EndDialog(h, 0); return TRUE; }
    if (wp != IDOK) return FALSE;
    for (i = 0, n = (int)SendMessage(list, LB_GETCOUNT, 0, 0); i < n; i++) {
        LPSTR p;
        if (SendMessage(list, LB_GETSEL, i, 0) <= 0) continue;
        SendMessage(list, LB_GETTEXT, i, (LPARAM)(LPSTR)t);
        for (p = t; *p && *p != '\t'; p++) ;
        *p = 0;
        lstrcpyn(name, t, sizeof name);
        r = cancel(name, FALSE);
        if (r == WN_OPEN_FILES) {
            wsprintf(t, "Files are open on %s. What is not saved yet will be lost.\n\nDisconnect it all the same?", (LPSTR)name);
            if (MessageBox(h, t, "Disconnect", MB_YESNO | MB_DEFBUTTON2 | MB_ICONEXCLAMATION) != IDYES) continue;
            r = cancel(name, TRUE);
        }
        if (r != WN_SUCCESS) {
            words(last_error, t);
            MessageBox(h, t, "Disconnect", MB_OK | MB_ICONEXCLAMATION);
            continue;
        }
        WriteProfileString("Network", name, NULL);
        done++;
    }
    EndDialog(h, done ? 1 : 0);
    return TRUE;
}

NET WNetDisconnectDialog(HWND owner, WORD type)
{
    if (type != WNTYPE_DRIVE && type != WNTYPE_PRINTER) return WN_NOT_SUPPORTED;
    box.type = type;
    return box_result(DialogBox(inst, MAKEINTRESOURCE(DLG_DISCONNECT), owner, (DLGPROC)disconnect_proc));
}

/* ---- the library ---- */

int __cdecl __far net_libmain(HINSTANCE h)
{
    inst = h;
    return 1;
}

int WINAPI __loadds WEP(int how)
{
    (void)how;
    return 1;
}
