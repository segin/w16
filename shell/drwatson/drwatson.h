/**
 * @file drwatson.h
 * @brief w16 Dr. Watson (DRWATSON.EXE): shared definitions.
 *
 * Waits as an icon and writes a report into DRWATSON.LOG when a program fails. Made from a clean-room specification and
 * from Windows 3.1's logs of our own failing programs (tests/drwatson.sh). hook.asm: TOOLHELP's callbacks, which run on
 * the failing program's stack, and their way onto ours; fault.c: what the instruction did wrong, and going on behind
 * it; report.c: the log; main.c: window, settings, the user's notes; disasm.c: the disassembler. Medium model, no C
 * runtime.
 */
#ifndef DRWATSON_H
#define DRWATSON_H

#include <windows.h>
#ifndef RC_INVOKED
#include <toolhelp.h>
#include <string.h>
#include "disasm.h"
#endif

#define ICO_APP         1
#define DLG_CLUES       100
#define ID_PROMPT       101
#define ID_CLUES        102

#ifndef RC_INVOKED

#define WM_ABOUT        (WM_USER + 0x16)
#define WM_LARGE        (WM_USER + 0x17)
#define WM_CLUES        (WM_USER + 0x18)

/** @brief A register, whole and its low word. */
typedef union { DWORD l; WORD w; } REG;

/** @brief The failing program's registers (hook.asm knows the order). */
struct regs {
    REG ax, bx, cx, dx, si, di, bp, sp, fl;
    WORD ip, cs, ss, ds, es, fs, gs;
};

/* sections and other things that settings turn on and off, in the order of their names in main.c */
enum { S_CLU, S_DEB, S_DIS, S_ERR, S_INF, S_LOC, S_MOD, S_PAR, S_REG, S_SEG, S_SOU, S_STA, S_SUM, S_TAS, S_TIM, S_32B, S_COUNT };

struct settings {
    UINT dislen, disstack, trapzero, gpcontinue;
    char log[160];
    BYTE show[S_COUNT];
};
extern struct settings set;

/* main.c */
extern HWND wnd;
extern UINT reports;            /* failures seen */
extern UINT burst;              /* so many more are passed over without a word */
extern const char title[];

/* hook.asm */
extern struct regs r;
extern WORD is386, busy, private_sp, trap_number;
extern WORD par_code;
extern DWORD par_address, par_value;
extern WORD par_ss, par_bp;
void FAR PASCAL fault_callback(void);
BOOL FAR PASCAL notify_callback(WORD, DWORD);
WORD __cdecl __far rights(WORD sel);            /* LAR's access byte, bit 8: it has one; bit 14: 32 bits */
DWORD __cdecl __far limit(WORD sel);

/* fault.c */
extern char problem[48];
void explain(struct insn *n);
BOOL can_go_on(const struct insn *n);
void go_on(const struct insn *n);
BOOL load(WORD sel, DWORD off, BYTE *to, int n);

/* report.c */
BOOL log_open(void);
void log_close(void);
void __cdecl out(LPCSTR format, ...);
void now(char *b);
void where(WORD cs, WORD ip, char *b);
void report_head(const struct insn *n);
void report_sections(void);
void report_parameter(void);
void start_stop(BOOL start);

#endif
#endif
