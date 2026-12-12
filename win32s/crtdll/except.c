/*
 * except.c - w16's CRTDLL: what Microsoft's compiler's __try, __except and
 * __finally need from it (_except_handler2, _local_unwind2,
 * _global_unwind2 in fpu.asm, _abnormal_termination), _XcptFilter (the
 * start-up's filter: an exception to a signal), and signal and raise.
 * A frame of _except_handler2's: its registration (the previous frame,
 * the handler, the scope table, the try level) 16 bytes below the
 * function's EBP, the EXCEPTION_POINTERS' address 4 below that; the
 * scope table's entries the enclosing level, the filter (none: a
 * __finally) and the handler.
 */
#include "crt.h"

typedef struct {
    DWORD code, flags;
    void *rec, *addr;
    DWORD nparams, info[15];
} XREC;

typedef struct {
    int prev;
    void *filter;
    void *handler;
} SCOPE;

typedef struct REG {
    struct REG *next;
    void *handler;
    SCOPE *scope;
    int level;
} REG;

typedef struct {
    XREC *rec;
    void *ctx;
} XPTRS;

int __cdecl crt_call_ebp(void *fn, DWORD ebp);
void __cdecl crt_jump_ebp(void *fn, DWORD ebp);
void __cdecl _global_unwind2(REG *frame);
long K32 UnhandledExceptionFilter(void *);

static int unwinding;

#define EBP_OF(f) ((DWORD)(f) + 16)

void __cdecl _local_unwind2(REG *frame, int stop)
{
    unwinding++;
    while (frame->level != -1 && frame->level != stop) {
        SCOPE *s = &frame->scope[frame->level];
        frame->level = s->prev;
        if (!s->filter)
            crt_call_ebp(s->handler, EBP_OF(frame));
    }
    unwinding--;
}

int __cdecl _abnormal_termination(void)
{
    return unwinding != 0;
}

int __cdecl _except_handler2(XREC *rec, REG *frame, void *ctx, void *dc)
{
    XPTRS xp;
    int level;
    (void)dc;
    if (rec->flags & 6) {               /* EXCEPTION_UNWINDING, EXCEPTION_EXIT_UNWIND */
        _local_unwind2(frame, -1);
        return 1;                       /* ExceptionContinueSearch */
    }
    xp.rec = rec;
    xp.ctx = ctx;
    ((XPTRS **)frame)[-1] = &xp;       /* (what GetExceptionInformation reads) */
    for (level = frame->level; level != -1; level = frame->scope[level].prev) {
        SCOPE *s = &frame->scope[level];
        int r;
        if (!s->filter)
            continue;
        r = crt_call_ebp(s->filter, EBP_OF(frame));
        if (r < 0)
            return 0;                   /* EXCEPTION_CONTINUE_EXECUTION */
        if (r > 0) {
            _global_unwind2(frame);
            _local_unwind2(frame, level);
            frame->level = s->prev;
            crt_jump_ebp(s->handler, EBP_OF(frame));
        }
    }
    return 1;
}

/* ---- signals ---- */

#define NSIG 23
typedef void (__cdecl *SIGFN)(int);
static SIGFN handlers[NSIG];
#define SIG_DFL ((SIGFN)0)
#define SIG_IGN ((SIGFN)1)
#define SIG_ERR ((SIGFN)-1)

static int valid(int s)
{
    return s == 2 || s == 4 || s == 8 || s == 11 || s == 15 || s == 21 || s == 22;
}

SIGFN __cdecl signal(int s, SIGFN f)
{
    SIGFN o;
    if (!valid(s) || (f == SIG_ERR)) {
        crt_errno = EINVAL;
        return SIG_ERR;
    }
    o = handlers[s];
    handlers[s] = f;
    return o;
}

int crt_raise(int s)
{
    SIGFN f;
    if (!valid(s))
        return -1;
    f = handlers[s];
    if (f == SIG_IGN)
        return 0;
    if (f == SIG_DFL) {
        if (s == 22 || s == 2 || s == 21 || s == 15)
            _exit(3);
        _exit(3);
    }
    if (s != 8)
        handlers[s] = SIG_DFL;          /* (one call, then the default again) */
    if (s == 8)
        ((void (__cdecl *)(int, int))f)(s, 0x81);   /* _FPE_ code (UNVERIFIED which) */
    else
        f(s);
    return 0;
}

int __cdecl raise(int s)
{
    if (!valid(s))
        return -1;
    return crt_raise(s);
}

/* the start-up's filter: an access violation SIGSEGV, an illegal
   instruction SIGILL, the floating-point ones SIGFPE, to the program's
   handler if it set one; else the system's */
long __cdecl _XcptFilter(DWORD code, XPTRS *xp)
{
    int s = 0;
    SIGFN f;
    switch (code) {
    case 0xC0000005UL: s = 11; break;
    case 0xC000001DUL: case 0xC0000096UL: s = 4; break;
    case 0xC000008DUL: case 0xC000008EUL: case 0xC000008FUL: case 0xC0000090UL:
    case 0xC0000091UL: case 0xC0000092UL: case 0xC0000093UL: s = 8; break;
    }
    if (!s || (f = handlers[s]) == SIG_DFL)
        return UnhandledExceptionFilter(xp);
    if (f == SIG_IGN)
        return -1;                      /* EXCEPTION_CONTINUE_EXECUTION */
    handlers[s] = SIG_DFL;
    if (s == 8)
        ((void (__cdecl *)(int, int))f)(s, 0x81);
    else
        f(s);
    return -1;
}

/* _fpieee_flt: an IEEE exception's handler, given the record; this one
   hands the exception on (EXCEPTION_CONTINUE_SEARCH) */
int __cdecl _fpieee_flt(DWORD code, XPTRS *xp, int (__cdecl *h)(void *))
{
    (void)code, (void)xp, (void)h;
    return 0;
}
