/**
 * @file disasm.c
 * @brief w16 Dr. Watson: the disassembler, 8086 to 486.
 *
 * Written as Windows 3.1's Dr. Watson writes: hexadecimal without a mark, a TAB after the mnemonic, displacements
 * without a sign, words and dwords among the bytes as they were fetched. Where that one decodes wrongly this one does
 * not (tests/scripts/dwdis.tsv has both): xlat, int 80, aam 10, cmpxchg, 66h and 67h before calls, CR4, an index
 * without a base, the length of FE /2.
 */
#include "disasm.h"

static const DW_BYTE DW_FAR *code;
static int pos;
static struct insn *in;
static char *b, *t;
static int op32, ad32;

static const char regs8[] = "al\0cl\0dl\0bl\0ah\0ch\0dh\0bh";
static const char regs16[] = "ax\0cx\0dx\0bx\0sp\0bp\0si\0di";
static const char segs[] = "es\0cs\0ss\0ds\0fs\0gs\0?\0\0?\0";
static const char alu[] = "add\0or\0\0adc\0sbb\0and\0sub\0xor\0cmp";
static const char shifts[] = "rol\0ror\0rcl\0rcr\0shl\0shr\0shl\0sar";
static const char cc[] = "o\0\0no\0b\0\0ae\0z\0\0nz\0be\0a\0\0s\0\0ns\0p\0\0np\0l\0\0ge\0le\0g\0";
static const char mem16[] = "bx+si\0bx+di\0bp+si\0bp+di\0si\0\0\0\0di\0\0\0\0bp\0\0\0\0bx\0\0\0";
static const char hexs[] = "0123456789abcdef";

static void put(const char *s) { while (*s) *t++ = *s++; }

static char *hex(char *p, DW_LONG v, int digits)
{
    while (digits--)
        *p++ = hexs[(int)(v >> (4 * digits)) & 15];
    return p;
}

static void num(DW_LONG v, int digits) { t = hex(t, v, digits); }

static DW_LONG fetch(int n)
{
    DW_LONG v = 0;
    int i;
    for (i = 0; i < n; i++)
        v |= (DW_LONG)code[pos + i] << (8 * i);
    pos += n;
    if (b < in->bytes + sizeof in->bytes - 10) {
        *b++ = ' ';
        b = hex(b, v, 2 * n);
    }
    return v;
}

static void name(const char *s) { put(s); *t++ = '\t'; }
static void comma(void) { *t++ = ','; *t++ = ' '; }

static void reg(int r, int size)
{
    if (size == 4)
        *t++ = 'e';
    put((size == 1 ? regs8 : regs16) + 3 * r);
}

static int opsize(void) { return op32 ? 4 : 2; }
static void imm(int n) { num(fetch(n), 2 * n); }

/** @brief The memory operand's text. @param ptr its size is said */
static void memory(int size, int ptr)
{
    int mod = in->mod, rm = in->rm, any = 0, dn = 0;
    if (ptr)
        put(size == 1 ? "byte ptr " : size == 4 ? "dword ptr " : "word ptr ");
    if (in->seg != SEG_NONE) {
        put(segs + 3 * in->seg);
        *t++ = ':';
    }
    *t++ = '[';
    if (ad32) {
        int base = rm;
        in->at = AT_RM32;
        if (rm == 4) {
            in->sib = (DW_BYTE)fetch(1);
            base = in->sib & 7;
        }
        if (mod == 0 && base == 5)
            dn = 4;
        else {
            reg(base, 4);
            any = 1;
        }
        if (rm == 4 && (in->sib >> 3 & 7) != 4) {
            if (any)
                *t++ = '+';
            reg(in->sib >> 3 & 7, 4);
            *t++ = '*';
            *t++ = (char)('0' + (1 << (in->sib >> 6)));
            any = 1;
        }
    } else {
        in->at = AT_RM16;
        if (mod == 0 && rm == 6)
            dn = 2;
        else {
            put(mem16 + 6 * rm);
            any = 1;
        }
    }
    if (mod == 1)
        dn = 1;
    else if (mod == 2)
        dn = ad32 ? 4 : 2;
    if (dn) {
        in->disp = fetch(dn);
        if (any)
            *t++ = '+';
        num(in->disp, 2 * dn);
        if (dn == 1 && in->disp & 0x80)
            in->disp |= 0xFFFFFF00;
    }
    *t++ = ']';
}

static int modreg;              /* the register field of the byte after the opcode */

static void modrm(void)
{
    DW_BYTE m = (DW_BYTE)fetch(1);
    in->mod = m >> 6;
    in->rm = m & 7;
    modreg = m >> 3 & 7;
}

/** @brief The operand by mod and r/m. */
static void ea(int size, int ptr, int access)
{
    if (in->mod == 3) {
        reg(in->rm, size);
        return;
    }
    in->size = (DW_BYTE)size;
    in->access = (DW_BYTE)access;
    memory(size, ptr);
}

static void ea_reg(int size, int access) { ea(size, 0, access); comma(); reg(modreg, size); }
static void reg_ea(int size, int access) { reg(modreg, size); comma(); ea(size, 0, access); }

/** @brief A jump's target. */
static void target(DW_LONG ip, int n)
{
    DW_LONG d = fetch(n);
    if (n == 1) {
        put("short ");
        if (d & 0x80)
            d |= 0xFFFFFF00;
    } else if (n == 2)
        put("near ");
    d += ip + pos;
    if (n == 4)
        num(d, 8);
    else
        num(d & 0xFFFF, 4);
}

static void unknown(const char *what, int op)
{
    put("?Unknown ");
    put(what);
    num(op, 2);
}

/** @brief movs and its like. */
static void string(const char *s, int size, int at, int access)
{
    put(s);
    *t++ = size == 1 ? 'b' : size == 2 ? 'w' : 'd';
    in->string = 1;
    in->size = (DW_BYTE)size;
    in->at = (DW_BYTE)at;
    in->access = (DW_BYTE)access;
}

static void two(DW_LONG ip)
{
    static const char g0[] = "sldt\0str\0\0lldt\0ltr\0\0verr\0verw\0?\0\0\0\0?\0\0\0";
    static const char g1[] = "sgdt\0\0\0sidt\0\0\0lgdt\0\0\0lidt\0\0\0smsw\0\0\0?\0\0\0\0\0\0lmsw\0\0\0invlpg";
    static const char bits[] = "bt\0\0bts\0btr\0btc";
    int op = (int)fetch(1), z = opsize();
    if (op >= 0x80 && op <= 0x8F) {
        *t++ = 'j';
        name(cc + 3 * (op & 15));
        target(ip, z);
        return;
    }
    if (op >= 0x90 && op <= 0x9F) {
        put("set");
        name(cc + 3 * (op & 15));
        modrm();
        ea(1, 1, AC_WRITE);
        return;
    }
    if (op >= 0xC8 && op <= 0xCF) {
        name("bswap");
        reg(op & 7, 4);
        return;
    }
    switch (op) {
    case 0x00:
        modrm();
        name(g0 + 5 * modreg);
        ea(2, 1, modreg < 2 ? AC_WRITE : AC_READ);
        return;
    case 0x01:
        modrm();
        name(g1 + 7 * modreg);
        ea(2, 1, modreg < 2 || modreg == 4 ? AC_WRITE : modreg == 7 ? AC_NOP : AC_READ);
        return;
    case 0x02: case 0x03:
        name(op == 2 ? "lar" : "lsl");
        modrm();
        reg(modreg, z); comma(); ea(z, 1, AC_READ);
        return;
    case 0x06: put("clts"); return;
    case 0x08: put("invd"); return;
    case 0x09: put("wbinvd"); return;
    case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x26: {
        const char *kind = op == 0x24 || op == 0x26 ? "tr" : op & 1 ? "dr" : "cr";
        modrm();
        if (kind[0] == 'c' && (modreg == 1 || modreg > 4)) {
            put("Illegal reg");
            return;
        }
        name("mov");
        if (op & 2 && op != 0x24 && op != 0x20) {
            put(kind); *t++ = (char)('0' + modreg); comma(); reg(in->rm, 4);
        } else {
            reg(in->rm, 4); comma(); put(kind); *t++ = (char)('0' + modreg);
        }
        return;
    }
    case 0xA0: case 0xA8: name("push"); put(op == 0xA0 ? "fs" : "gs"); return;
    case 0xA1: case 0xA9: name("pop"); put(op == 0xA1 ? "fs" : "gs"); in->pops = 1; return;
    case 0xA2: put("cpuid"); return;
    case 0xA3: case 0xAB: case 0xB3: case 0xBB:
        name(bits + 4 * (op >> 3 & 3));
        modrm();
        ea_reg(z, op == 0xA3 ? AC_READ : AC_RMW);
        return;
    case 0xBA:
        modrm();
        name(modreg < 4 ? "?" : bits + 4 * (modreg & 3));
        ea(z, 1, modreg == 4 ? AC_READ : AC_RMW); comma(); imm(1);
        return;
    case 0xA4: case 0xA5: case 0xAC: case 0xAD:
        name(op < 0xA8 ? "shld" : "shrd");
        modrm();
        ea_reg(z, AC_RMW); comma();
        if (op & 1) put("cl"); else imm(1);
        return;
    case 0xAF: name("imul"); modrm(); reg_ea(z, AC_READ); return;
    case 0xB0: case 0xB1: name("cmpxchg"); modrm(); ea_reg(op & 1 ? z : 1, AC_RMW); return;
    case 0xC0: case 0xC1: name("xadd"); modrm(); ea_reg(op & 1 ? z : 1, AC_RMW); return;
    case 0xB2: case 0xB4: case 0xB5:
        name(op == 0xB2 ? "lss" : op == 0xB4 ? "lfs" : "lgs");
        modrm();
        reg_ea(z, AC_READ);
        in->size = (DW_BYTE)(z + 2);
        return;
    case 0xB6: case 0xB7: case 0xBE: case 0xBF:
        name(op < 0xB8 ? "movzx" : "movsx");
        modrm();
        reg(modreg, z); comma(); ea(op & 1 ? 2 : 1, 1, AC_READ);
        return;
    case 0xBC: case 0xBD: name(op & 1 ? "bsr" : "bsf"); modrm(); reg_ea(z, AC_READ); return;
    }
    unknown("0f ", op);
}

static void one(int op, DW_LONG ip)
{
    static const char x6[] = "pusha\0popa\0\0bound\0arpl";
    static const char strs[] = "movs\0cmps\0?\0\0\0\0?\0\0\0\0lods\0scas\0?\0\0\0\0stos";
    static const char grp3[] = "test\0?\0\0\0\0not\0\0neg\0\0mul\0\0imul\0div\0\0idiv";
    static const char grp5[] = "inc\0\0\0dec\0\0\0call\0\0callf\0jmp\0\0\0jmpf\0\0push\0\0?";
    static const char flags[] = "clc\0stc\0cli\0sti\0cld\0std";
    static const char bcd[] = "daa\0das\0aaa\0aas";
    static const char loops[] = "loopne\0loope\0\0loop\0\0\0jcxz";
    int z = opsize(), s = op & 1 ? z : 1, r = op & 7;
    if (op < 0x40) {
        if (r >= 6) {
            if (op >= 0x20)
                put(bcd + 4 * (op >> 3 & 3));
            else {
                name(op & 1 ? "pop" : "push");
                put(segs + 3 * (op >> 3));
                in->pops = (DW_BYTE)(op & 1);
            }
            return;
        }
        name(alu + 4 * (op >> 3));
        if (r >= 4) {
            reg(0, s); comma(); imm(s);
        } else {
            modrm();
            if (r < 2)
                ea_reg(s, op >= 0x38 ? AC_READ : AC_RMW);
            else
                reg_ea(s, AC_READ);
        }
        return;
    }
    if (op < 0x60) {
        name(op < 0x48 ? "inc" : op < 0x50 ? "dec" : op < 0x58 ? "push" : "pop");
        reg(r, z);
        return;
    }
    if (op >= 0x70 && op < 0x80) {
        *t++ = 'j';
        name(cc + 3 * (op & 15));
        target(ip, 1);
        return;
    }
    if (op >= 0x91 && op <= 0x97) {
        name("xchg");
        reg(0, z); comma(); reg(r, z);
        return;
    }
    if (op >= 0xB0 && op < 0xC0) {
        name("mov");
        s = op >= 0xB8 ? z : 1;
        reg(r, s); comma(); imm(s);
        return;
    }
    if (op >= 0xD8 && op < 0xE0) {      /* (the coprocessor's are not told apart) */
        name("float");
        modrm();
        if (in->mod == 3) {
            put("st("); *t++ = (char)('0' + in->rm); *t++ = ')';
        } else
            ea(z, 1, (op & 1) && (modreg == 2 || modreg == 3 || modreg >= 6) ? AC_WRITE : AC_READ);
        return;
    }
    switch (op) {
    case 0x60: case 0x61:
        put(x6 + 6 * r);
        if (op32) *t++ = 'd';
        return;
    case 0x62: name("bound"); modrm(); reg_ea(z, AC_READ); return;
    case 0x63: name("arpl"); modrm(); ea_reg(2, AC_RMW); return;
    case 0x68: name("push"); imm(z); return;
    case 0x6A: {
        DW_LONG v = fetch(1);
        name("push");
        if (v & 0x80)
            num(v | 0xFFFFFF00, 2 * z);
        else
            num(v, 2);
        return;
    }
    case 0x69: case 0x6B:
        name("imul");
        modrm();
        reg_ea(z, AC_READ); comma(); imm(op == 0x69 ? z : 1);
        return;
    case 0x6C: case 0x6D: string("ins", s, AT_DI, AC_WRITE); return;
    case 0x6E: case 0x6F: string("outs", s, AT_SI, AC_READ); return;
    case 0x80: case 0x81: case 0x82: case 0x83:
        modrm();
        name(alu + 4 * modreg);
        ea(s, 1, modreg == 7 ? AC_READ : AC_RMW); comma(); imm(op == 0x81 ? z : 1);
        return;
    case 0x84: case 0x85: name("test"); modrm(); reg_ea(s, AC_READ); return;
    case 0x86: case 0x87: name("xchg"); modrm(); reg_ea(s, AC_RMW); return;
    case 0x88: case 0x89: name("mov"); modrm(); ea_reg(s, AC_WRITE); return;
    case 0x8A: case 0x8B: name("mov"); modrm(); reg_ea(s, AC_READ); return;
    case 0x8C: name("mov"); modrm(); ea(2, 0, AC_WRITE); comma(); put(segs + 3 * modreg); return;
    case 0x8E: name("mov"); modrm(); put(segs + 3 * modreg); comma(); ea(2, 0, AC_READ); return;
    case 0x8D: name("lea"); modrm(); reg_ea(z, AC_NOP); return;
    case 0x8F: name("pop"); modrm(); ea(z, 1, AC_WRITE); return;
    case 0x90: put("nop"); return;
    case 0x98: put(op32 ? "cwde" : "cbw"); return;
    case 0x99: put(op32 ? "cdq" : "cwd"); return;
    case 0x9A: case 0xEA: {
        DW_LONG off = fetch(z);
        name(op == 0x9A ? "callf" : "jmpf");
        num(fetch(2), 4); *t++ = ':'; num(off, 2 * z);
        return;
    }
    case 0x9B: put("wait"); return;
    case 0x9C: put(op32 ? "pushfd" : "pushf"); return;
    case 0x9D: put(op32 ? "popfd" : "popf"); return;
    case 0x9E: put("sahf"); return;
    case 0x9F: put("lahf"); return;
    case 0xA0: case 0xA1: case 0xA2: case 0xA3:
        name("mov");
        if (op < 0xA2) { reg(0, s); comma(); }
        *t++ = '[';
        if (in->seg != SEG_NONE) { put(segs + 3 * in->seg); *t++ = ':'; }
        in->disp = fetch(ad32 ? 4 : 2);
        num(in->disp, ad32 ? 8 : 4);
        *t++ = ']';
        if (op >= 0xA2) { comma(); reg(0, s); }
        in->at = AT_DIRECT;
        in->size = (DW_BYTE)s;
        in->access = op < 0xA2 ? AC_READ : AC_WRITE;
        return;
    case 0xA8: case 0xA9: name("test"); reg(0, s); comma(); imm(s); return;
    case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xAA: case 0xAB: case 0xAC: case 0xAD: case 0xAE: case 0xAF:
        string(strs + 5 * ((op >> 1 & 7) ^ 2), s, op >= 0xAA && op != 0xAC && op != 0xAD ? AT_DI : AT_SI,
               op < 0xA6 ? AC_MOVS : op == 0xAA || op == 0xAB ? AC_WRITE : AC_READ);
        return;
    case 0xC0: case 0xC1: case 0xD0: case 0xD1: case 0xD2: case 0xD3:
        modrm();
        name(shifts + 4 * modreg);
        ea(s, 1, AC_RMW); comma();
        if (op < 0xD0) imm(1);
        else put(op < 0xD2 ? "1" : "cl");
        return;
    case 0xC2: name("retn"); imm(2); return;
    case 0xC3: put("retn"); return;
    case 0xCA: name("retf"); imm(2); return;
    case 0xCB: put("retf"); return;
    case 0xC4: case 0xC5:
        name(op == 0xC4 ? "les" : "lds");
        modrm();
        reg_ea(z, AC_READ);
        in->size = (DW_BYTE)(z + 2);
        return;
    case 0xC6: case 0xC7: name("mov"); modrm(); ea(s, 1, AC_WRITE); comma(); imm(s); return;
    case 0xC8: name("enter"); imm(2); comma(); imm(1); return;
    case 0xC9: put("leave"); return;
    case 0xCC: name("int"); *t++ = '3'; return;
    case 0xCD: name("int"); imm(1); return;
    case 0xCE: put("into"); return;
    case 0xCF: put(op32 ? "iretd" : "iret"); return;
    case 0xD4: case 0xD5: {
        DW_LONG v = fetch(1);
        put(op == 0xD4 ? "aam" : "aad");
        if (v != 10) { *t++ = '\t'; num(v, 2); }
        return;
    }
    case 0xD7:
        put("xlat");
        in->at = AT_XLAT;
        in->size = 1;
        in->access = AC_READ;
        return;
    case 0xE0: case 0xE1: case 0xE2: case 0xE3:
        name(op == 0xE3 && ad32 ? "jecxz" : loops + 7 * r);
        target(ip, 1);
        return;
    case 0xE4: case 0xE5: name("in"); reg(0, s); comma(); imm(1); return;
    case 0xE6: case 0xE7: name("out"); imm(1); comma(); reg(0, s); return;
    case 0xE8: name("call"); target(ip, z); return;
    case 0xE9: name("jmp"); target(ip, z); return;
    case 0xEB: name("jmp"); target(ip, 1); return;
    case 0xEC: case 0xED: name("in"); reg(0, s); comma(); put("dx"); return;
    case 0xEE: case 0xEF: name("out"); put("dx"); comma(); reg(0, s); return;
    case 0xF0: put("lock"); return;     /* (on its own) */
    case 0xF4: put("hlt"); return;
    case 0xF5: put("cmc"); return;
    case 0xF6: case 0xF7:
        modrm();
        name(grp3 + 5 * modreg);
        ea(s, 1, modreg == 2 || modreg == 3 ? AC_RMW : AC_READ);
        if (modreg < 2) { comma(); imm(s); }
        return;
    case 0xF8: case 0xF9: case 0xFA: case 0xFB: case 0xFC: case 0xFD: put(flags + 4 * r); return;
    case 0xFE:
        modrm();
        if (modreg > 1) {               /* (its operand belongs to it all the same) */
            char *was = t;
            ea(1, 1, AC_NOP);
            in->at = AT_NONE;
            t = was;
            put("?");
            return;
        }
        name(modreg ? "dec" : "inc");
        ea(1, 1, AC_RMW);
        return;
    case 0xFF:
        modrm();
        name(grp5 + 6 * modreg);
        ea(z, 1, modreg < 2 ? AC_RMW : AC_READ);
        if (modreg == 3 || modreg == 5)
            in->size = (DW_BYTE)(z + 2);
        return;
    }
    unknown("opcode ", op);
}

void disasm(const DW_BYTE DW_FAR *at, DW_LONG ip, int big, struct insn *o)
{
    int op, more, rep = 0;
    char *p;
    code = at;
    in = o;
    pos = 0;
    for (p = (char *)o; p < (char *)(o + 1); p++)
        *p = 0;
    b = o->bytes;
    t = o->text;
    o->seg = SEG_NONE;
    op32 = ad32 = big;
    do {
        op = (int)fetch(1);
        more = pos < 12;
        switch (op) {
        case 0x26: case 0x2E: case 0x36: case 0x3E: o->seg = (DW_BYTE)(op >> 3 & 3); break;
        case 0x64: o->seg = SEG_FS; break;
        case 0x65: o->seg = SEG_GS; break;
        case 0x66: op32 = !big; break;
        case 0x67: ad32 = !big; break;
        case 0xF2: case 0xF3: rep = op; break;
        default: more = 0;
        }
    } while (more);
    if (rep) {
        int compares = (op & 0xF6) == 0xA6;     /* A6, A7, AE, AF: until, or while, equal */
        name(!compares ? "rep" : rep == 0xF2 ? "repne" : "repe");
        o->rep = 1;
    }
    if (op == 0x0F)
        two(ip);
    else
        one(op, ip);
    o->wide = (DW_BYTE)ad32;
    o->len = (DW_BYTE)pos;
    *b = *t = 0;
}
