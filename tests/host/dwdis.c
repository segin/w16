/**
 * @file dwdis.c
 * @brief w16 Dr. Watson's disassembler (shell/drwatson/disasm.c) against what Windows 3.1's printed.
 *
 * usage: dwdis TABLE   (tests/scripts/dwdis.tsv: offset, bytes, the bytes as printed, the text (\t: a TAB); a fifth
 * column is what 3.1's printed where it is wrong). Prints what differs.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../shell/drwatson/disasm.h"

int main(int argc, char **argv)
{
    char line[400];
    int n = 0, bad = 0, own = 0;
    FILE *f = argc > 1 ? fopen(argv[1], "r") : NULL;
    if (!f)
        return 2;
    while (fgets(line, sizeof line, f)) {
        unsigned char code[32] = { 0 };
        char *c[5] = { 0 }, *p = line, text[200], *q = text, *e;
        struct insn i;
        int k = 0;
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '#' || !line[0])
            continue;
        for (k = 0; k < 5 && p; k++) {
            c[k] = p;
            if ((p = strchr(p, '\t')) != NULL)
                *p++ = 0;
        }
        for (k = 0, p = c[1]; k < 31 && *p; k++, p = e)
            code[k] = (unsigned char)strtoul(p, &e, 16);
        disasm(code, strtoul(c[0], NULL, 16), 0, &i);
        for (p = i.text; *p; p++)
            if (*p == '\t') { *q++ = '\\'; *q++ = 't'; } else *q++ = *p;
        *q = 0;
        n++;
        own += c[4] != NULL;
        if (i.len != k || strcmp(i.bytes + 1, c[2]) || strcmp(text, c[3])) {
            printf("dwdis: %s: \"%s\" \"%s\" (%d bytes), not \"%s\" \"%s\" (%d)\n", c[1], i.bytes + 1, text, i.len, c[2], c[3], k);
            bad++;
        }
    }
    fclose(f);
    printf("dwdis: %d instructions, %d wrong; %d are right where Windows 3.1's Dr. Watson is not\n", n, bad, own);
    return bad || n < 400;
}
