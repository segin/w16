/* comt.c - COMT.EXE (DOS) and COMTW.EXE (Windows, run as the shell): a COM
 * port driven from a script, its results logged through the probe VxD
 * VXU.386 (tests/vxd/vxu.c), to compare virtual COM port devices (VCD;
 * ARCHITECTURE.md 12.32, tests/vcdprobe.sh). w16's own, test only.
 *
 * The script: C:\W.T for COMTW, the command line's file for COMT. Words
 * separated by blanks or lines; numbers are hexadecimal, times decimal
 * milliseconds:
 *   bN      port 1 to 4 from here on (3F8h, 2F8h, 3E8h, 2E8h)
 *   rN      register N read, as this VM sees it      pN  the hardware's
 *   wN=V    register N written                       hN=V  the hardware's
 *   RN WN=V a word read, written at register N
 *   IN,C    REP INSB of C bytes from register N
 *   zMS     wait           sN  flag N set        gN  wait until it is set
 *   vS,A,B,C,D   VCD's service S, EAX A, EBX B, ECX C, EDX D
 *   aA,B,C,D     VCD's API, AX A, BX B, CX C, DX D (Windows)
 *   iN      IRQ N's status    fN  VCD's focus to this VM for port N
 *   kN      the interrupt of IRQ N hooked (the bytes received collected,
 *           the interrupts counted), its mask opened; K  put back
 *   LN,MS   register N read all the time for MS (decimal) milliseconds
 *   BN      INT 14h AH=03h (the BIOS's port status) N times, 0.1 s apart (DOS)
 *   uN UN   IRQ N (0 to 7) unmasked, masked, at the VM's interrupt controller
 *   c       what was collected, logged; then emptied
 *   oT      the text T sent, each byte when the transmitter is empty
 *   xCMD    a program started (WinExec; blanks written as _)
 *   tT      the text T logged (blanks written as _)
 *   mM      a message box M (Windows)
 *   dT      the window with the title T: its rectangle, style and controls
 *   jN J    a bimodal interrupt handler for IRQ N of the port installed
 *           with VPICD's API, taken out (Windows; tests/apps/comts.asm)
 *   H       (after j) the calls the serial driver's own handler makes to
 *           VPICD's supervisor-mode API logged from its next OpenComm on
 *   E       EnableCommNotification to a window of its own, what comes logged
 *   the serial driver through USER (Windows):
 *   OSPEC   OpenComm (1024 bytes each way), SPEC as MODE's, SetCommState
 *   X       CloseComm        TT  WriteComm of the text T
 *   G       ReadComm, what came logged     Q  GetCommError
 *   YN      EscapeCommFunction N           S  SetCommState again
 *   q       the end
 *   with VXO.386, VCOMM's probe (tests/vxd/vxo.c; tests/vcommcmp.sh):
 *   VS,A..  VCOMM's service S (decimal) with up to six arguments: numbers, $ the port
 *           the last V4 opened, @N place N of VXO's buffer, & its
 *           notification procedure, * this VM
 *   DN,C    C bytes of VXO's buffer from N on logged
 *   FN=HH.. bytes put there (hexadecimal)      AN=T  a text put there
 *   C       the buffer filled with 0, 1, 2 ...
 *   P       the open port's structure logged
 *   NE      COM9's client notified of events E    MV  what COM9's functions return
 */
#ifdef WINPROBE
#include <windows.h>
extern WORD __cdecl init_regs[7];
extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);
extern WORD __cdecl __far bis_install(WORD irq, WORD port, void __far *vpicd);
extern WORD __cdecl __far bis_remove(void __far *vpicd);
extern WORD __cdecl __far bis_watch(WORD __far *w);
#else
#include <dos.h>
#include <i86.h>
#include <fcntl.h>
#include <string.h>
typedef unsigned short WORD;
typedef unsigned char BYTE;
typedef unsigned long DWORD;
#endif
extern void __cdecl __far vx_int2f(WORD __far *regs);
extern void __cdecl __far vx_call(void __far *entry, WORD __far *regs);

BYTE inb(WORD port);
#pragma aux inb = "in al,dx" parm [dx] value [al];
void outb(WORD port, BYTE v);
#pragma aux outb = "out dx,al" parm [dx] [al];
WORD inw(WORD port);
#pragma aux inw = "in ax,dx" parm [dx] value [ax];
void outw(WORD port, WORD v);
#pragma aux outw = "out dx,ax" parm [dx] [ax];
void insb(WORD port, void __far *p, WORD n);
#pragma aux insb = "cld" "rep insb" parm [dx] [es di] [cx] modify [di cx];
void cli_(void);
#pragma aux cli_ = "cli";
void sti_(void);
#pragma aux sti_ = "sti";
WORD get_ds(void);
#pragma aux get_ds = "mov ax,ds" value [ax];

static char script[4096], line[256];
static int ll;
static void __far *vxu, __far *vcd, __far *vxo;
#ifdef WINPROBE
static int cid = -1;
static DCB dcb;
#endif
static WORD base = 0x3F8;

static void put(const char *s) { while (*s && ll < 250) line[ll++] = *s++; line[ll] = 0; }
static void hx(DWORD v, int n)
{
    char b[2];
    b[1] = 0;
    while (n--) { b[0] = "0123456789ABCDEF"[(WORD)(v >> (n * 4)) & 15]; put(b); }
}
/* a call of VXU's API; AX comes back */
static WORD api(WORD f, WORD bx, WORD dx)
{
    WORD r[8];
    r[0] = f; r[1] = bx; r[2] = 0; r[3] = dx; r[4] = r[5] = 0; r[6] = get_ds(); r[7] = 0;
    if (vxu) vx_call(vxu, r);
    return r[0];
}
/* a call of VXO's */
static void vapi(WORD f, WORD bx, WORD cx, WORD dx)
{
    WORD r[8];
    r[0] = f; r[1] = bx; r[2] = cx; r[3] = dx; r[4] = r[5] = 0; r[6] = get_ds(); r[7] = 0;
    if (vxo) vx_call(vxo, r);
}
static void flush_(void) { api(1, 0, (WORD)line); ll = 0; line[0] = 0; }

/* give the others time: messages in Windows, INT 2Fh 1680h in a box */
static void idle(void)
{
#ifdef WINPROBE
    MSG m;
    while (PeekMessage(&m, 0, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
#else
    WORD r[8];
    r[0] = 0x1680; r[6] = get_ds();
    vx_int2f(r);
#endif
}
static void wait_ms(WORD ms)
{
    WORD t = api(9, 0, 0);
    while ((WORD)(api(9, 0, 0) - t) < ms) idle();
}
static void __far *entry(WORD id)
{
    WORD r[8];
    r[0] = 0x1684; r[1] = id; r[2] = r[3] = r[4] = r[5] = 0; r[6] = get_ds();
    r[5] = 0;
    vx_int2f(r);
    return (void __far *)(((DWORD)r[6] << 16) | r[5]);
}

/* ---- the interrupt ---- */
static WORD ibase, irq;
static int hooked;
static BYTE got[512], lsrs;
static WORD ngot, nint, ntx, nms, nls, empty_int;
static BYTE oldmask;
static void (__interrupt __far *oldvec)();
static void __interrupt __far isr(void)
{
    BYTE i;
    int n = 0;
    nint++;
    while (!((i = inb(ibase + 2)) & 1)) {
        n++;
        switch (i & 6) {
        case 4: if (ngot < sizeof(got)) got[ngot++] = inb(ibase); else inb(ibase); break;
        case 6: lsrs |= inb(ibase + 5); nls++; break;
        case 2: ntx++; break;
        case 0: inb(ibase + 6); nms++; break;
        }
        if (n > 600) break;
    }
    if (!n) empty_int++;
    outb(0x20, 0x20);
}
void setvec(BYTE v, void (__interrupt __far *f)());
#pragma aux setvec = "push ds" "mov ds,cx" "mov ah,25h" "int 21h" "pop ds" parm [al] [cx dx] modify [ax];
void (__interrupt __far *getvec(BYTE v))();
#pragma aux getvec = "mov ah,35h" "int 21h" parm [al] value [es bx] modify [ax];
static void hook(WORD n)
{
    irq = n; ibase = base;
    oldvec = getvec((BYTE)(8 + n));
    setvec((BYTE)(8 + n), isr);
    cli_();
    oldmask = inb(0x21);
    outb(0x21, oldmask & ~(1 << n));
    sti_();
    hooked = 1;
}
static void unhook(void)
{
    if (!hooked) return;
    cli_();
    outb(0x21, inb(0x21) | (oldmask & (1 << irq)));
    sti_();
    setvec((BYTE)(8 + irq), oldvec);
    hooked = 0;
}

/* ---- the script ---- */
static char *p;
static DWORD hexn(void)
{
    DWORD v = 0;
    for (;; p++) {
        int c = *p | 0x20, d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else break;
        v = v * 16 + d;
    }
    return v;
}
static WORD dec(void) { WORD v = 0; while (*p >= '0' && *p <= '9') v = v * 10 + *p++ - '0'; return v; }
/* a word of the script, _ a blank */
static void word_(char *w, int n)
{
    int i = 0;
    while (*p > ' ' && i < n - 1) { w[i++] = *p == '_' ? ' ' : *p; p++; }
    w[i] = 0;
}

#ifdef WINPROBE
static HWND nwnd;
/* WM_COMMNOTIFY logged */
LRESULT __far __pascal __export nproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_COMMNOTIFY) {
        put("WM_COMMNOTIFY id "); hx(w, 2); put(" code "); hx(LOWORD(l), 2); flush_();
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}
#endif

static int strlen_(const char *t) { int n = 0; while (t[n]) n++; return n; }

static int step(void)
{
    static const WORD bases[4] = { 0x3F8, 0x2F8, 0x3E8, 0x2E8 };
    static char w[80];
    static DWORD blk[6];
    static BYTE buf[64];
    WORD r[8], n, v, i;
    char op;
    while (*p && *p <= ' ') p++;
    if (!*p) return 0;
    op = *p++;
    switch (op) {
    case 'b': base = bases[(hexn() - 1) & 3]; break;
    case 'r': n = (WORD)hexn(); v = inb(base + n); put("r"); hx(n, 1); put("="); hx(v, 2); flush_(); break;
    case 'p': n = (WORD)hexn(); v = api(2, 0, base + n); put("hw"); hx(n, 1); put("="); hx(v, 2); flush_(); break;
    case 'w': n = (WORD)hexn(); p++; outb(base + n, (BYTE)hexn()); break;
    case 'h': n = (WORD)hexn(); p++; api(3, (WORD)hexn(), base + n); break;
    case 'R': n = (WORD)hexn(); v = inw(base + n); put("R"); hx(n, 1); put("="); hx(v, 4); flush_(); break;
    case 'W': n = (WORD)hexn(); p++; outw(base + n, (WORD)hexn()); break;
    case 'I':
        n = (WORD)hexn(); p++; v = (WORD)hexn();
        insb(base + n, buf, v);
        put("I"); hx(n, 1); put("=");
        for (i = 0; i < v; i++) hx(buf[i], 2);
        flush_();
        break;
    case 'z': wait_ms(dec()); break;
    case 'L':
        n = (WORD)hexn(); p++; v = dec();
        for (i = api(9, 0, 0); (WORD)(api(9, 0, 0) - i) < v; ) {
            int k;
            for (k = 0; k < 50; k++) inb(base + n);
            idle();
        }
        break;
    case 's': api(5, dec(), 0); break;
    case 'g':
        n = dec();
        v = api(9, 0, 0);
        for (i = 0; !api(6, n, 0); ) {
            idle();
            if ((WORD)(api(9, 0, 0) - v) > 60000u) { v = api(9, 0, 0); if (++i == 3) { put("flag never set"); flush_(); return 0; } }
        }
        break;
    case 'v':
        for (i = 0; i < 6; i++) blk[i] = 0;
        for (i = 0; i < 5; i++) { blk[i] = hexn(); if (*p != ',') break; p++; }
        api(4, 0, (WORD)blk);
        break;
    case 'a':
        for (i = 0; i < 8; i++) r[i] = 0;
        for (i = 0; i < 4; i++) { r[i] = (WORD)hexn(); if (*p != ',') break; p++; }
        r[6] = get_ds();
        if (!vcd) { put("no API"); flush_(); break; }
        put("api "); hx(r[0], 4); put(" "); hx(r[1], 4); put(" "); hx(r[2], 4); put(" "); hx(r[3], 4);
        vx_call(vcd, r);
        put(" -> "); hx(r[0], 4); put(" "); hx(r[1], 4); put(" "); hx(r[2], 4); put(" "); hx(r[3], 4);
        put(" cf "); hx(r[7] & 1, 1);
        flush_();
        break;
    case 'i': api(7, (WORD)hexn(), 0); break;
    case 'f': api(8, (WORD)hexn(), 0); break;
    case 'k': hook((WORD)hexn()); break;
    case 'K': unhook(); break;
    case 'u': n = (WORD)hexn(); cli_(); outb(0x21, inb(0x21) & ~(1 << n)); sti_(); break;
    case 'U': n = (WORD)hexn(); cli_(); outb(0x21, inb(0x21) | (1 << n)); sti_(); break;
    case 'c':
        cli_();
        put("got "); hx(ngot, 3); put(" sum ");
        for (v = 0, i = 0; i < ngot; i++) v = v * 31 + got[i];
        hx(v, 4); put(" \"");
        for (i = 0; i < ngot && i < 40; i++) { w[0] = got[i] >= ' ' && got[i] < 127 ? got[i] : '.'; w[1] = 0; put(w); }
        put("\" ints "); put(nint ? "some" : "0"); put(" tx "); hx(ntx, 2); put(" ms "); hx(nms, 2);
        put(" ls "); hx(nls, 2); put(" lsr "); hx(lsrs, 2);
        ngot = nint = ntx = nms = nls = empty_int = 0; lsrs = 0;
        sti_();
        flush_();
        break;
    case 'o':
        word_(w, sizeof(w));
        for (i = 0; w[i]; i++) {
            for (n = 0; n < 60000u && !(inb(base + 5) & 0x20); n++) ;
            outb(base, w[i]);
        }
        break;
    case 'V': {
        static DWORD a[7];
        for (i = 0; i < 7; i++) a[i] = 0;
        for (i = 0; i < 7; i++) {
            DWORD k = 0;
            if (*p == '$') k = 0xEA000000, p++;
            else if (*p == '@') k = 0xEB000000, p++;
            else if (*p == '&') k = 0xEC000000, p++;
            else if (*p == '*') k = 0xED000000, p++;
            a[i] = i ? k + hexn() : dec();
            if (*p != ',') break;
            p++;
        }
        vapi(1, 0, 0, (WORD)a);
        break;
    }
    case 'D': n = (WORD)hexn(); p++; vapi(2, 0, (WORD)hexn(), n); break;
    case 'F':
        n = (WORD)hexn(); p++;
        while (*p > ' ') { char h[3]; char *q = p + 2; h[0] = p[0]; h[1] = p[1]; h[2] = 0; p = h; v = (WORD)hexn(); p = q; vapi(3, n++, 0, v); }
        break;
    case 'A': n = (WORD)hexn(); p++; word_(w, sizeof(w)); for (i = 0; i <= (WORD)strlen_(w); i++) vapi(3, n + i, 0, w[i]); break;
    case 'C': vapi(7, 0, 0, 0); break;
    case 'P': vapi(4, 0, 0, 0); break;
    case 'N': vapi(5, (WORD)hexn(), 0, 0); break;
    case 'M': vapi(6, (WORD)hexn(), 0, 0); break;
    case 't': word_(w, sizeof(w)); put(w); flush_(); break;
#ifndef WINPROBE
    case 'B':
        for (n = dec(); n; n--) {
            union REGS q;
            q.h.ah = 3;
            q.x.dx = base == 0x3F8 ? 0 : 1;
            int86(0x14, &q, &q);
            { WORD t = api(9, 0, 0); while ((WORD)(api(9, 0, 0) - t) < 100) ; }     /* (no yielding: an idle box may sleep for seconds) */
        }
        break;
#endif
#ifdef WINPROBE
    case 'x': word_(w, sizeof(w)); n = WinExec(w, SW_SHOWNOACTIVATE); if (n < 32) { put("WinExec "); hx(n, 4); flush_(); } break;
    case 'd': {
        HWND h, c;
        RECT q;
        word_(w, sizeof(w));
        for (n = 0; n < 200; n++) {                                               /* (up to 20 s) */
            char t[40];
            for (h = GetWindow(GetDesktopWindow(), GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) {
                t[0] = 0;
                GetWindowText(h, t, sizeof(t));
                if (!lstrcmp(t, w)) break;
            }
            if (h) break;
            wait_ms(100);
        }
        wait_ms(500);
        if (!h)
            for (c = GetWindow(GetDesktopWindow(), GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
                char t[40];
                t[0] = 0;
                GetWindowText(c, t, sizeof(t));
                if (t[0]) { put("there is \""); put(t); put("\""); flush_(); }
            }
        if (!h || !IsWindow(h)) { put("no window "); put(w); flush_(); break; }
        for (c = h; c; c = c == h ? GetWindow(h, GW_CHILD) : GetWindow(c, GW_HWNDNEXT)) {
            GetWindowRect(c, &q);
            put("wnd id "); hx(c == h ? 0 : GetDlgCtrlID(c), 4); put(" style "); hx(GetWindowLong(c, GWL_STYLE), 8);
            put(" at "); hx(q.left, 3); put(" "); hx(q.top, 3); put(" size "); hx(q.right - q.left, 3); put(" "); hx(q.bottom - q.top, 3);
            GetClassName(c, w, 20); put(" "); put(w);
            GetWindowText(c, w, sizeof(w)); put(" \""); put(w); put("\""); flush_();
        }
        break;
    }
    case 'm': word_(w, sizeof(w)); MessageBox(0, w, "COMT", MB_OK); break;
    case 'O': {
        char nm[6];
        word_(w, sizeof(w));
        for (i = 0; i < 4; i++) nm[i] = w[i];
        nm[4] = 0;
        cid = OpenComm(nm, 1024, 1024);
        put("OpenComm "); put(nm); put(" "); hx((WORD)cid, 4);
        i = BuildCommDCB(w, &dcb);
        dcb.Id = (BYTE)cid;
        if (cid >= 0) { put(" SetCommState "); hx((WORD)SetCommState(&dcb), 4); }
        flush_();
        break;
    }
    case 'j': n = (WORD)hexn(); v = bis_install(n, base, entry(3)); put("install "); hx(v & 1, 1); flush_(); break;
    case 'H': { static WORD ww[4]; bis_watch(ww); api(10, 0, (WORD)ww); break; }
    case 'E':
        if (!nwnd) {
            WNDCLASS wc;
            wc.style = 0; wc.lpfnWndProc = nproc; wc.cbClsExtra = wc.cbWndExtra = 0;
            wc.hInstance = (HINSTANCE)init_regs[5]; wc.hIcon = 0; wc.hCursor = 0;
            wc.hbrBackground = 0; wc.lpszMenuName = 0; wc.lpszClassName = "COMTW";
            RegisterClass(&wc);
            nwnd = CreateWindow("COMTW", "", WS_OVERLAPPED, 0, 0, 0, 0, 0, 0, (HINSTANCE)init_regs[5], 0);
        }
        SetCommEventMask(cid, EV_RXCHAR | EV_CTS | EV_DSR | EV_TXEMPTY | EV_ERR);
        put("EnableCommNotification "); hx((WORD)EnableCommNotification(cid, nwnd, 4, 2), 4); flush_();
        break;
    case 'J': v = bis_remove(entry(3)); put("remove "); hx(v & 1, 1); flush_(); break;
    case 'S': put("SetCommState "); hx((WORD)SetCommState(&dcb), 4); flush_(); break;
    case 'X': put("CloseComm "); hx((WORD)CloseComm(cid), 4); flush_(); break;
    case 'T': word_(w, sizeof(w)); put("WriteComm "); hx((WORD)WriteComm(cid, w, lstrlen(w)), 4); flush_(); break;
    case 'G': {
        int k, total = 0, sum = 0;
        while ((k = ReadComm(cid, (LPSTR)buf, sizeof(buf))) > 0) {
            for (i = 0; i < (WORD)k; i++) {
                if (total++ < 40) { w[0] = buf[i] >= ' ' && buf[i] < 127 ? buf[i] : '.'; w[1] = 0; put(w); }
                sum = sum * 31 + buf[i];
            }
        }
        put(" ReadComm "); hx((WORD)total, 4); put(" sum "); hx((WORD)sum, 4); put(" last "); hx((WORD)k, 4);
        flush_();
        break;
    }
    case 'Q': {
        COMSTAT cs;
        put("GetCommError "); hx((WORD)GetCommError(cid, &cs), 4);
        put(" status "); hx(cs.status, 2); put(" in "); hx(cs.cbInQue, 4); put(" out "); hx(cs.cbOutQue, 4);
        flush_();
        break;
    }
    case 'Y': n = (WORD)hexn(); put("Escape "); hx(n, 2); put(" "); { LONG l = EscapeCommFunction(cid, n); hx((DWORD)l, 8); } flush_(); break;
#endif
    case ';': while (*p && *p != '\n') p++; break;
    case 'q': return 0;
    default: put("bad script: "); w[0] = op; w[1] = 0; put(w); flush_(); return 0;
    }
    return 1;
}

static void run(void)
{
    vxu = entry(0x7E56);
    vcd = entry(0x000E);
    vxo = entry(0x7E57);
    put(vcd ? "start, VCD API" : "start, no VCD API");
    flush_();
    p = script;
    while (step()) ;
    unhook();
    put("end");
    flush_();
}

#ifdef WINPROBE
int __cdecl tmain(void)
{
    HFILE f;
    int n;
    WaitEvent(0);
    InitApp((HINSTANCE)init_regs[5]);
    f = _lopen("C:\\W.T", 0);
    if (f == HFILE_ERROR) return 1;
    n = _lread(f, script, sizeof(script) - 1);
    _lclose(f);
    script[n > 0 ? n : 0] = 0;
    run();
    return 0;
}
#else
int main(int argc, char **argv)
{
    int f;
    unsigned n = 0;
    if (argc < 2 || _dos_open(argv[1], O_RDONLY, &f)) return 1;
    _dos_read(f, script, sizeof(script) - 1, &n);
    _dos_close(f);
    script[n] = 0;
    run();
    return 0;
}
#endif
