/**
 * @file disasm.h
 * @brief w16 Dr. Watson: one instruction as text, and what it does with memory. No Windows in it (tests/host/dwdis.c).
 */
#ifndef DW_DISASM_H
#define DW_DISASM_H

#ifdef DW_HOST
#include <stdint.h>
typedef uint8_t DW_BYTE;
typedef uint16_t DW_WORD;
typedef uint32_t DW_LONG;
#define DW_FAR
#else
typedef unsigned char DW_BYTE;
typedef unsigned short DW_WORD;
typedef unsigned long DW_LONG;
#define DW_FAR __far
#endif

enum access { AC_NOP, AC_READ, AC_WRITE, AC_RMW, AC_MOVS };
enum { SEG_ES, SEG_CS, SEG_SS, SEG_DS, SEG_FS, SEG_GS, SEG_NONE };
/* where the memory operand is */
enum { AT_NONE, AT_RM16, AT_RM32, AT_DIRECT, AT_SI, AT_DI, AT_XLAT };

struct insn {
    DW_BYTE len;
    char bytes[48];             /* as fetched: " 26 a1 0010" */
    char text[72];              /* mnemonic, TAB, operands */
    DW_BYTE access;             /* what it does with its memory operand */
    DW_BYTE at;                 /* where that is: AT_ */
    DW_BYTE seg;                /* the prefix, or SEG_NONE */
    DW_BYTE mod, rm, sib;
    DW_LONG disp;
    DW_BYTE size;               /* bytes it moves */
    DW_BYTE wide;               /* its offsets have 32 bits */
    DW_BYTE string, rep;        /* it goes on by SI, DI; it is repeated */
    DW_BYTE pops;               /* what it would have taken off the stack: a selector popped */
};

/**
 * @brief Decodes the instruction at code.
 * @param ip its offset, for jumps
 * @param big a 32-bit code segment
 */
void disasm(const DW_BYTE DW_FAR *code, DW_LONG ip, int big, struct insn *o);

#endif
