/*
 * thunk.c - stand-ins for imports that cannot be resolved.
 *
 * Each thunk is 8 bytes of code:   B8 lo hi        mov ax, <index>
 *                                  EA ofs seg      jmp far unimpl_entry
 * (a trace thunk pushes the index instead: 68 lo hi, push <index>, and
 * jumps to trace_entry, so the callee gets the caller's AX)
 * unimpl_entry (kentry.asm) reports the call and ends the task with exit
 * code 0FFh. Loading never fails just because an API is missing; the gap
 * shows up only if the program actually calls it.
 *
 * Thunks live in blocks of TB_COUNT, chained; another block is made when
 * all are used. A block holds the thunks' code (run through a code alias)
 * followed by their descriptions. The index is 16 bits (the immediate of
 * "mov ax"), which bounds the number of distinct missing imports.
 */
#include "kernel.h"

#define TB_COUNT    64          /* thunks per block */
#define THUNK_SIZE  8
#define NAME_MAX    32          /* longest import name reported */

typedef struct thunkinfo {
    char mod[MODNAME_MAX + 1];
    u16  ordinal;               /* 0 when imported by name */
    char name[NAME_MAX + 1];
    u8   len;                   /* the whole name's length, and */
    u16  sum;                   /* a sum over all of it: names over
                                   NAME_MAX sharing their start no longer
                                   share a thunk (KERNEL audit, L10) */
    u32  real;                  /* a trace thunk's target, else 0 */
} thunkinfo;

typedef struct tblock {
    u8  code[TB_COUNT * THUNK_SIZE];
    thunkinfo info[TB_COUNT];
    u16 next;                   /* data selector of the next block */
    u16 code_sel;               /* code alias of this block */
} tblock;

static u16 first;               /* data selector of the first block */
static u16 count;               /* thunks made */

void thunk_init(void)
{
    first = 0;
    count = 0;
}

static tblock FAR *block(u16 sel)
{
    return MK_FP(sel, 0);
}

/* The block holding thunk `index`, made if needed (and allowed). */
static tblock FAR *block_of(u16 index, int make)
{
    u16 sel = first, prev = 0, n = index / TB_COUNT;
    while (sel && n) {
        prev = sel;
        sel = block(sel)->next;
        n--;
    }
    if (!sel && make && !n) {
        u16 cs;
        if (!galloc(GMEM_FIXED, sizeof(tblock), 0, &sel))
            return NULL;
        cs = dpmi_alloc_desc(1);
        if (!cs || !dpmi_set_desc(cs, dpmi_get_base(sel), sizeof(tblock) - 1, 1)) {
            if (cs)
                dpmi_free_desc(cs);
            GlobalFree(sel);
            return NULL;
        }
        block(sel)->code_sel = cs;
        if (prev)
            block(prev)->next = sel;
        else
            first = sel;
    }
    return sel ? block(sel) : NULL;
}

static int make(const char FAR *mod, u16 ordinal, const u8 FAR *pname,
                u16 *sel, u16 *off, u32 real);

int thunk_make(const char FAR *mod, u16 ordinal, const u8 FAR *pname,
               u16 *sel, u16 *off)
{
    return make(mod, ordinal, pname, sel, off, 0);
}

/* A thunk that records each call (trace_note) and goes on to real. */
int thunk_trace(const char FAR *mod, u16 ordinal, u16 *sel, u16 *off)
{
    u32 real = ((u32)*sel << 16) | *off;
    return make(mod, ordinal, NULL, sel, off, real);
}

static int make(const char FAR *mod, u16 ordinal, const u8 FAR *pname,
                u16 *sel, u16 *off, u32 real)
{
    u16 i, n;
    u8 FAR *code;
    char name[NAME_MAX + 1];
    tblock FAR *b;
    thunkinfo FAR *t;
    void (__far *target)(void) = real ? trace_entry : unimpl_entry;
    u8 len = 0;
    u16 sum = 0;

    name[0] = 0;
    if (pname) {
        n = pname[0] < NAME_MAX ? pname[0] : NAME_MAX;
        for (i = 0; i < n; i++)
            name[i] = (char)pname[1 + i];
        name[n] = 0;
        len = pname[0];
        for (i = 0; i < len; i++) {
            u8 c = pname[1 + i];
            sum = (u16)((sum << 1 | sum >> 15) + (c >= 'a' && c <= 'z' ? c - 32 : c));
        }
    }
    /* (block by block: block_of for each thunk walked the chain from
       its start every time) */
    for (i = 0, b = first ? block(first) : NULL; i < count; i++) {
        if (i && i % TB_COUNT == 0)
            b = block(b->next);
        t = &b->info[i % TB_COUNT];
        if (t->ordinal == ordinal && kstricmp(t->mod, mod) == 0 &&
            kstricmp(t->name, name) == 0 && t->len == len && t->sum == sum &&
            t->real == real)
            goto found;
    }
    if (count == 0xFFFF)
        return 0;
    i = count;
    b = block_of(i, 1);
    if (!b)
        return 0;
    count++;
    t = &b->info[i % TB_COUNT];
    for (n = 0; n < MODNAME_MAX && mod[n]; n++)
        t->mod[n] = mod[n];
    t->mod[n] = 0;
    t->ordinal = ordinal;
    kmemcpy(t->name, name, sizeof name);
    t->len = len;
    t->sum = sum;
    t->real = real;
    code = &b->code[(i % TB_COUNT) * THUNK_SIZE];
    code[0] = real ? 0x68 : 0xB8;       /* push imm16 / mov ax, imm16 */
    code[1] = (u8)i;
    code[2] = (u8)(i >> 8);
    code[3] = 0xEA;
    code[4] = (u8)FP_OFF(target);
    code[5] = (u8)(FP_OFF(target) >> 8);
    code[6] = (u8)FP_SEG(target);
    code[7] = (u8)(FP_SEG(target) >> 8);
found:
    *sel = b->code_sel;
    *off = (i % TB_COUNT) * THUNK_SIZE;
    return 1;
}

void __cdecl unimpl_report(u16 index)
{
    tblock FAR *b = index < count ? block_of(index, 0) : NULL;
    kdbg("w16: call to unimplemented ");
    if (b) {
        thunkinfo FAR *t = &b->info[index % TB_COUNT];
        kdbg(t->mod);
        kdbg(".");
        if (t->name[0])
            kdbg(t->name);
        else
            kputdec(t->ordinal);
    }
    kdbg("\r\n");
}

void where(u16 sel);             /* fault.c */

/* ---- the import trace (a debugging aid for the Windows boot) ----
   SYSTEM.INI [w16] trace=MOD.ORD,MOD.ORD,... makes the loader bind those
   imports to trace thunks: each call is recorded (thunk, caller CS:IP,
   AX, BX, CX, DX, SI, DI and the first 6 stack words above the return
   address, DS)
   in a ring the fault and watchdog reports print. */
#define TR_N 400
typedef struct trrec { u16 idx, ip, cs, ax, bx, cx, dx, si, di, ds, arg[6], rax, rdx, ret; } trrec;
static trrec trring[TR_N];
static u16 trpos, trcount;

/* called by trace_entry (kentry.asm) with the thunk's index and the
   caller's frame (return IP, CS, arguments) and registers; returns the
   real target */
char trace_from[9];     /* [w16] tracefrom=MODULE (winboot.c): only its calls */
int trace_ret_on;       /* [w16] traceret=1 (winboot.c): the results too */
u16 trace_stop;         /* [w16] tracestop=N (winboot.c): the ring printed
                           once N calls were recorded (no fault needed) */

/* [w16] traceret=1: the traced calls still to return, with the caller's
   return address, which trace_note replaced by trace_ret (kentry.asm).
   A call returns on the stack it was made on, below the frames of calls
   made before it: the pending call of that stack whose return address
   lies nearest below the stack pointer at the return is the one. */
#define TP_N 64
static struct { u16 ss, slot, ip, cs, rec, seq, poff, pseg; } tpend[TP_N];
u16 trace_dump_arg;     /* [w16] tracedumparg=N (winboot.c) */
u16 trace_dump;         /* [w16] tracedump=1 (winboot.c): with int21log and
                           traceret, the 8 bytes at the far pointer in the
                           call's last two argument words (GetWindowRect's
                           and GetClientRect's RECT) after its result */
extern void __far trace_ret(void);
#pragma aux trace_ret "*"

u32 __cdecl trace_ret_note(u16 ss, u16 sp, u16 ax, u16 dx)
{
    u16 i, best = TP_N;
    for (i = 0; i < TP_N; i++)
        if (tpend[i].cs && tpend[i].ss == ss && tpend[i].slot < sp &&
            (best == TP_N || tpend[i].slot > tpend[best].slot))
            best = i;
    if (best == TP_N)
        return 0;                       /* (cannot happen) */
    {
        trrec *r = &trring[tpend[best].rec];
        u32 ret = ((u32)tpend[best].cs << 16) | tpend[best].ip;
        if (r->ret == tpend[best].seq) {
            extern u16 __cdecl i21_log;
            r->rax = ax;
            r->rdx = dx;
            r->ret = 0xFFFF;
            if (i21_log) {      /* the live log (trace_note): the result */
                static const char hx[] = "0123456789ABCDEF";
                char s[24];
                u16 n = 0, j;
                s[n++] = ' '; s[n++] = '-'; s[n++] = '>'; s[n++] = ' ';
                for (j = 0; j < 4; j++)
                    s[n++] = hx[(dx >> (12 - 4 * j)) & 15];
                s[n++] = ':';
                for (j = 0; j < 4; j++)
                    s[n++] = hx[(ax >> (12 - 4 * j)) & 15];
                s[n++] = '\r'; s[n++] = '\n'; s[n] = 0;
                kdbg_file(s);
                /* tracedump=1: 4 words; =N (2..64): N words, 16 a line */
                {
                    u16 nw = trace_dump > 64 ? 64 : trace_dump > 1 ? trace_dump : 4, k0;
                    if (trace_dump && tpend[best].pseg)
                        while (nw && (u32)tpend[best].poff + 2 * nw - 1 >
                               sel_lim16(tpend[best].pseg))
                            nw--;
                    for (k0 = 0; trace_dump && tpend[best].pseg && k0 < nw; k0 += 16) {
                        char t[96];
                        u16 FAR *q = MK_FP(tpend[best].pseg, tpend[best].poff);
                        u16 k, v;
                        n = 0;
                        t[n++] = ' '; t[n++] = '='; t[n++] = '>';
                        for (k = k0; k < nw && k < k0 + 16; k++) {
                            t[n++] = ' ';
                            v = q[k];
                            for (j = 0; j < 4; j++)
                                t[n++] = hx[(v >> (12 - 4 * j)) & 15];
                        }
                        t[n++] = '\r'; t[n++] = '\n'; t[n] = 0;
                        kdbg_file(t);
                    }
                }
            }
        }
        tpend[best].cs = 0;
        return ret;
    }
}

u32 __cdecl trace_note(u16 idx, u16 FAR *frame, u16 ax, u16 bx, u16 cx, u16 dx)
{
    tblock FAR *b = block_of(idx, 0);
    trrec *r = &trring[trpos];
    u16 i;
    if (trace_from[0]) {
        module FAR *m = module_of(frame[1]);
        for (i = 0; m && i < 9 && m->name[i] == trace_from[i] && trace_from[i]; i++)
            ;
        if (!m || i == 9 || m->name[i] != trace_from[i])
            return b ? b->info[idx % TB_COUNT].real : 0;
    }
    trpos = (trpos + 1) % TR_N;
    trcount++;
    if (trace_stop && trcount == trace_stop + 1)
        trace_print();          /* (the call before this one complete) */
    r->idx = idx;
    r->ip = frame[0];
    r->cs = frame[1];
    r->ax = ax;
    r->bx = bx;
    r->cx = cx;
    r->dx = dx;
    r->si = frame[-9];                  /* trace_entry's saved SI and DI */
    r->di = frame[-10];
    r->ds = frame[-11];
    /* only the words the stack segment holds (a call near the top of
       its stack faulted here: KERNEL audit, medium 14) */
    for (i = 0; i < 6; i++)
        r->arg[i] = (u32)FP_OFF(frame) + 2 * (2 + i) + 1 <= sel_lim16(FP_SEG(frame)) ?
                    frame[2 + i] : 0;
    {
        /* with [w16] int21log=1 each traced call goes to the debuglog as
           it happens (a live API log beside the INT 21h one) */
        extern u16 __cdecl i21_log;
        if (i21_log && b) {
            static const char hx[] = "0123456789ABCDEF";
            char s[200];
            u16 n = 0, k, j, v;
            const char FAR *mn = b->info[idx % TB_COUNT].mod;
            for (k = 0; mn[k] && n < 12; k++)
                s[n++] = mn[k];
            s[n++] = '.';
            v = b->info[idx % TB_COUNT].ordinal;
            for (k = 10000; k; k /= 10)
                if (v >= k || k == 1 || n && s[n - 1] != '.')
                    s[n++] = (char)('0' + (v / k) % 10);
            /* 20 argument words in the live line (a driver's ExtTextOut has
               20, its BitBlt 16) */
            for (k = 0; k < 26; k++) {
                v = k == 0 ? r->cs : k == 1 ? r->ip : k == 2 ? r->ax :
                    k == 3 ? r->bx : k == 4 ? r->cx : k == 5 ? r->dx :
                    (u32)FP_OFF(frame) + 2 * (k - 4) + 1 <= sel_lim16(FP_SEG(frame)) ?
                    frame[k - 4] : 0;
                s[n++] = (char)(k == 1 ? ':' : ' ');
                for (j = 0; j < 4; j++)
                    s[n++] = hx[(v >> (12 - 4 * j)) & 15];
            }
            {
                /* then SI, DI, DS, ES and BP as the caller had them
                   (trace_entry's saves below the frame) */
                static const char lab[5][4] = { " si", " di", " ds", " es", " bp" };
                static const signed char at[5] = { -9, -10, -11, -12, -3 };
                for (k = 0; k < 5; k++) {
                    for (j = 0; j < 3; j++)
                        s[n++] = lab[k][j];
                    s[n++] = '=';
                    v = frame[at[k]];
                    for (j = 0; j < 4; j++)
                        s[n++] = hx[(v >> (12 - 4 * j)) & 15];
                }
            }
            s[n++] = '\r';
            s[n++] = '\n';
            s[n] = 0;
            kdbg_file(s);
        }
    }
    r->ret = 0;
    if (trace_ret_on) {
        for (i = 0; i < TP_N && tpend[i].cs; i++)
            ;
        if (i < TP_N) {
            tpend[i].ss = FP_SEG(frame);
            tpend[i].slot = FP_OFF(frame);
            tpend[i].ip = frame[0];
            tpend[i].cs = frame[1];
            tpend[i].rec = (u16)(r - trring);
            /* [w16] tracedumparg=N: the far pointer N words up (0: the
               last argument's two words, a Pascal call's last) */
            tpend[i].poff = (u32)FP_OFF(frame) + 2 * (3 + trace_dump_arg) + 1 <=
                            sel_lim16(FP_SEG(frame)) ? frame[2 + trace_dump_arg] : 0;
            tpend[i].pseg = (u32)FP_OFF(frame) + 2 * (3 + trace_dump_arg) + 1 <=
                            sel_lim16(FP_SEG(frame)) ? frame[3 + trace_dump_arg] : 0;
            tpend[i].seq = r->ret = (trcount & 0x7FFF) | 1;
            frame[0] = FP_OFF((void __far *)trace_ret);
            frame[1] = FP_SEG((void __far *)trace_ret);
        }
    }
    return b ? b->info[idx % TB_COUNT].real : 0;
}

void trace_print(void)
{
    u16 i, j, k = trpos;
    if (!trcount)
        return;
    kputs("traced calls (oldest first), ");
    kputhex(trcount);
    kputs(" in all:\r\n");
    for (i = 0; i < TR_N; i++, k = (k + 1) % TR_N) {
        trrec *r = &trring[k];
        tblock FAR *b;
        if (!r->cs)
            continue;
        b = block_of(r->idx, 0);
        kputs(" ");
        if (b) {
            kputs(b->info[r->idx % TB_COUNT].mod);
            kputs(".");
            kputdec(b->info[r->idx % TB_COUNT].ordinal);
        }
        kputs(" from ");
        kputhex(r->cs);
        kputs(":");
        kputhex(r->ip);
        where(r->cs);
        kputs(" ax="); kputhex(r->ax);
        kputs(" bx="); kputhex(r->bx);
        kputs(" cx="); kputhex(r->cx);
        kputs(" dx="); kputhex(r->dx);
        kputs(" si="); kputhex(r->si);
        kputs(" di="); kputhex(r->di);
        kputs(" ds="); kputhex(r->ds);
        kputs(" args");
        for (j = 0; j < 6; j++) {
            kputs(" ");
            kputhex(r->arg[j]);
        }
        if (r->ret == 0xFFFF) {
            kputs(" -> ");
            kputhex(r->rdx);
            kputs(":");
            kputhex(r->rax);
        } else if (r->ret) {
            kputs(" (no return)");
        }
        kputs("\r\n");
    }
}

/* ---- [w16] vxdlog=1: the VxD API entries' calls (vxlog.asm) ----
   KERNEL hooks protected-mode INT 2Fh; AX=1684h's entry point comes back
   as a KERNEL thunk that writes each call to the debuglog: "VXD id
   CS:IP >" with EAX EBX ECX EDX ESI EDI EBP DS ES and the 16 bytes at
   DS:ESI and ES:EDI (when the selector reaches them), then "<" with the
   same after the call and the flags. A debugging aid for devices that
   are not w16's (Win32s's W32S.386 under Microsoft's WIN386). */
extern u32 __cdecl vx_old2f;
extern u32 __cdecl vx_real[8];
extern u16 __cdecl vx_id[8];
extern void __far vx_i2f(void);
#pragma aux vx_i2f "_*"

static char *vx_hex(char *p, u32 v, int n)
{
    static const char hx[] = "0123456789ABCDEF";
    while (n--)
        *p++ = hx[(v >> (4 * n)) & 15];
    return p;
}

static char *vx_bytes(char *p, u16 sel, u32 off)
{
    u16 k;
    *p++ = ' ';
    *p++ = '[';
    if (sel && off + 15 <= sel_lim16(sel) && off < 0x10000L)
        for (k = 0; k < 16; k++)
            p = vx_hex(p, *((const u8 FAR *)MK_FP(sel, (u16)off) + k), 2);
    *p++ = ']';
    return p;
}

void __cdecl __far vx_note(u16 slot4, u16 phase, u16 FAR *r, u16 ip, u16 cs)
{
    /* r: ES, DS, EDI, ESI, EBP, ESP, EBX, EDX, ECX, EAX (dwords), FLAGS */
    const u32 FAR *d = (const u32 FAR *)(r + 2);
    static const u8 order[] = { 7, 4, 6, 5, 1, 0, 2 };   /* EAX EBX ECX EDX ESI EDI EBP */
    char s[200], *p = s;
    u16 k;
    *p++ = 'V'; *p++ = 'X'; *p++ = 'D'; *p++ = ' ';
    p = vx_hex(p, vx_id[slot4 / 4 & 7], 4);
    *p++ = ' ';
    p = vx_hex(p, cs, 4);
    *p++ = ':';
    p = vx_hex(p, ip, 4);
    *p++ = ' ';
    *p++ = phase ? '<' : '>';
    for (k = 0; k < 7; k++) {
        *p++ = ' ';
        p = vx_hex(p, d[order[k]], 8);
    }
    *p++ = ' ';
    p = vx_hex(p, r[1], 4);
    *p++ = ' ';
    p = vx_hex(p, r[0], 4);
    if (phase) {
        *p++ = ' ';
        p = vx_hex(p, r[2 + 16], 4);
    }
    p = vx_bytes(p, r[1], d[1]);
    p = vx_bytes(p, r[0], d[0]);
    *p++ = '\r';
    *p++ = '\n';
    *p = 0;
    kdbg_file(s);
}

/* install the INT 2Fh hook (winboot.c, [w16] vxdlog=1) */
void vx_hook(void)
{
    regs16 r;
    r.ds = r.es = 0;
    r.ax = 0x0204;
    r.bx = 0x2F;
    if (dpmi31(&r))
        return;
    vx_old2f = ((u32)r.cx << 16) | r.dx;
    r.ax = 0x0205;
    r.bx = 0x2F;
    r.cx = FP_SEG((void __far *)vx_i2f);
    r.dx = FP_OFF((void __far *)vx_i2f);
    dpmi31(&r);
}
