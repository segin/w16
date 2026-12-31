/**
 * @file dwt.c
 * @brief DWT.EXE: programs that fail, for Dr. Watson (tests/drwatson.sh; ARCHITECTURE.md 15.35).
 *
 * C:\DWT.TXT has letters. Without a command line it starts itself once for each, one after the other; with one it
 * waits a moment and fails as the letter says. What is left when it goes on (Ignore) is in C:\DWTOUT.TXT.
 */
#include <windows.h>

extern WORD o_ax, o_cx, o_si, o_di, o_es, o_sp1, o_sp2;  /* what a case has left (dwts.asm) */
static void say(LPCSTR s)
{
    OFSTRUCT of;
    HFILE f = OpenFile("C:\\DWTOUT.TXT", &of, OF_EXIST) == HFILE_ERROR ? _lcreat("C:\\DWTOUT.TXT", 0) : _lopen("C:\\DWTOUT.TXT", OF_WRITE);
    _llseek(f, 0, 2);
    _lwrite(f, s, lstrlen(s));
    _lclose(f);
}

/* dwts.asm: sel is 32 bytes */
void __cdecl __far null_read(WORD sel);
void __cdecl __far null_write(WORD sel);
void __cdecl __far over_read(WORD sel);
void __cdecl __far over_rmw(WORD sel);
void __cdecl __far code_write(WORD sel);
void __cdecl __far bad_selector(WORD sel);
void __cdecl __far bad_opcode(WORD sel);
void __cdecl __far divide(WORD sel);
void __cdecl __far rep_move(WORD sel);
void __cdecl __far rep_store_down(WORD sel);
void __cdecl __far pop_selector(WORD sel);
void __cdecl __far push_memory(WORD sel);
static int FAR deep(int n, WORD sel)
{
    volatile int here = 0x5A00 + n;
    if (n > 1)
        return deep(n - 1, sel) + here;
    null_read(sel);
    return here;
}

static void fail(char c)
{
    char b[80];
    HGLOBAL h = GlobalAlloc(GMEM_FIXED, 32);
    WORD sel = SELECTOROF(GlobalLock(h));
    int i;
    switch (c) {
    case 'a': null_read(sel); break;
    case 'b': null_write(sel); break;
    case 'c': over_read(sel); break;
    case 'd': over_rmw(sel); break;
    case 'e': code_write(sel); break;
    case 'f': bad_selector(sel); break;
    case 'g': bad_opcode(sel); break;
    case 'h': divide(sel); break;
    case 'i': rep_move(sel); break;
    case 'j': rep_store_down(sel); break;
    case 'k': pop_selector(sel); break;
    case 'l': push_memory(sel); break;
    case 'm': deep(5, sel); break;
    case 'n': SetWindowText((HWND)0xFFFF, "x"); null_read(sel); break;
    case 'o': for (i = 0; i < 5; i++) null_read(sel); break;
    case 'p': SelectObject((HDC)0xFFFF, (HGDIOBJ)0x1234); GlobalLock((HGLOBAL)0xFFFF); break;
    }
    wsprintf(b, "%c ax %04x cx %04x si %04x di %04x es %s sp %d\r\n", c, o_ax, o_cx, o_si, o_di,
             (LPSTR)(o_es ? "set" : "0"), o_sp2 - o_sp1);
    say(b);
}

int PASCAL WinMain(HINSTANCE me, HINSTANCE before, LPSTR line, int show)
{
    static char list[40], run[20];
    DWORD t;
    MSG m;
    HFILE f;
    int i;
    (void)me; (void)before; (void)show;
    if (*line) {
        for (t = GetTickCount(); GetTickCount() - t < 1500; )
            if (PeekMessage(&m, NULL, 0, 0, PM_REMOVE))
                DispatchMessage(&m);
        fail(*line);
        return 0;
    }
    f = _lopen("C:\\DWT.TXT", OF_READ);
    _lread(f, list, sizeof list - 1);
    _lclose(f);
    for (i = 0; list[i] >= 'a'; i++) {
        UINT n;
        wsprintf(run, "DWTF.EXE %c", list[i]);
        n = WinExec(run, SW_SHOWNORMAL);
        /* until it is gone and Dr. Watson has asked, and a little longer */
        for (t = GetTickCount(); GetTickCount() - t < 4000; ) {
            if (PeekMessage(&m, NULL, 0, 0, PM_REMOVE))
                DispatchMessage(&m);
            if ((n >= 32 && GetModuleHandle("DWTF")) || FindWindow(NULL, "Dr. Watson's Clues"))
                t = GetTickCount();
        }
    }
    say("end\r\n");
    return 0;
}
