/*
 * tk86a.c - TK86A.EXE, the helper task of TK86 (tests/apps/tk86.c, the
 * second KERNEL audit). With "D" after the record's address: its DTA
 * (INT 21h AH=1Ah) goes into a global block of its own, it yields to
 * TK86 once (which makes a DOS call meanwhile, so that DOS's context is
 * TK86's when this task ends) and ends with no DOS call after that: the
 * audit's C1, KERNEL set the ending task's DTA from its freed block.
 * Without a command line (TK86's copies with a changed NE header that
 * load) it ends at once. No log of its own: tk86.h.
 */
#include <windows.h>
#include "tk86.h"

extern WORD __cdecl init_regs[7];    /* ax bx cx dx si di es */
/* INT 21h AH=1Ah: the DTA at sel:0 */
static void set_dta(WORD sel);
#pragma aux set_dta = \
    "push ds" "mov ds, ax" "xor dx, dx" "mov ah, 1Ah" "int 21h" "pop ds" \
    parm [ax] modify [ax dx];

static WORD hex(const char FAR **p)
{
    WORD v = 0;
    const char FAR *s = *p;
    while (*s == ' ')
        s++;
    for (;;) {
        char c = *s;
        if (c >= '0' && c <= '9')
            v = v * 16 + (c - '0');
        else if (c >= 'A' && c <= 'F')
            v = v * 16 + (c - 'A' + 10);
        else
            break;
        s++;
    }
    *p = s;
    return v;
}

int __cdecl tmain(void)
{
    const char FAR *cmd = MAKELP(init_regs[6], init_regs[1]);
    WORD ds, off;
    tk86sh FAR *sh;
    HGLOBAL h;
    ds = hex(&cmd);
    off = hex(&cmd);
    if (!ds)
        return 0;
    sh = (tk86sh FAR *)MAKELP(ds, off);
    sh->task = (WORD)GetCurrentTask();
    while (*cmd == ' ')
        cmd++;
    if (*cmd == 'D') {
        h = GlobalAlloc(GMEM_FIXED, 128);
        if (h) {
            set_dta(SELECTOROF(GlobalLock(h)));
            sh->dta = 1;
        }
        Yield();
    }
    sh->done = 1;
    return 0;           /* start.asm: INT 21h AH=4Ch, the next DOS call */
}
