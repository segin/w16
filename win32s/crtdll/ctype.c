/*
 * ctype.c - w16's CRTDLL: the character classes. _ctype (exported: 257
 * shorts, the first for EOF) as 3.1's Win32s's CRTDLL has it in the C
 * locale (W32CRT): ASCII's classes, 7Fh a control character, 80h-FFh
 * nothing; _pctype_dll points at _ctype + 1. The is* functions and
 * toupper and tolower as its; the wide forms (isw*, towupper) for the
 * first 256 characters by the same table, the rest of no class. _mbctype
 * (exported: 257 bytes) the code page's lead bytes (_ismbblead), none on
 * a single-byte code page.
 */
#include "crt.h"

unsigned short crt_ctype[257];
BYTE crt_mbctype[257];
extern unsigned short *crt_pctype_dll;
extern int crt_mb_cur_max_dll;
unsigned int crt_mbcodepage;

void crt_initctype(void)
{
    int c;
    CPINFO_ cp;
    for (c = 0; c < 256; c++) {
        unsigned short v = 0;
        if (c < 0x20 || c == 0x7F)
            v = _CONTROL;
        if ((c >= 9 && c <= 13))
            v |= _SPACE;
        if (c == ' ')
            v = _SPACE | _BLANK;
        else if (c >= '0' && c <= '9')
            v = _DIGIT | _HEX;
        else if (c >= 'A' && c <= 'Z')
            v = _UPPER | (c <= 'F' ? _HEX : 0);
        else if (c >= 'a' && c <= 'z')
            v = _LOWER | (c <= 'f' ? _HEX : 0);
        else if (c > ' ' && c < 0x7F)
            v = _PUNCT;
        crt_ctype[c + 1] = v;
    }
    crt_pctype_dll = crt_ctype + 1;
    /* the code page's lead bytes */
    crt_mbcodepage = GetACP();
    if (GetCPInfo(crt_mbcodepage, &cp) && cp.MaxCharSize > 1) {
        int i;
        crt_mb_cur_max_dll = (int)cp.MaxCharSize;
        for (i = 0; i < 12 && (cp.LeadByte[i] || cp.LeadByte[i + 1]); i += 2) {
            for (c = cp.LeadByte[i]; c <= cp.LeadByte[i + 1]; c++)
                crt_mbctype[c + 1] |= 0x04;     /* _M1: a lead byte */
            if (!cp.LeadByte[i])
                break;
        }
        for (c = 0x40; c < 0xFD; c++)
            if (c != 0x7F)
                crt_mbctype[c + 1] |= 0x08;     /* _M2: a trail byte (UNVERIFIED for other code pages) */
    }
}

#define CT(c) ((unsigned)(c) + 1 < 257 ? crt_ctype[(unsigned)(c) + 1] : 0)

int __cdecl _isctype(int c, int mask)
{
    if (c < -1 || c > 255)
        return 0;
    return CT(c) & mask;
}

int __cdecl isalpha(int c) { return _isctype(c, _ALPHA); }
int __cdecl isupper(int c) { return _isctype(c, _UPPER); }
int __cdecl islower(int c) { return _isctype(c, _LOWER); }
int __cdecl isdigit(int c) { return _isctype(c, _DIGIT); }
int __cdecl isxdigit(int c) { return _isctype(c, _HEX); }
int __cdecl isspace(int c) { return _isctype(c, _SPACE); }
int __cdecl ispunct(int c) { return _isctype(c, _PUNCT); }
int __cdecl isalnum(int c) { return _isctype(c, _ALPHA | _DIGIT); }
int __cdecl isprint(int c) { return _isctype(c, _BLANK | _PUNCT | _ALPHA | _DIGIT); }
int __cdecl isgraph(int c) { return _isctype(c, _PUNCT | _ALPHA | _DIGIT); }
int __cdecl iscntrl(int c) { return _isctype(c, _CONTROL); }
int __cdecl __isascii(int c) { return (unsigned)c < 0x80; }
int __cdecl __toascii(int c) { return c & 0x7F; }
int __cdecl __iscsymf(int c) { return isalpha(c) || c == '_'; }
int __cdecl __iscsym(int c) { return isalnum(c) || c == '_'; }

int __cdecl toupper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

int __cdecl tolower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

int __cdecl _toupper(int c)
{
    return c - 'a' + 'A';
}

int __cdecl _tolower(int c)
{
    return c - 'A' + 'a';
}

/* ---- wide ---- */

int __cdecl iswctype(wint_t c, unsigned short mask)
{
    return c < 256 ? crt_ctype[c + 1] & mask : 0;
}

int __cdecl is_wctype(wint_t c, unsigned short mask) { return iswctype(c, mask); }
int __cdecl iswalpha(wint_t c) { return iswctype(c, _ALPHA); }
int __cdecl iswupper(wint_t c) { return iswctype(c, _UPPER); }
int __cdecl iswlower(wint_t c) { return iswctype(c, _LOWER); }
int __cdecl iswdigit(wint_t c) { return iswctype(c, _DIGIT); }
int __cdecl iswxdigit(wint_t c) { return iswctype(c, _HEX); }
int __cdecl iswspace(wint_t c) { return iswctype(c, _SPACE); }
int __cdecl iswpunct(wint_t c) { return iswctype(c, _PUNCT); }
int __cdecl iswalnum(wint_t c) { return iswctype(c, _ALPHA | _DIGIT); }
int __cdecl iswprint(wint_t c) { return iswctype(c, _BLANK | _PUNCT | _ALPHA | _DIGIT); }
int __cdecl iswgraph(wint_t c) { return iswctype(c, _PUNCT | _ALPHA | _DIGIT); }
int __cdecl iswcntrl(wint_t c) { return iswctype(c, _CONTROL); }
int __cdecl iswascii(wint_t c) { return c < 0x80; }

wchar_t __cdecl towupper(wchar_t c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

wchar_t __cdecl towlower(wchar_t c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}
