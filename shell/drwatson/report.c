/**
 * @file report.c
 * @brief w16 Dr. Watson: the log. Its form is Windows 3.1's: people and programs read it.
 *
 * All of it runs as the failing program, on Dr. Watson's stack: no memory is allocated, and the file is opened and
 * closed for each report.
 */
#include <stdarg.h>
#include "drwatson.h"

#define FULL 3                  /* so many reports with everything */

static HFILE file = HFILE_ERROR;
static char buffer[512];
static UINT used;
static BOOL warned;

void dos_date(WORD *year, WORD *month_day, WORD *weekday);
#pragma aux dos_date = "push bx" "push di" "mov ah,2Ah" "int 21h" "pop di" "pop bx" "mov [si],cx" "mov [di],dx" \
    "xor ah,ah" "mov [bx],ax" parm [si] [di] [bx] modify [ax cx dx];
void dos_time(WORD *hour_minute, WORD *second);
#pragma aux dos_time = "mov ah,2Ch" "int 21h" "mov [si],cx" "mov [di],dx" parm [si] [di] modify [ax cx dx];
void dos_commit(HFILE f);       /* onto the disk: a second handle, closed */
#pragma aux dos_commit = "mov ah,45h" "int 21h" "jc no" "mov bx,ax" "mov ah,3Eh" "int 21h" "no:" parm [bx] modify [ax bx];

static void flush(void)
{
    if (used && file != HFILE_ERROR)
        _lwrite(file, buffer, used);
    used = 0;
}

static void letter(char c)
{
    if (used >= sizeof buffer - 2)
        flush();
    if (c == '\n')
        buffer[used++] = '\r';
    buffer[used++] = c;
}

/** @brief Writes, as wsprintf; far strings only. */
void __cdecl out(LPCSTR format, ...)
{
    static char line[300];
    char *p;
    va_list a;
    va_start(a, format);
    wvsprintf(line, format, (LPSTR)a);
    va_end(a);
    for (p = line; *p; p++)
        letter(*p);
}

BOOL log_open(void)
{
    used = 0;
    file = _lopen(set.log, OF_WRITE | OF_SHARE_DENY_WRITE);
    if (file == HFILE_ERROR)
        file = _lcreat(set.log, 0);
    if (file == HFILE_ERROR)
        return FALSE;
    _llseek(file, 0, 2);
    return TRUE;
}

void log_close(void)
{
    flush();
    if (_llseek(file, 0, 2) > 100000 && !warned) {
        warned = TRUE;
        PostMessage(wnd, WM_LARGE, 0, 0);
    }
    _lclose(file);
    file = HFILE_ERROR;
}

/** @brief The end of a section: whatever happens next, it is on the disk. */
static void section_end(void)
{
    out("\n");
    flush();
    dos_commit(file);
    if (set.show[S_SOU])
        MessageBeep(0);
}

/** @brief "Thu Dec 31 07:11:50 2026" */
void now(char *b)
{
    static const char days[] = "Sun\0Mon\0Tue\0Wed\0Thu\0Fri\0Sat";
    static const char months[] = "Jan\0Feb\0Mar\0Apr\0May\0Jun\0Jul\0Aug\0Sep\0Oct\0Nov\0Dec";
    WORD y, md, w, hm, s;
    dos_date(&y, &md, &w);
    dos_time(&hm, &s);
    wsprintf(b, "%s %s %2d %02d:%02d:%02d %d", (LPSTR)(days + 4 * (w % 7)), (LPSTR)(months + 4 * ((HIBYTE(md) + 11) % 12)),
             LOBYTE(md), HIBYTE(hm), LOBYTE(hm), HIBYTE(s), y);
}

/** @brief The module and segment an address is in. @return FALSE: in none */
static BOOL place(WORD cs, MODULEENTRY *m, WORD *segment)
{
    GLOBALENTRY g;
    g.dwSize = sizeof g;
    m->dwSize = sizeof *m;
    if (!GlobalEntryHandle(&g, (HGLOBAL)cs) || g.wType != GT_CODE || !ModuleFindHandle(m, (HMODULE)g.hOwner))
        return FALSE;
    *segment = g.wData;
    return TRUE;
}

/** @brief "PROGRAM 1:01de" */
void where(WORD cs, WORD ip, char *b)
{
    MODULEENTRY m;
    WORD s;
    if (place(cs, &m, &s))
        wsprintf(b, "%s %d:%04x", (LPSTR)m.szModule, s, ip);
    else
        lstrcpy(b, "Unknown address");
}

/** @brief The name of the program that is running, which is the one that failed. */
static void who(char *b)
{
    TASKENTRY t;
    t.dwSize = sizeof t;
    lstrcpy(b, TaskFindHandle(&t, GetCurrentTask()) ? t.szModule : "?");
}

/** @brief TABs as blanks, to every eighth column. */
static void expand(const char *s, char *b)
{
    int n = 0;
    for (; *s; s++)
        if (*s == '\t')
            do b[n++] = ' '; while (n & 7);
        else
            b[n++] = *s;
    b[n] = 0;
}

/* ---- wrong parameters ---- */

static WORD last_code;
static DWORD last_address, last_value;
static HTASK last_task;

static void parameter_text(WORD code, DWORD address, DWORD v)
{
    char at[40];
    where(HIWORD(address), LOWORD(address), at);
    switch (code) {
    case 0x6001: case 0x6003:
        out("Invalid parameter passed to %s: %d\n", (LPSTR)at, LOWORD(v)); return;
    case 0x6002: case 0x6009:
        out("Invalid flags passed to %s: 0x%04x\n", (LPSTR)at, LOWORD(v)); return;
    case 0x7004: case 0x7005: case 0x7006:
        out("Invalid flags passed to %s: 0x%08lx\n", (LPSTR)at, v); return;
    case 0x7007: case 0x7008: case 0x700A:
        out("Invalid pointer passed to %s: 0x%04x:0x%04x\n", (LPSTR)at, HIWORD(v), LOWORD(v)); return;
    }
    if (code == 0x600B || (code >= 0x6020 && code <= 0x6024) || (code >= 0x6040 && code <= 0x6043) || (code >= 0x6061 && code <= 0x6068))
        out("Invalid handle passed to %s: 0x%04x\n", (LPSTR)at, LOWORD(v));
    else
        out("Invalid parameter passed to %s: %ld\n", (LPSTR)at, v);
}

/* ---- the head ---- */

static void banner(char *time)
{
    int i;
    now(time);
    for (i = 0; i < 76; i++)
        letter('*');
    out("\n%s Failure Report - %s\n", (LPSTR)title, (LPSTR)time);
}

/** @brief Who failed, how and where. */
void report_head(const struct insn *n)
{
    char time[32], at[40], name[12], text[100];
    banner(time);
    who(name);
    where(r.cs, r.ip, at);
    expand(n->text, text);
    out("%s had a '%s' fault at %s\n", (LPSTR)name, (LPSTR)problem, (LPSTR)at);
    if (set.show[S_SUM])
        out("$tag$%s$%s$%s$%s$%s\n", (LPSTR)name, (LPSTR)problem, (LPSTR)at, (LPSTR)text, (LPSTR)time);
    if (last_code && last_task == GetCurrentTask()) {
        out("$param$, Last param error was: ");
        parameter_text(last_code, last_address, last_value);
    }
    section_end();
}

/* ---- the sections ---- */

/** @brief A segment register: base, limit, kind. */
static void segment(LPCSTR name, WORD sel)
{
    WORD a = rights(sel);
    LPCSTR kind = "Data R/W";
    DWORD base = 0, last = 0;
    out("%s = %04x  ", name, sel);
    if (set.show[S_SEG]) {
        if (!(sel & 0xFFFC))
            kind = "Null Ptr";
        else if (!a || !(a & 0x10))
            kind = "Invalid";
        else {
            base = GetSelectorBase(sel);
            last = limit(sel);
            if (!(a & 0x80))
                kind = "!Present";
            else if (a & 0x08)
                kind = a & 0x02 ? "Code Ex/R" : "Code Ex/O";
            else if (!(a & 0x02))
                kind = "Data R-O";
        }
        out("%8lx:%04lx %-9s", base, last, kind);
    }
    out("\n");
}

static void registers(void)
{
    static const char names[] = "ODISZAPC";
    static const BYTE bits[] = { 11, 10, 9, 7, 6, 4, 2, 0 };
    int i;
    out("CPU Registers (regs)\n");
    out("ax=%04x  bx=%04x  cx=%04x  dx=%04x  si=%04x  di=%04x\n", r.ax.w, r.bx.w, r.cx.w, r.dx.w, r.si.w, r.di.w);
    out("ip=%04x  sp=%04x  bp=%04x  ", r.ip, r.sp.w, r.bp.w);
    for (i = 0; i < 8; i++)
        out("%c%c ", names[i], r.fl.w >> bits[i] & 1 ? '+' : '-');
    out("\n");
    segment("cs", r.cs);
    segment("ss", r.ss);
    segment("ds", r.ds);
    segment("es", r.es);
    section_end();
}

static void registers32(void)
{
    out("CPU 32 bit Registers (32bit)\n");
    out("eax = %08lx  ebx = %08lx  ecx = %08lx  edx = %08lx\n", r.ax.l, r.bx.l, r.cx.l, r.dx.l);
    out("esi = %08lx  edi = %08lx  ebp = %08lx  esp = %08lx\n", r.si.l, r.di.l, r.bp.l, r.sp.l);
    segment("fs", r.fs);
    segment("gs", r.gs);
    out("eflag = %08lx\n", r.fl.l);
    section_end();
}

/** @brief count instructions, half of them before cs:ip. */
static void instructions(WORD cs, WORD ip, UINT count)
{
    static struct insn n;
    BYTE code[16];
    BOOL big = (rights(cs) & 0x4000) != 0;
    DWORD first = (DWORD)(count + 5) * 2, at;
    UINT before, skip, i;
    MODULEENTRY m;
    WORD s;
    if (!load(cs, ip, code, 1)) {
        out("%04x:%04x cannot be read\n", cs, ip);
        return;
    }
    /* from a place before it: when they do not meet at ip, from one byte later */
    for (first = first > ip ? 0 : ip - first; ; first++) {
        for (at = first, before = 0; at < ip; before++) {
            load(cs, at, code, sizeof code);
            disasm(code, at, big, &n);
            at += n.len;
        }
        if (at == ip)
            break;
    }
    skip = before > count / 2 ? before - count / 2 : 0;
    for (at = first, i = 0; i < skip + count; i++) {
        if (!load(cs, at, code, 1))
            break;
        load(cs, at, code, sizeof code);
        disasm(code, at, big, &n);
        if (at == ip) {
            if (place(cs, &m, &s))
                out("(%s:%d:%04x)\n", (LPSTR)m.szModule, s, ip);
            else
                out("(no symbols found)\n");
        }
        if (i >= skip)
            out("%04x:%04x %-22s %s\n", cs, (WORD)at, (LPSTR)n.bytes, (LPSTR)n.text);
        at += n.len;
    }
}

static void system_info(void)
{
    static const struct { DWORD bit; char name[20]; } flags[] = {
        { WF_80x87, "Math coprocessor" }, { WF_CPU086, "8086" }, { WF_CPU186, "80186 or 80188" }, { WF_CPU286, "80286" },
        { WF_CPU386, "80386 or 80386 SX" }, { WF_CPU486, "80486" }, { WF_ENHANCED, "Enhanced mode" },
        { WF_LARGEFRAME, "EMS Large Frame" }, { WF_SMALLFRAME, "EMS Small Frame" }, { WF_PMODE, "Protect mode" },
        { WF_STANDARD, "Standard mode" },
    };
    static const struct { WORD id; char name[14]; } texts[] = { { 0x204, "System Build" }, { 0x202, "Username" }, { 0x203, "Organization" } };
    WORD v = (WORD)GetVersion();
    DWORD f = GetWinFlags();
    MEMMANINFO m;
    SYSHEAPINFO h;
    char b[80];
    WORD FAR *stack = (WORD FAR *)MAKELP(r.ss, 0);
    int i;
    out("System Info (info)\nSystem version %d.%02d\n%s build\n", LOBYTE(v), HIBYTE(v),
        (LPSTR)(GetSystemMetrics(SM_DEBUG) ? "Debug" : "Retail"));
    for (i = 0; i < 3; i++)
        if (LoadString(GetModuleHandle("USER"), texts[i].id, b, sizeof b))
            out("%s %s\n", (LPSTR)texts[i].name, (LPSTR)b);
    out("System Free Space %lu\n", GetFreeSpace(0));
    if (limit(r.ss) > 16)
        out("Stack base %u, top %u, lowest %u, size %u\n", stack[5], stack[7], stack[6], stack[7] - stack[5]);
    h.dwSize = sizeof h;
    if (SystemHeapInfo(&h))
        out("System resources:  USER: %d%% free, seg %04x  GDI: %d%% free, seg %04x\n", h.wUserFreePercent,
            (WORD)h.hUserSegment, h.wGDIFreePercent, (WORD)h.hGDISegment);
    m.dwSize = sizeof m;
    if (MemManInfo(&m)) {
        out("LargestFree %ld, MaxPagesAvail %ld, MaxPagesLockable %ld\n", m.dwLargestFreeBlock, m.dwMaxPagesAvailable, m.dwMaxPagesLockable);
        out("TotalLinear %ld, TotalUnlockedPages %ld, FreePages %ld\n", m.dwTotalLinearSpace, m.dwTotalUnlockedPages, m.dwFreePages);
        out("TotalPages %ld, FreeLinearSpace %ld, SwapFilePages %ld\n", m.dwTotalPages, m.dwFreeLinearSpace, m.dwSwapFilePages);
        out("Page Size %d\n", m.wPageSize);
    }
    out("%d tasks executing.\nWinFlags -\n", GetNumTasks());
    for (i = 0; i < sizeof flags / sizeof flags[0]; i++)
        if (f & flags[i].bit)
            out("  %s\n", (LPSTR)flags[i].name);
    section_end();
}

/** @brief A frame's own bytes, from sp to bp. */
static void locals(WORD ss, WORD sp, WORD bp)
{
    WORD row, i;
    BYTE v;
    if (bp <= sp || bp - sp > 4096)
        return;
    for (row = sp & 0xFFF0; row < bp; row += 16) {
        out("ss:%04x ", row);
        for (i = 0; i < 16 && row + i < bp; i++)
            if (row + i < sp)
                out("   ");
            else {
                load(ss, row + i, &v, 1);
                out("%02x ", v);
            }
        out("\n");
        if (row > 0xFFE0)
            break;
    }
    out("\n");
}

/**
 * @brief The calls that led here.
 * @param code when not 0: frames before the first in this segment are left out
 * @param listed so many with instructions
 */
static void stack_dump(WORD ss, WORD cs, WORD ip, WORD bp, WORD sp, WORD code, UINT listed)
{
    STACKTRACEENTRY s;
    char at[40];
    UINT n = 0, all;
    BOOL more;
    out("Stack Dump (stack)\n");
    s.dwSize = sizeof s;
    more = StackTraceCSIPFirst(&s, ss, cs, ip, bp);
    for (all = 0; more && all < 200; all++, more = StackTraceNext(&s)) {
        if (code && s.wCS != code)
            continue;
        code = 0;
        where(s.wCS, s.wIP, at);
        out("Stack Frame %d is %-28s ss:bp %04x:%04x\n", n, (LPSTR)at, s.wSS, s.wBP);
        if (set.show[S_LOC] && sp)
            locals(s.wSS, sp, s.wBP);
        if (sp)
            sp = s.wBP;
        if (n < listed) {
            instructions(s.wCS, s.wIP, 8);
            out("\n");
        }
        n++;
    }
    flush();
}

/** @brief A program's file: size, date, time. */
static void file_info(LPCSTR path)
{
    OFSTRUCT o;
    HFILE f = OpenFile(path, &o, OF_READ | OF_SHARE_DENY_NONE);
    WORD d, t;
    if (f == HFILE_ERROR) {
        out("File Not Found\n");
        return;
    }
    d = *(WORD *)&o.reserved[0];
    t = *(WORD *)&o.reserved[2];
    out("%7ld %02d-%02d-%02d %2d:%02d\n", _llseek(f, 0, 2), d >> 5 & 15, d & 31, ((d >> 9) + 80) % 100, t >> 11, t >> 5 & 63);
    _lclose(f);
}

static void tasks(void)
{
    TASKENTRY t;
    MODULEENTRY m;
    BOOL more;
    out("System Tasks (tasks)\n");
    t.dwSize = sizeof t;
    for (more = TaskFirst(&t); more; more = TaskNext(&t)) {
        m.dwSize = sizeof m;
        if (!ModuleFindName(&m, t.szModule))
            continue;
        out("Task %8s, Handle %04x, Flags %04x, Info ", (LPSTR)t.szModule, (WORD)t.hTask, m.wcUsage);
        file_info(m.szExePath);
        out("  FileName %s\n", (LPSTR)m.szExePath);
    }
    section_end();
}

static void modules(void)
{
    MODULEENTRY m;
    BOOL more;
    out("System Modules (modules)\n");
    m.dwSize = sizeof m;
    for (more = ModuleFirst(&m); more; more = ModuleNext(&m)) {
        out("Module %8s, Handle %04x, Flags %04x, Info ", (LPSTR)m.szModule, (WORD)m.hModule, m.wcUsage);
        file_info(m.szExePath);
        out("  File %s\n", (LPSTR)m.szExePath);
    }
    section_end();
}

/** @brief Everything about the failure that the settings ask for. */
void report_sections(void)
{
    if (reports > FULL)
        return;
    if (set.show[S_REG]) registers();
    if (set.show[S_32B] && is386) registers32();
    if (set.show[S_DIS]) {
        out("Instruction Disassembly (disasm)\n");
        instructions(r.cs, r.ip, set.dislen);
        section_end();
    }
    if (set.show[S_INF]) system_info();
    if (set.show[S_STA]) stack_dump(r.ss, r.cs, r.ip, r.bp.w, r.sp.w, 0, set.disstack);
    if (set.show[S_TAS]) tasks();
    if (set.show[S_MOD]) modules();
}

/** @brief A parameter error: noted for the task's next failure, written at once if wanted. Runs as the task. */
void report_parameter(void)
{
    static BOOL first = TRUE;
    static UINT count;
    char time[32], at[40], name[12];
    last_code = (par_code & 0x7FFF) | 0x4000;
    last_address = par_address;
    last_value = par_value;
    last_task = GetCurrentTask();
    if (!set.show[S_PAR] || count > 60 || !log_open())
        return;
    count++;
    banner(time);
    who(name);
    where(HIWORD(par_address), LOWORD(par_address), at);
    out("%s had a 'Invalid Parameter (%x)' fault at %s\n", (LPSTR)name, last_code, (LPSTR)at);
    if (set.show[S_SUM])
        out("$tag$%s$Invalid Parameter (%x)$%s$param is %lx$%s\n", (LPSTR)name, last_code, (LPSTR)at, par_value, (LPSTR)time);
    out("$param$,  ");
    parameter_text(last_code, last_address, last_value);
    last_code = 0;                      /* (told; not again with the task's next failure) */
    section_end();
    if (first && !reports && set.show[S_INF]) {     /* (once: in the first report of all) */
        r.ss = par_ss;
        system_info();
    }
    first = FALSE;
    if (set.show[S_STA])
        stack_dump(par_ss, HIWORD((DWORD)(LPVOID)notify_callback), LOWORD((DWORD)(LPVOID)notify_callback), par_bp, 0,
                   HIWORD(par_address), 0);
    log_close();
}

/** @brief The line at Dr. Watson's own start and end. */
void start_stop(BOOL start)
{
    char time[32];
    if (!set.show[S_TIM] || !log_open())
        return;
    now(time);
    out(start ? "\nStart %s - %s\n" : "Stop %s - %s\n", (LPSTR)title, (LPSTR)time);
    log_close();
}
