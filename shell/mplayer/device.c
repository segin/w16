/**
 * @file device.c
 * @brief w16 Media Player: the devices of SYSTEM.INI [mci], what is remembered of them, and opening one.
 */
#include "mplayer.h"

struct device devices[DEV_MAX + 1];
int device_count;

static const char ini[] = "MPLAYER.INI", options[] = "Options", remembered[] = "Devices";

/* ---- the list ---- */

/** @brief A number that changes with SYSTEM.INI and the sound hardware: 3.1's, so that one MPLAYER.INI does for both. */
static WORD setup_mark(void)
{
    OFSTRUCT of;
    WORD d = 0, t = 0;
    HFILE f = OpenFile("SYSTEM.INI", &of, OF_READ | OF_SHARE_DENY_NONE);
    if (f != HFILE_ERROR) {
        _asm {
            mov bx, f
            mov ax, 5700h
            int 21h
            jc none
            mov d, dx
            mov t, cx
        none:
        }
        _lclose(f);
    }
    return t + d + waveInGetNumDevs() + waveOutGetNumDevs() + midiOutGetNumDevs() + auxGetNumDevs() + midiInGetNumDevs();
}

static BOOL capability(UINT id, DWORD item)
{
    MCI_GETDEVCAPS_PARMS p;
    p.dwCallback = 0;
    p.dwReturn = 0;
    p.dwItem = item;
    return !mciSendCommand(id, MCI_GETDEVCAPS, MCI_GETDEVCAPS_ITEM, (DWORD)(LPVOID)&p) && p.dwReturn;
}

/** @brief Asks a driver what it is. @return FALSE: it is in use, ask again another time */
static BOOL ask_driver(struct device *d)
{
    MCI_OPEN_PARMS o;
    MCI_INFO_PARMS i;
    char name[128];
    DWORD e;
    _fmemset(&o, 0, sizeof o);
    o.lpstrDeviceType = d->key;
    d->can = 0;
    d->name[0] = 0;
    e = mciSendCommand(0, MCI_OPEN, MCI_OPEN_TYPE, (DWORD)(LPVOID)&o);
    if (e == MCIERR_DEVICE_OPEN || e == MCIERR_MUST_USE_SHAREABLE)
        return FALSE;
    if (e)
        return TRUE;
    if (capability(o.wDeviceID, MCI_GETDEVCAPS_CAN_PLAY))
        d->can |= DEV_PLAYS;
    if (capability(o.wDeviceID, MCI_GETDEVCAPS_COMPOUND_DEVICE)) {
        d->can |= DEV_COMPOUND;
        if (capability(o.wDeviceID, MCI_GETDEVCAPS_USES_FILES))
            d->can |= DEV_FILES;
    } else
        d->can |= DEV_SIMPLE;
    _fmemset(&i, 0, sizeof i);
    i.lpstrReturn = name;
    i.dwRetSize = sizeof name - 1;
    name[0] = 0;
    if (mciSendCommand(o.wDeviceID, MCI_INFO, MCI_INFO_PRODUCT, (DWORD)(LPVOID)&i) || !name[0])
        lstrcpy(name, d->key);
    lstrcpyn(d->name, name, sizeof d->name);
    mciSendCommand(o.wDeviceID, MCI_CLOSE, 0, 0);
    return TRUE;
}

/** @brief What MPLAYER.INI has of a device ("22, Sound"). @return FALSE: nothing */
static BOOL recall(struct device *d)
{
    char b[96], *p = b;
    if (!GetPrivateProfileString(remembered, d->key, "", b, sizeof b, ini))
        return FALSE;
    d->can = 0;
    while (*p == ' ') p++;
    for (; *p >= '0' && *p <= '9'; p++)
        d->can = d->can * 10 + *p - '0';
    while (*p == ',' || *p == ' ') p++;
    lstrcpyn(d->name, *p ? p : d->key, sizeof d->name);
    return TRUE;
}

/**
 * @brief The names of a section's keys.
 * @param file NULL: WIN.INI
 * @return near memory, each with its NUL, then one more; NULL: no memory
 */
static char *keys_of(LPCSTR section, LPCSTR file)
{
    UINT size = 512;
    char *b = NULL;
    for (;; size += 512) {
        UINT n;
        if (b)
            LocalFree((HLOCAL)b);
        b = (char NEAR *)LocalAlloc(LMEM_FIXED | LMEM_ZEROINIT, size);
        if (!b)
            return NULL;
        n = file ? GetPrivateProfileString(section, NULL, "", b, size - 1, file) : GetProfileString(section, NULL, "", b, size - 1);
        if (n < size - 4)
            return b;
    }
}

/**
 * @brief Makes the list, asking the drivers when SYSTEM.INI or the hardware has changed.
 * @param prev another copy, which has asked already
 * @return FALSE: no memory
 */
BOOL find_devices(HINSTANCE prev)
{
    char b[96], *keys, *k;
    BOOL ask = FALSE;
    if (!prev) {
        WORD mark = setup_mark();
        if ((WORD)GetPrivateProfileInt(options, "SysIni", 0, ini) != mark) {
            ask = TRUE;
            wsprintf(b, "%d", (int)mark);
            WritePrivateProfileString(options, "SysIni", b, ini);
        }
    }
    keys = keys_of("mci", "SYSTEM.INI");
    if (!keys)
        return FALSE;
    for (k = keys; *k; k += strlen(k) + 1) {
        struct device *d = &devices[device_count + 1];
        if (device_count == DEV_MAX)            /* (3.1 goes on over the table's end) */
            break;
        lstrcpyn(d->key, k, sizeof d->key);
        if (ask || !recall(d)) {
            if (!ask_driver(d))
                continue;
            wsprintf(b, "%u, %s", d->can, (LPSTR)d->name);
            WritePrivateProfileString(remembered, d->key, b, ini);
        }
        if (d->can & DEV_PLAYS)
            device_count++;
    }
    LocalFree((HLOCAL)keys);
    return TRUE;
}

/* ---- the Device menu ---- */

void devices_menu(HMENU bar)
{
    HMENU m = GetSubMenu(bar, 1);
    char b[80];
    int i;
    if (!device_count)
        return;
    DeleteMenu(m, CMD_DEVICE, MF_BYCOMMAND);
    for (i = 1; i <= device_count; i++) {
        wsprintf(b, devices[i].can & DEV_FILES ? "&%s..." : "&%s", (LPSTR)devices[i].name);
        AppendMenu(m, MF_STRING, CMD_DEVICE + i, b);
    }
}

static int current;                     /* the device that is open, as far as it is known */

/** @brief Checks the item of the device that is open. */
void check_device(void)
{
    MCI_SYSINFO_PARMS s;
    char key[80];
    HMENU m = GetMenu(wnd);
    int i;
    key[0] = 0;
    if (player) {
        _fmemset(&s, 0, sizeof s);
        s.lpstrReturn = key;
        s.dwRetSize = sizeof key;
        mciSendCommand(player, MCI_SYSINFO, MCI_SYSINFO_INSTALLNAME, (DWORD)(LPVOID)&s);
    }
    current = 0;
    for (i = 1; i <= device_count; i++) {
        if (!lstrcmpi(devices[i].key, key))
            current = i;
        CheckMenuItem(m, CMD_DEVICE + i, current == i ? MF_CHECKED : MF_UNCHECKED);
    }
}

/* ---- opening ---- */

/** @brief The files a device is for, as "*.mid;*.rmi", from WIN.INI [MCI Extensions]. @param size at least 4 */
static void files_of(const struct device *d, char *out, UINT size)
{
    char *keys = keys_of("MCI Extensions", NULL), *k, v[40];
    UINT n = 0;
    out[0] = 0;
    if (keys) {
        for (k = keys; *k; k += strlen(k) + 1) {
            GetProfileString("MCI Extensions", k, "", v, sizeof v);
            if (lstrcmpi(v, d->key) || n + strlen(k) + 4 > size)
                continue;
            n += wsprintf(out + n, n ? ";*.%s" : "*.%s", (LPSTR)k);
        }
        LocalFree((HLOCAL)keys);
    }
    if (!out[0])
        lstrcpy(out, "*.*");
}

static OPENFILENAME FAR *asked;         /* (while the Open box is up) */

/** @brief The lists are of no use for a device without files. */
static void open_controls(HWND w)
{
    static const int ids[] = { 0x442, 0x480, 0x460, 0x461, 0x440, 0x471 };
    int i, d = (int)SendDlgItemMessage(w, 0x470, CB_GETCURSEL, 0, 0) + 1;
    BOOL files = d < 1 || d > device_count || (devices[d].can & DEV_FILES);
    for (i = 0; i < (int)(sizeof ids / sizeof *ids); i++)
        EnableWindow(GetDlgItem(w, ids[i]), files);
}

/** @brief The Open box's hook: a device without files is chosen by its type alone. */
BOOL CALLBACK __export OpenHook(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_INITDIALOG)
        open_controls(w);
    else if (msg == WM_COMMAND && wp == 0x470 && HIWORD(lp) == CBN_SELCHANGE)
        open_controls(w);
    else if (msg == WM_COMMAND && wp == IDOK) {
        int d = (int)SendDlgItemMessage(w, 0x470, CB_GETCURSEL, 0, 0) + 1;
        if (d >= 1 && d <= device_count && !(devices[d].can & DEV_FILES)) {
            asked->nFilterIndex = d;
            asked->lpstrFile[0] = 0;
            PostMessage(w, WM_COMMAND, IDABORT, 1L);    /* (closes it as with OK) */
            return TRUE;
        }
    }
    return FALSE;
}

/** @brief The Open box, a device's files listed first. @param device 0: the one that is open, or all files
 * @return FALSE: nothing opened */
BOOL ask_medium(int device)
{
    OPENFILENAME o;
    HGLOBAL g = GlobalAlloc(GHND, 16384);
    LPSTR filter = (LPSTR)GlobalLock(g), f = filter;
    static char files[256];
    char path[PATH_MAX];
    FARPROC hook;
    BOOL ok;
    int i, d;
    if (!filter) {
        if (g) GlobalFree(g);
        say(text(TXT_MEMORY));
        return FALSE;
    }
    for (i = 1; i <= device_count; i++) {
        if (f - filter > 16384 - 700)           /* (more than fit are in the menu only) */
            break;
        if (devices[i].can & DEV_FILES) {
            files_of(&devices[i], files, sizeof files);
            f += wsprintf(f, "%s (%s)", (LPSTR)devices[i].name, (LPSTR)files) + 1;
            lstrcpy(f, files);
        } else {
            lstrcpy(f, devices[i].name);
            f += lstrlen(f) + 1;
            lstrcpy(f, " ");
        }
        f += lstrlen(f) + 1;
    }
    lstrcpy(f, text(TXT_ALLFILES));
    f += lstrlen(f) + 1;
    lstrcpy(f, "*.*");
    path[0] = 0;
    if (!device)
        device = current;
    _fmemset(&o, 0, sizeof o);
    o.lStructSize = sizeof o;
    o.hwndOwner = wnd;
    o.hInstance = inst;
    o.lpstrFilter = filter;
    o.nFilterIndex = device >= 1 && device < i ? device : i;
    o.lpstrFile = path;
    o.nMaxFile = sizeof path;
    o.lpstrTitle = "Open";
    o.Flags = OFN_HIDEREADONLY | OFN_ENABLEHOOK | OFN_ENABLETEMPLATE | OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
    o.lpTemplateName = "MciOpenDialog";
    hook = MakeProcInstance((FARPROC)OpenHook, inst);
    o.lpfnHook = (UINT (CALLBACK *)(HWND, UINT, WPARAM, LPARAM))hook;
    asked = &o;
    ok = GetOpenFileName(&o);
    asked = NULL;
    FreeProcInstance(hook);
    d = (int)o.nFilterIndex;
    if (d >= i)
        d = 0;
    GlobalUnlock(g);
    GlobalFree(g);
    if (!ok)
        return FALSE;
    UpdateWindow(wnd);
    /* (near pointers made far one by one: a near NULL would become DS:0) */
    return player_open(d ? (LPCSTR)devices[d].key : (LPCSTR)NULL, path[0] ? (LPCSTR)path : (LPCSTR)NULL, d ? devices[d].name : "");
}

/**
 * @brief Opens a file, or a device by its name; asks for a file when a device needs one.
 * @param device its place in the list, 0: found by the file's name
 * @param file   NULL: none
 */
BOOL open_medium(int device, LPCSTR file)
{
    int i;
    if (!device && file)
        for (i = 1; i <= device_count; i++)
            if (!lstrcmpi(file, devices[i].key) || !lstrcmpi(file, devices[i].name)) {
                device = i;
                file = NULL;
                break;
            }
    if (device && (devices[device].can & DEV_FILES) && !file)
        return ask_medium(device);
    return player_open(device ? (LPCSTR)devices[device].key : (LPCSTR)NULL, file, device ? devices[device].name : "");
}
