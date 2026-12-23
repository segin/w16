/**
 * @file lancli.c
 * @brief LANCLI.EXE: a Windows for Workgroups client at work on a server's
 * shares (SMBSHARE.EXE's), for tests/smb/lan.py; everything goes through
 * the client's own network driver and redirector. Writes C:\LANCLI.LOG,
 * a line per step: what, the result (0 or DOS's error). What to do is in
 * C:\LANCLI.TXT:
 *
 *   A SERVER          connects X: to SMBT; writes, copies both ways,
 *                     compares, renames, deletes, runs a program from the
 *                     share, prints on SMBLPT (LPT2), holds locks against B,
 *                     then waits until the file C was writing can be deleted
 *   B SERVER          tries A's locks
 *   C SERVER          writes X:\CUT.BIN until its machine is switched off
 *   M SERVER          shares X:\ itself again, as NETSH: files that are not
 *                     DOS's for this machine's server
 */
#include <windows.h>

extern WORD __cdecl init_regs[7];       /* start.asm: InitTask's (DI the instance) */
extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

static char buf[4096], back[4096], srv[20], name[80];
static DWORD t0;

/* INT 21h: AX as given; back AX, or minus the error */
static int dos1(int ax, int bx, int cx, const char FAR *p);
#pragma aux dos1 = "push ds" "push es" "pop ds" "int 21h" "pop ds" "jnc ok" "neg ax" "ok:" \
    parm [ax] [bx] [cx] [es dx] value [ax] modify [bx cx dx si di es];
static int dos_lock(int ax, int h, int from, int len);
#pragma aux dos_lock = "xor cx, cx" "xor si, si" "int 21h" "jnc ok" "neg ax" "jmp done" "ok: xor ax, ax" "done:" \
    parm [ax] [bx] [dx] [di] value [ax] modify [cx si];
static int dos_rename(const char FAR *a, const char FAR *b);
#pragma aux dos_rename = "push ds" "mov ds, cx" "mov ax, 5600h" "int 21h" "pop ds" "jnc ok" "neg ax" "jmp done" \
    "ok: xor ax, ax" "done:" parm [cx dx] [es di] value [ax] modify [cx si];

static DWORD api;
static DWORD server_api(void);
#pragma aux server_api = "xor di, di" "mov es, di" "mov ax, 1684h" "mov bx, 32h" "int 2Fh" \
    "mov ax, di" "mov dx, es" value [dx ax] modify [bx es di];
static unsigned call_fn(unsigned fn, char FAR *p);
#pragma aux call_fn = "mov es, cx" "call dword ptr api" parm [ax] [cx bx] value [ax] modify [bx cx dx es si di];

static void pause_(unsigned ms)
{
    DWORD t = GetTickCount();
    MSG m;
    while (GetTickCount() - t < ms)
        if (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) DispatchMessage(&m);
}

/** @brief A line of the log, closed again at once. */
static void say(const char FAR *what, long v)
{
    char line[160];
    HFILE f = _lopen("C:\\LANCLI.LOG", OF_WRITE);
    if (f == HFILE_ERROR) f = _lcreat("C:\\LANCLI.LOG", 0);
    _llseek(f, 0, 2);
    wsprintf(line, "%s: %ld\r\n", what, v);
    _lwrite(f, line, lstrlen(line));
    _lclose(f);
}
static void sayt(const char FAR *what, long v)
{
    char line[120];
    wsprintf(line, "%s (after %lu ms)", what, GetTickCount() - t0);
    say(line, v);
}

static int create(const char FAR *p) { return dos1(0x3C00, 0, 0, p); }
static int open_(const char FAR *p, int mode) { return dos1(0x3D00 | mode, 0, 0, p); }
static int close_(int h) { return dos1(0x3E00, h, 0, buf); }
static int read_(int h, char FAR *p, int n) { return dos1(0x3F00, h, n, p); }
static int write_(int h, const char FAR *p, int n) { return dos1(0x4000, h, n, p); }
static int del(const char FAR *p) { return dos1(0x4100, 0, 0, p); }
static int there(const char FAR *p)
{
    int h = open_(p, 0x40);
    if (h < 0) return 0;
    close_(h);
    return 1;
}
static void mark(const char FAR *p) { close_(create(p)); }
static int await(const char FAR *p, unsigned secs)
{
    while (secs--) {
        if (there(p)) return 0;
        pause_(1000);
    }
    return -1;
}

static void pattern(unsigned k)
{
    unsigned i;
    for (i = 0; i < sizeof buf; i++) buf[i] = (char)(i * 7 + k * 13 + (i >> 8));
}

/** @brief Copies a file. @return bytes, or minus the error */
static long copy(const char FAR *from, const char FAR *to)
{
    long n = 0;
    int a = open_(from, 0x40), b, k = 0, w;
    if (a < 0) return a;
    b = create(to);
    if (b < 0) { close_(a); return b; }
    while ((k = read_(a, back, sizeof back)) > 0) {
        w = write_(b, back, k);
        if (w != k) { k = w < 0 ? w : -112; break; }
        n += k;
    }
    close_(a);
    w = close_(b);
    return k < 0 ? k : w < 0 ? w : n;
}

/** @brief Is a file the pattern? @return its length, or -1000 - the block */
static long check(const char FAR *p)
{
    int h = open_(p, 0x40), k, i;
    unsigned b;
    long n = 0;
    if (h < 0) return h;
    for (b = 0; (k = read_(h, back, sizeof back)) > 0; b++) {
        pattern(b);
        for (i = 0; i < k; i++) if (back[i] != buf[i]) { close_(h); return -1000L - b; }
        n += k;
    }
    close_(h);
    return n;
}

static int join(const char FAR *share, const char FAR *pw, const char FAR *dev)
{
    int i, r = -1;
    wsprintf(name, "\\\\%s\\%s", (LPSTR)srv, share);
    for (i = 0; i < 60; i++) {
        r = WNetAddConnection(name, (LPSTR)pw, (LPSTR)dev);
        if (!r) break;
        pause_(3000);
    }
    return r;
}

static void role_a(void)
{
    int h, i, k;
    unsigned b;
    long n;
    HINSTANCE e;
    for (b = 0, h = create("C:\\BIG.BIN"); b < 40; b++) { pattern(b); write_(h, buf, sizeof buf); }
    pattern(40);
    write_(h, buf, 1);
    close_(h);
    say("big file up", copy("C:\\BIG.BIN", "X:\\BIG.BIN"));
    say("checked there", check("X:\\BIG.BIN"));
    say("big file down", copy("X:\\BIG.BIN", "C:\\BIG2.BIN"));
    say("checked here", check("C:\\BIG2.BIN"));
    h = open_("X:\\BIG.BIN", 0x42);
    say("seek", _llseek(h, 100000, 0));
    say("written in the middle", write_(h, "MIDDLE", 6));
    say("seek back", _llseek(h, -10, 1));
    k = read_(h, back, 12);
    say("read around it", k);
    say("right", back[4] == 'M' && back[9] == 'E' && back[3] != 'M');
    say("length", _llseek(h, 0, 2));
    close_(h);
    say("mkdir", dos1(0x3900, 0, 0, "X:\\DIR"));
    say("file in it", copy("X:\\READY.TXT", "X:\\DIR\\R.TXT"));
    say("rmdir, not empty", dos1(0x3A00, 0, 0, "X:\\DIR"));
    say("rename", dos_rename("X:\\DIR\\R.TXT", "X:\\DIR\\S.TXT"));
    say("old name", there("X:\\DIR\\R.TXT"));
    say("new name", there("X:\\DIR\\S.TXT"));
    say("read-only", dos1(0x4301, 0, 1, "X:\\DIR\\S.TXT") < 0);
    say("opened to write", open_("X:\\DIR\\S.TXT", 0x42));
    say("deleted", del("X:\\DIR\\S.TXT"));
    dos1(0x4301, 0, 0, "X:\\DIR\\S.TXT");
    i = del("X:\\DIR\\S.TXT");
    say("deleted, not read-only", i < 0 ? i : 0);
    i = dos1(0x3A00, 0, 0, "X:\\DIR");
    say("rmdir", i < 0 ? i : 0);
    say("no such file", open_("X:\\NOSUCH.TXT", 0x40));
    for (i = 0; i < 40; i++) {          /* more files than one search's answer holds */
        wsprintf(name, "X:\\MANY%d.TXT", i);
        mark(name);
    }
    {
        static char dta[44];
        dos1(0x1A00, 0, 0, dta);
        for (i = 0, k = dos1(0x4E00, 0, 0, "X:\\MANY*.TXT"); k >= 0; k = dos1(0x4F00, 0, 0, dta)) i++;
        dos1(0x1A00, 0, 0, (LPSTR)MAKELP(GetCurrentPDB(), 0x80));
        say("found of 40", i);
    }
    for (i = 0; i < 40; i++) {
        wsprintf(name, "X:\\MANY%d.TXT", i);
        del(name);
    }
    n = copy("C:\\WINDOWS\\WINVER.EXE", "X:\\PROG.EXE");
    say("a program up", n > 1000);
    i = GetNumTasks();
    e = (HINSTANCE)WinExec("X:\\PROG.EXE", SW_SHOWNORMAL);
    say("run from the share", (UINT)e > 32 ? 0 : (UINT)e);
    pause_(3000);
    say("tasks more", GetNumTasks() - i);
    i = open_("X:\\PROG.EXE", 0x42);
    if (i >= 0) close_(i);
    say("opened to write while it runs", i < 0 ? i : 0);
    say("read-only share", join("SMBRO", "", "Y:"));
    say("read there", check("Y:\\NOSUCH.TXT"));
    i = create("Y:\\NEW.TXT");
    say("created there", i < 0 ? i : 0);
    say("password share, wrong", WNetAddConnection((wsprintf(name, "\\\\%s\\SMBPW", (LPSTR)srv), name), "WRONG", "Z:"));
    say("password share, full", WNetAddConnection(name, "FULLPW", "Z:"));
    say("written there", copy("C:\\WINDOWS\\WIN.INI", "Z:\\W.INI") > 0);
    say("deleted there", del("Z:\\W.INI") < 0);
    say("disconnected", WNetCancelConnection("Z:", FALSE));
    say("printer", join("SMBLPT", "", "LPT2"));
    h = open_("LPT2", 0x01);
    say("opened", h < 0 ? h : 0);
    say("printed", write_(h, "%!PS\n% from a client\nshowpage\n", 30));
    say("closed", close_(h) < 0);
    say("printer let go", WNetCancelConnection("LPT2", FALSE));
    /* locks: B is another machine */
    copy("C:\\BIG.BIN", "X:\\LOCK.DAT");
    h = open_("X:\\LOCK.DAT", 0x42);
    say("lock 0-99", dos_lock(0x5C00, h, 0, 100));
    mark("X:\\A1");
    say("B came", await("X:\\B1", 200));
    say("own read under the lock", read_(h, back, 10));
    say("unlock", dos_lock(0x5C01, h, 0, 100));
    pause_(2000);                       /* (the redirector sends it a fifth of a second later) */
    mark("X:\\A2");
    say("B again", await("X:\\B2", 60));
    say("lock B's", dos_lock(0x5C00, h, 0, 10));
    close_(h);
    mark("X:\\A3");
    /* C is cut off while it writes */
    say("C came", await("X:\\CUT.BIN", 200));
    t0 = GetTickCount();
    for (i = 0; i < 900; i++) {
        k = del("X:\\CUT.BIN");
        if (!i) say("C's file deleted at once", k < 0 ? k : 0);
        if (k >= 0) break;
        pause_(1000);
    }
    sayt("C's file deleted", k < 0 ? k : 0);
    say("A done", 0);
}

static void role_b(void)
{
    int h;
    say("A's lock", await("X:\\A1", 400));
    h = open_("X:\\LOCK.DAT", 0x42);
    say("opened", h < 0 ? h : 0);
    t0 = GetTickCount();
    say("read the locked part", read_(h, back, 10));
    _llseek(h, 200, 0);
    say("read the rest", read_(h, back, 10));
    say("lock across", dos_lock(0x5C00, h, 50, 100));
    say("lock beside", dos_lock(0x5C00, h, 100, 100));
    _llseek(h, 0, 0);
    say("write the locked part", write_(h, "no", 2));
    sayt("tried", 0);
    mark("X:\\B1");
    say("A's second", await("X:\\A2", 100));
    say("lock 0-99", dos_lock(0x5C00, h, 0, 100));
    _llseek(h, 0, 0);
    say("write", write_(h, "yes", 3));
    mark("X:\\B2");
    say("A's third", await("X:\\A3", 100));
    close_(h);
    say("B done", 0);
}

static void role_c(void)
{
    int h, k;
    unsigned b;
    await("X:\\A3", 600);
    h = create("X:\\CUT.BIN");
    say("begun", h < 0 ? h : 0);
    for (b = 0; b < 60000u; b++) {
        pattern(b);
        if (!(b & 511)) _llseek(h, 0, 0);
        k = write_(h, buf, sizeof buf);
        if (k != sizeof buf) break;
        if (!(b % 256)) say("blocks", b);
        pause_(5);
    }
    say("ended", k);
}

static void role_m(void)
{
    unsigned i;
    api = server_api();
    for (i = 0; i < 64; i++) buf[i] = 0;
    lstrcpy(buf, "NETSH");
    *(WORD FAR *)(buf + 0x0E) = 0x20;
    *(WORD FAR *)(buf + 0x10) = 0x28;
    *(WORD FAR *)(buf + 0x12) = 0x2A;
    lstrcpy(buf + 0x20, "X:\\");
    say("shared again", api ? call_fn(0, buf) : -1);
}

int __cdecl __far tmain(void)
{
    static char line[40];
    LPCSTR p = line;
    char role;
    int i;
    HFILE f;
    WaitEvent(0);
    InitApp((HINSTANCE)init_regs[5]);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    f = _lopen("C:\\LANCLI.TXT", OF_READ);      /* (WIN.INI's run= takes no arguments) */
    _lread(f, line, sizeof line - 1);
    _lclose(f);
    role = *p++;
    while (*p == ' ') p++;
    for (i = 0; i < 16 && *p > ' '; i++) srv[i] = *p++;
    t0 = GetTickCount();
    say("connected", join("SMBT", "", "X:"));
    say("share is ready", await("X:\\READY.TXT", 60));
    if (role == 'A') role_a();
    else if (role == 'B') role_b();
    else if (role == 'M') role_m();
    else role_c();
    for (;;) pause_(1000);
}
