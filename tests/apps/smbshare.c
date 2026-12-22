/**
 * @file smbshare.c
 * @brief SMBSHARE.EXE: shares for tests/smb/smbrun.sh, made through
 * SERVER's protected-mode API (ARCHITECTURE.md 12.27), and the API's own
 * answers logged.
 *
 * Makes C:\SMBT and shares it as SMBT (full access), SMBRO (reading only),
 * SMBPW (ROPW to read, FULLPW for all) and, as a printer, SMBLPT. Then
 * lists the shares, asks for one, changes one, tries what must fail, and
 * writes each result with the block to C:\SMBSHARE.LOG. Then it lists
 * sessions, connections and files every second (when they changed).
 */
#include <windows.h>

extern WORD __cdecl init_regs[7];        /* start.asm: InitTask's (DI the instance) */
extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

static HFILE lf;
static DWORD api;
static char b[2048], last[1024], all[1024], dir[] = "C:\\SMBT\\";     /* (as File Manager gives a directory) */

static DWORD server_api(void);
#pragma aux server_api = "xor di, di" "mov es, di" "mov ax, 1684h" "mov bx, 32h" "int 2Fh" \
    "mov ax, di" "mov dx, es" value [dx ax] modify [bx es di];
static unsigned call_fn(unsigned fn, char FAR *p);
#pragma aux call_fn = "mov es, cx" "call dword ptr api" parm [ax] [cx bx] value [ax] modify [bx cx dx es si di];
static void make_dir(const char FAR *path);
#pragma aux make_dir = "push ds" "mov ds, cx" "mov ah, 39h" "int 21h" "pop ds" parm [cx dx] modify [ax];

static void out(const char FAR *s) { _lwrite(lf, s, lstrlen(s)); }
static void outhex(unsigned v, int n)
{
    char c[5];
    int i;
    for (i = n; i--; v >>= 4) c[i] = "0123456789ABCDEF"[v & 15];
    c[n] = 0;
    out(c);
}
/** @brief A line: what, the result, the block's first n bytes. */
static void line(const char FAR *what, unsigned r, unsigned n)
{
    unsigned i;
    out(what); out(" = "); outhex(r, 4); out(" ");
    for (i = 0; i < n; i++) outhex((BYTE)b[i], 2);
    out("\r\n");
}
static void clear(void)
{
    unsigned i;
    for (i = 0; i < sizeof b; i++) b[i] = 0;
}
/** @brief Puts s at off. @return the offset after it */
static unsigned put(unsigned off, const char FAR *s)
{
    lstrcpy(b + off, s);
    return off + lstrlen(s) + 1;
}

/** @brief Adds (fn 0) or changes (6) a share; full, ro NULL: no such access. */
static void share(int fn, const char FAR *name, int type, const char FAR *path, const char FAR *remark,
                  const char FAR *full, const char FAR *ro)
{
    unsigned o = 0x18;
    clear();
    lstrcpy(b, name);
    b[13] = (char)type;
    *(WORD FAR *)(b + 0x10) = o;
    o = put(o, remark);
    *(WORD FAR *)(b + 0x0E) = o;
    o = put(o, path);
    if (ro) {
        *(WORD FAR *)(b + 0x14) = o;
        o = put(o, ro);
    }
    if (full) {
        *(WORD FAR *)(b + 0x12) = o;
        o = put(o, full);
    }
    out(name);
    line(fn ? " set" : " add", call_fn(fn, b), 0);
}
/** @brief A call whose block is a size and a name. */
static void sized(const char FAR *what, int fn, unsigned size, const char FAR *name, unsigned n)
{
    clear();
    *(WORD FAR *)b = size;
    lstrcpy(b + 4, name);
    line(what, call_fn(fn, b), n);
}
/** @brief A call whose block is a word or, at off, a name. */
static void word_fn(const char FAR *what, int fn, unsigned v, unsigned n)
{
    clear();
    *(WORD FAR *)b = v;
    line(what, call_fn(fn, b), n);
}
static void name_fn(const char FAR *what, int fn, unsigned off, const char FAR *name, unsigned n)
{
    clear();
    lstrcpy(b + off, name);
    line(what, call_fn(fn, b), n);
}

/** @brief The end of the block, where the names are. */
static void tail(void)
{
    unsigned i;
    out("   ");
    for (i = 1024 - 90; i < 1024; i++) {
        char c = b[i];
        _lwrite(lf, c > ' ' ? &c : ".", 1);
    }
    out("\r\n");
}

/** @brief The sessions with their connections and files, when changed. */
static void sessions(void)
{
    unsigned i, k, r;
    clear();
    *(WORD FAR *)b = 1024;
    r = call_fn(0x11, b);
    for (i = 0; i < 1024; i++) all[i] = b[i];
    for (i = 0; i < 1024 && all[i] == last[i]; i++) ;
    if (i == 1024) return;
    for (i = 0; i < 1024; i++) last[i] = all[i];
    line("sessions", r, 60);
    for (i = 0; *(DWORD FAR *)(all + i); i += 20) {
        clear();
        *(WORD FAR *)b = 1024;
        for (k = 0; k < 20; k++) b[4 + k] = all[i + k];
        line(" connections", call_fn(0x14, b), 48);
        clear();
        *(WORD FAR *)b = 1024;
        for (k = 0; k < 20; k++) b[4 + k] = all[i + k];
        line(" files", call_fn(0x0B, b), 48);
        tail();
        clear();
        for (k = 0; k < 20; k++) b[k] = all[i + k];
        line(" info", call_fn(0x13, b), 0x36);
    }
    word_fn("open files", 0x15, 0, 4);
    sized("files under SMBT", 0x0A, 1024, "SMBT", 64);
    tail();
    sized("files under SMBRO", 0x0A, 1024, "SMBRO", 64);
    tail();
    sized("files by path", 0x09, 1024, "C:\\SMBT\\ADM1.TXT", 64);
    tail();
    sized("files by directory", 0x09, 1024, "C:\\SMBT", 64);
    tail();
    name_fn("uses SMBT", 0x0D, 2, "SMBT", 8);
}

int __cdecl __far tmain(void)
{
    HFILE h;
    DWORD t;
    MSG m;
    WaitEvent(0);                       /* a message queue */
    InitApp((HINSTANCE)init_regs[5]);
    lf = _lcreat("C:\\SMBSHARE.LOG", 0);
    make_dir("C:\\SMBT");
    h = _lcreat("C:\\SMBT\\READY.TXT", 0);
    _lwrite(h, "ready\r\n", 7);
    _lclose(h);
    api = server_api();
    if (!api) {
        out("no API\r\n");
        return 1;
    }
    share(0, "SMBT", 0, dir, "test files", "", NULL);
    share(0, "SMBRO", 0, dir, "to read", NULL, "");
    share(0, "SMBPW", 0, dir, "two passwords", "FULLPW", "ROPW");
    share(0, "SMBLPT", 1, "C:\\WINDOWS\\", "a printer", "", NULL);
    share(0, "SMBT", 0, dir, "twice", "", NULL);
    share(0, "NODIR", 0, "C:\\NOSUCH\\", "no directory", "", NULL);
    sized("list", 2, 1024, "", 360);
    sized("list 40", 2, 40, "", 64);
    sized("get SMBPW", 5, 220, "SMBPW", 80);
    sized("get smbpw", 5, 220, "smbpw", 80);
    sized("get SMBPW 30", 5, 30, "SMBPW", 40);
    sized("get NOSUCH", 5, 220, "NOSUCH", 0);
    share(6, "SMBRO", 0, dir, "changed", NULL, "");
    share(6, "NOSUCH", 0, dir, "changed", NULL, "");
    sized("get SMBRO", 5, 220, "SMBRO", 80);
    share(0, "GONE", 0, dir, "to remove", "", NULL);
    name_fn("delete GONE", 1, 0, "GONE", 0);
    name_fn("delete GONE again", 1, 0, "GONE", 0);
    name_fn("uses", 0x0D, 2, "SMBT", 8);
    name_fn("uses NOSUCH", 0x0D, 2, "NOSUCH", 0);
    word_fn("priority", 0x0F, 0, 4);
    word_fn("set priority 200", 0x10, 200, 0);
    word_fn("priority", 0x0F, 0, 4);
    word_fn("set priority 5", 0x10, 5, 0);
    word_fn("set priority 9999", 0x10, 9999, 0);
    word_fn("set priority 80", 0x10, 80, 0);
    word_fn("close file", 0x0C, 0x7777, 0);
    word_fn("event log", 0x18, 0, 12);
    word_fn("clear log", 0x17, 0, 0);
    word_fn("lock log", 0x1A, 0, 8);
    word_fn("unlock log", 0x1B, 0, 0);
    word_fn("unknown 1C", 0x1C, 0, 0);
    word_fn("unknown FFFF", 0xFFFF, 0, 0);
    out("ready\r\n");
    _lclose(lf);
    t = GetTickCount() + 600000;
    SetTimer(0, 1, 1000, 0);
    while ((LONG)(GetTickCount() - t) < 0 && GetMessage(&m, 0, 0, 0)) {
        if (m.message == WM_TIMER) {
            lf = _lopen("C:\\SMBSHARE.LOG", OF_WRITE);
            _llseek(lf, 0, 2);
            sessions();
            _lclose(lf);
        }
        DispatchMessage(&m);
    }
    return 0;
}
