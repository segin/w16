/**
 * @file text.c
 * @brief PROTMAN.DOS: bytes and names. The functions run on others' stacks: no near address of anything on it.
 */
#include "protman.h"

void copy(void far *to, const void far *from, u16 n) { u8 far *a = to; const u8 far *b = from; while (n--) *a++ = *b++; }
void clear(void far *p, u16 n) { u8 far *a = p; while (n--) *a++ = 0; }
u8 upper_case(u8 c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

int same_name(const char far *a, const char far *b)
{
    int i;
    for (i = 0; i < 16; i++) {
        if (upper_case(a[i]) != upper_case(b[i])) return 0;
        if (!a[i]) return 1;
    }
    return 1;
}
