/**
 * @file fault.c
 * @brief w16 Dr. Watson: what the failing instruction did wrong, and how a program goes on behind it.
 */
#include "drwatson.h"

char problem[48];

/** @brief Copies n bytes at sel:off. @return FALSE: cannot be read (to is zeroes from there on) */
BOOL load(WORD sel, DWORD off, BYTE *to, int n)
{
    WORD a = rights(sel);
    DWORD last = limit(sel);
    int i;
    BOOL ok = a && (sel & 0xFFFC) && (a & 0x90) == 0x90 && (a & 0x0A) != 0x08;
    for (i = 0; i < n; i++) {
        if (ok && ((a & 0x0C) == 0x04 ? off + i <= last : off + i > last))
            ok = FALSE;                 /* (0Ch, 04h: data that grows down) */
        if (off + i > 0xFFFF)
            ok = FALSE;
        to[i] = ok ? *(BYTE FAR *)MAKELP(sel, (WORD)(off + i)) : 0;
    }
    return ok;
}

static DWORD general(int n, BOOL wide)
{
    static REG *const in_order[] = { &r.ax, &r.cx, &r.dx, &r.bx, &r.sp, &r.bp, &r.si, &r.di };
    return wide ? in_order[n]->l : in_order[n]->w;
}

static WORD segment_register(int n)
{
    switch (n) {
    case SEG_ES: return r.es;
    case SEG_CS: return r.cs;
    case SEG_SS: return r.ss;
    case SEG_FS: return r.fs;
    case SEG_GS: return r.gs;
    }
    return r.ds;
}

/** @brief Where the memory operand is. */
static DWORD operand(const struct insn *n, BYTE at, WORD *sel)
{
    DWORD o = 0;
    int seg = SEG_DS;
    switch (at) {
    case AT_DIRECT: o = n->disp; break;
    case AT_SI: o = n->wide ? r.si.l : r.si.w; break;
    case AT_DI:
        *sel = r.es;                    /* (no prefix changes that) */
        return n->wide ? r.di.l : r.di.w;
    case AT_XLAT: o = (r.bx.w + (r.ax.w & 0xFF)) & 0xFFFF; break;
    case AT_RM16: {
        static REG *const base[] = { &r.bx, &r.bx, &r.bp, &r.bp, &r.si, &r.di, &r.bp, &r.bx };
        static REG *const index[] = { &r.si, &r.di, &r.si, &r.di };
        if (n->mod || n->rm != 6) {
            o = base[n->rm]->w;
            if (n->rm < 4)
                o += index[n->rm]->w;
            if (base[n->rm] == &r.bp)
                seg = SEG_SS;
        }
        o = (o + n->disp) & 0xFFFF;
        break;
    }
    case AT_RM32: {
        int b = n->rm == 4 ? n->sib & 7 : n->rm, x = n->sib >> 3 & 7;
        if (n->mod || b != 5) {
            o = general(b, TRUE);
            if (b == 4 || b == 5)
                seg = SEG_SS;
        }
        if (n->rm == 4 && x != 4)
            o += general(x, TRUE) << (n->sib >> 6);
        o += n->disp;
        break;
    }
    }
    *sel = segment_register(n->seg != SEG_NONE ? n->seg : seg);
    return o;
}

/** @brief Whether an access is allowed. @return why not, or NULL */
static const char *denied(WORD sel, DWORD off, UINT size, BOOL writes)
{
    WORD a = rights(sel);
    DWORD end = off + size - 1, last = limit(sel);
    if (!(sel & 0xFFFC))
        return "Null Selector";
    if (!a || !(a & 0x10))
        return "Invalid Selector";
    if (!(a & 0x80))
        return "Segment Not Present";
    if ((a & 0x0C) == 0x04 ? off <= last || end > (a & 0x4000 ? 0xFFFFFFFF : 0xFFFF) : end > last || end < off)
        return "Exceed Segment Bounds";
    if (a & 0x08) {
        if (writes)
            return "Code Segment";
        return a & 0x02 ? NULL : "Execute-Only Segment";
    }
    return writes && !(a & 0x02) ? "Read-Only Segment" : NULL;
}

/** @brief Says into problem what was wrong with n, the instruction at r.cs:r.ip. */
void explain(struct insn *n)
{
    static const char *const how[] = { "NOP", "Read", "Write", "RMW", "Read" };
    BOOL second = FALSE;
    const char *why = NULL;
    WORD sel;
    DWORD off;
    BYTE code[16];
    load(r.cs, r.ip, code, sizeof code);
    disasm(code, r.ip, (rights(r.cs) & 0x4000) != 0, n);
    if (trap_number == 0) {
        lstrcpy(problem, "Divide by 0");
        return;
    }
    if (trap_number == 6) {
        lstrcpy(problem, "Invalid Opcode");
        return;
    }
    if (n->at != AT_NONE && n->access != AC_NOP) {
        off = operand(n, n->at, &sel);
        why = denied(sel, off, n->size, n->access == AC_WRITE || n->access == AC_RMW);
        if (!why && n->string && (n->access == AC_MOVS || (n->at == AT_SI && n->text[0] == 'c'))) {
            off = operand(n, AT_DI, &sel);              /* movs, cmps: the other one */
            why = denied(sel, off, n->size, n->access == AC_MOVS);
            second = n->access == AC_MOVS;
        }
    }
    if (why)
        wsprintf(problem, "%s (%s)", (LPSTR)why, (LPSTR)(second ? "Write" : how[n->access]));
    else
        lstrcpy(problem, "Unknown");
}

static BOOL starts(const struct insn *n, const char *s)
{
    int i;
    for (i = 0; s[i]; i++)
        if (n->text[i] != s[i])
            return FALSE;
    return TRUE;
}

/** @brief Whether there is something behind the instruction: not behind one that goes elsewhere. */
BOOL can_go_on(const struct insn *n)
{
    return trap_number != 6 && !starts(n, "ret") && !starts(n, "iret") && !starts(n, "jmp") && !starts(n, "call")
        && !starts(n, "?") && !(rights(r.cs) & 0x4000);
}

static void valid_or_none(WORD *sel)
{
    WORD a = rights(*sel);
    if (!(*sel & 0xFFFC) || (a & 0x90) != 0x90 || (a & 0x0A) == 0x08)
        *sel = 0;
}

/** @brief Changes r to what it would be had the instruction been carried out, but for its result. */
void go_on(const struct insn *n)
{
    r.ip += n->len;
    if (n->pops || starts(n, "pop\t"))
        r.sp.w += 2;
    else if (starts(n, "push\t"))
        r.sp.w -= 2;
    if (n->string) {
        UINT by = n->size;
        if (n->rep) {
            by *= r.cx.w;
            r.cx.w = 0;
        }
        if (r.fl.w & 0x400)             /* (downwards) */
            by = 0 - by;
        if (n->at == AT_SI)
            r.si.w += by;
        if (n->at == AT_DI || n->access == AC_MOVS || n->text[0] == 'c' || starts(n, "repe") || starts(n, "repne"))
            r.di.w += by;
    }
    valid_or_none(&r.ds);
    valid_or_none(&r.es);
    if (is386) {
        valid_or_none(&r.fs);
        valid_or_none(&r.gs);
    }
}
