/**
 * @file prj.c
 * @brief PRJ.EXE: a print job made with the spooler's own functions
 * (GDI.240-254, as a printer driver calls them), for Print Manager's tests
 * (tests/printmancmp.sh; ARCHITECTURE.md 15.18).
 *
 *   PRJ.EXE <port> <title> <blocks> [<wait> [<pages>]]   OpenJob, <pages>
 *            (1) pages of <blocks> 1024-byte blocks written with WriteSpool
 *            (each line of a block: the title, the block's and the line's
 *            number), CloseJob; <wait> ms before CloseJob, messages
 *            dispatched meanwhile
 *   PRJ.EXE /W <port> ...                      the same, a driver's message
 *            (WriteDialog, "Change the paper") after the first block; shorter ones after the
 *            third and the 70th
 *   PRJ.EXE /V <port> ...                      the same, the handle and the
 *            job's block (its first words) logged before and after the wait;
 *            one block more is written after it
 *   PRJ.EXE /P <printer> <port> ...            the same, for the printer of
 *            that index (from 0) whatever GDI finds on the port
 *   PRJ.EXE /D <port> <title> <blocks>         the same, DeleteJob at the end
 *   PRJ.EXE /F <printer> <port> <title> <file> SpoolFile
 *   PRJ.EXE /Q <option> <number>|"<text>       GetSpoolJob; option 20: the
 *            names it gives, '|' for each NUL
 *   PRJ.EXE /L <status>                        LPTSIM's printer's status
 *            register from now on, hexadecimal (lptsim.asm; DF: ready)
 *   PRJ.EXE /C <port> <ms>                     holds a port open so long
 *   PRJ.EXE /X | /T                            the spooler's files deleted,
 *            or cut to 100 bytes
 *   PRJ.EXE /A <path> <port>                   WNetAddConnection
 *   PRJ.EXE /N <n> [<queue>]                   USER's network function 500+n
 *            of a window (25-27, with the type 3; 28, with the queue)
 *   PRJ.EXE /I <file> <section> <key> [<value>]   WritePrivateProfileString;
 *            the file WIN.INI: WriteProfileString ("-" for the value: the key goes)
 * '_' in a title stands for a blank. Each function's result goes to
 * C:\CMP.LOG as "PRJ <title>: <function> <result>".
 */
#include <windows.h>

HANDLE FAR PASCAL OpenJob(LPSTR, LPSTR, HDC);           /* GDI.240 */
int FAR PASCAL WriteSpool(HANDLE, LPSTR, int);          /* GDI.241 */
int FAR PASCAL WriteDialog(HANDLE, LPSTR, int);         /* GDI.242 */
int FAR PASCAL CloseJob(HANDLE);                        /* GDI.243 */
int FAR PASCAL DeleteJob(HANDLE, int);                  /* GDI.244 */
int FAR PASCAL StartSpoolPage(HANDLE);                  /* GDI.246 */
int FAR PASCAL EndSpoolPage(HANDLE);                    /* GDI.247 */
DWORD FAR PASCAL GetSpoolJob(int, LONG);                /* GDI.245 */
HANDLE FAR PASCAL SpoolFile(LPSTR, LPSTR, LPSTR, LPSTR);        /* GDI.254 */

extern void FAR PASCAL DOS3Call(void);                  /* KERNEL.102: INT 21h */

static char title[40];
static BYTE dta[44];

/** @brief Adds a line to the log: a function and its result ("ok" for a
 * handle, whose value varies). */
static void result(LPCSTR fn, int r, BOOL handle)
{
    char s[200];
    HFILE f;
    OFSTRUCT of;
    if (handle && r > 0)
        wsprintf(s, "PRJ %s: %s ok\r\n", (LPSTR)title, fn);
    else
        wsprintf(s, "PRJ %s: %s %d\r\n", (LPSTR)title, fn, r);
    f = OpenFile("C:\\CMP.LOG", &of, OF_EXIST) == HFILE_ERROR
            ? _lcreat("C:\\CMP.LOG", 0) : _lopen("C:\\CMP.LOG", OF_WRITE);
    _llseek(f, 0, 2);
    _lwrite(f, s, lstrlen(s));
    _lclose(f);
}

/** @brief The command line's next word into d. @return the rest */
static LPSTR word(LPSTR p, char *d, int size, BOOL blanks)
{
    int n = 0;
    while (*p == ' ')
        p++;
    for (; *p && *p != ' '; p++)
        if (n < size - 1)
            d[n++] = (char)(blanks && *p == '_' ? ' ' : *p);
    d[n] = 0;
    return p;
}

/** @brief /V: the job's handle and the first words of its block. */
static void show_job(HANDLE h, LPCSTR when)
{
    char s[100];
    HGLOBAL g = (HGLOBAL)(h << 1);
    WORD FAR *p = (WORD FAR *)GlobalLock(g);
    if (p) {
        wsprintf(s, "%s: size %lu words %04X %04X %04X %04X, page", when, GlobalSize(g), p[0], p[1], p[2], p[3]);
        GlobalUnlock(g);
    } else
        wsprintf(s, "%s: no block", when);
    result(s, 0, FALSE);
}

/** @brief A decimal number. */
static unsigned number(const char *s)
{
    unsigned v = 0;
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (*s++ - '0');
    return v;
}

/** @brief /X and /T: the spooler's temporary files. */
static void spoiled(BOOL cut)
{
    char path[144], *e, *names;
    BOOL more = TRUE;
    HFILE f;
    OFSTRUCT of;
    GetTempFileName(0, "spl", 1, path);
    for (e = path + lstrlen(path); e > path && e[-1] != '\\'; e--)
        ;
    lstrcpy(e, "~SPL*.TMP");
    names = path;
    _asm {
        push ds
        lea dx, dta
        mov ah, 1Ah
        call DOS3Call
        pop ds
    }
    _asm {
        push ds
        mov dx, names
        mov cx, 0
        mov ah, 4Eh
        call DOS3Call
        pop ds
        jnc found
        mov more, 0
    found:
    }
    while (more) {
        lstrcpy(e, (LPSTR)dta + 30);
        if (cut) {
            f = _lopen(path, OF_READWRITE);
            _llseek(f, 100, 0);
            _lwrite(f, "", 0);
            _lclose(f);
        } else
            OpenFile(path, &of, OF_DELETE);
        result(cut ? "cut" : "deleted", 1, FALSE);
        _asm {
            mov ah, 4Fh
            call DOS3Call
            jnc again
            mov more, 0
        again:
        }
    }
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    static char w[80], port[80], printer[40], file[80], block[1100];
    unsigned blocks, wait, pages, page, b, r = 1024, num = 0;
    int to = -1;
    BOOL del = FALSE, msg = FALSE, look = FALSE;
    HANDLE h;
    (void)inst;
    (void)prev;
    (void)show;
    cmd = word(cmd, w, sizeof w, FALSE);
    if (!lstrcmpi(w, "/F")) {
        cmd = word(cmd, printer, sizeof printer, TRUE);
        cmd = word(cmd, port, sizeof port, FALSE);
        cmd = word(cmd, title, sizeof title, TRUE);
        word(cmd, file, sizeof file, FALSE);
        result("SpoolFile", (int)SpoolFile(printer, port, title, file), TRUE);
        return 0;
    }
    if (!lstrcmpi(w, "/L")) {
        WORD state = 0;
        cmd = word(cmd, w, sizeof w, FALSE);
        for (b = 0; w[b]; b++)
            state = (state << 4) + (w[b] >= 'A' ? w[b] - 'A' + 10 : w[b] - '0');
        _asm {
            mov dx, 3FFh
            mov ax, state
            out dx, al
        }
        return 0;
    }
    if (!lstrcmpi(w, "/C")) {
        int id;
        DWORD t = GetTickCount();
        MSG m;
        cmd = word(cmd, port, sizeof port, FALSE);
        word(cmd, w, sizeof w, FALSE);
        id = OpenComm(port, 128, 128);
        lstrcpy(title, port);
        result("OpenComm", id, TRUE);
        while (GetTickCount() - t < number(w))
            while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE))
                DispatchMessage(&m);
        if (id >= 0)
            CloseComm(id);
        return 0;
    }
    if (!lstrcmpi(w, "/X") || !lstrcmpi(w, "/T")) {
        spoiled(w[1] == 'T' || w[1] == 't');
        return 0;
    }
    if (!lstrcmpi(w, "/A")) {
        cmd = word(cmd, file, sizeof file, FALSE);
        word(cmd, port, sizeof port, FALSE);
        lstrcpy(title, port);
        result("WNetAddConnection", WNetAddConnection(file, "", port), FALSE);
        return 0;
    }
    if (!lstrcmpi(w, "/N")) {
        FARPROC f;
        cmd = word(cmd, title, sizeof title, FALSE);
        word(cmd, port, sizeof port, FALSE);
        b = number(title);
        f = GetProcAddress(GetModuleHandle("USER"), MAKEINTRESOURCE(500 + b));
        result("WNet", b == 28 ? (int)((WORD (FAR PASCAL *)(HWND, LPSTR))f)(GetActiveWindow(), port[0] ? port : NULL)
                               : (int)((WORD (FAR PASCAL *)(HWND, WORD))f)(GetActiveWindow(), 3), FALSE);
        return 0;
    }
    if (!lstrcmpi(w, "/I")) {
        cmd = word(cmd, file, sizeof file, FALSE);
        cmd = word(cmd, port, sizeof port, FALSE);
        cmd = word(cmd, printer, sizeof printer, FALSE);
        word(cmd, block, sizeof block, TRUE);
        if (!lstrcmpi(file, "WIN.INI"))
            WriteProfileString(port, printer, lstrcmp(block, "-") ? block : NULL);
        else
            WritePrivateProfileString(port, printer, lstrcmp(block, "-") ? block : NULL, file);
        return 0;
    }
    if (!lstrcmpi(w, "/Q")) {
        int opt;
        DWORD v;
        cmd = word(cmd, title, sizeof title, FALSE);
        opt = number(title);
        word(cmd, w, sizeof w, FALSE);
        if (opt == 20) {
            static char names[300];
            int i;
            *(WORD *)names = sizeof names;
            v = GetSpoolJob(20, (LONG)(LPSTR)names);
            for (i = 0; i < 298 && (names[i] || names[i + 1]); i++)
                if (!names[i])
                    names[i] = '|';
            names[100] = 0;             /* (result's line) */
            result(names, (int)v, FALSE);
            return 0;
        }
        v = GetSpoolJob(opt, w[0] == '"' ? (LONG)(LPSTR)(w + 1) : (LONG)number(w));
        wsprintf(printer, "GetSpoolJob(%s) %lx", (LPSTR)w, v);
        result(printer, 0, FALSE);
        return 0;
    }
    if (!lstrcmpi(w, "/D")) {
        del = TRUE;
        cmd = word(cmd, w, sizeof w, FALSE);
    }
    if (!lstrcmpi(w, "/W")) {
        msg = TRUE;
        cmd = word(cmd, w, sizeof w, FALSE);
    }
    if (!lstrcmpi(w, "/P")) {
        cmd = word(cmd, w, sizeof w, FALSE);
        to = number(w);
        cmd = word(cmd, w, sizeof w, FALSE);
    }
    if (!lstrcmpi(w, "/V")) {
        look = TRUE;
        cmd = word(cmd, w, sizeof w, FALSE);
    }
    lstrcpy(port, w);
    cmd = word(cmd, title, sizeof title, TRUE);
    cmd = word(cmd, w, sizeof w, FALSE);
    blocks = number(w);
    cmd = word(cmd, w, sizeof w, FALSE);
    wait = number(w);
    word(cmd, w, sizeof w, FALSE);
    pages = w[0] ? number(w) : 1;
    h = OpenJob(port, title, 0);
    result("OpenJob", (int)h, TRUE);
    if ((int)h <= 0)
        return 0;
    if (to >= 0) {                      /* (the block's fourth word: the printer) */
        WORD FAR *p = (WORD FAR *)GlobalLock((HGLOBAL)(h << 1));
        if (p) {
            p[3] = to;
            GlobalUnlock((HGLOBAL)(h << 1));
        }
    }
    for (page = 0; page < pages && r == 1024; page++) {
        result("StartSpoolPage", StartSpoolPage(h), FALSE);
        for (b = 0; b < blocks; b++, num++) {
            int n = 0, line = 0;
            if (msg && (num == 1 || num == 3 || num == 70))
                result("WriteDialog", WriteDialog(h, "Change the paper", num == 1 ? 16 : num == 3 ? 6 : 10), FALSE);
            while (n < 1024) {          /* 32 bytes a line */
                wsprintf(block + n, "%-16.16s %05u %02d      \r\n", (LPSTR)title, num, line++);
                n += 32;
            }
            r = WriteSpool(h, block, 1024);
            if (r != 1024) {
                result("WriteSpool", (int)r, FALSE);
                break;
            }
        }
        if (b == blocks)
            result("WriteSpool, all", (int)blocks, FALSE);
        result("EndSpoolPage", EndSpoolPage(h), FALSE);
    }
    if (look)
        show_job(h, "before");
    if (wait) {
        DWORD t = GetTickCount();
        MSG m;
        while (GetTickCount() - t < wait)
            while (PeekMessage(&m, NULL, 0, 0, PM_REMOVE))
                DispatchMessage(&m);
    }
    if (look) {
        show_job(h, "after");
        result("StartSpoolPage", StartSpoolPage(h), FALSE);
        result("WriteSpool", WriteSpool(h, block, 1024), FALSE);
        result("EndSpoolPage", EndSpoolPage(h), FALSE);
    }
    if (del)
        result("DeleteJob", DeleteJob(h, 0), FALSE);
    else
        result("CloseJob", CloseJob(h), FALSE);
    return 0;
}
