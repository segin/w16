/**
 * @file fn12.c
 * @brief FN12.EXE: which character map of a TrueType font counts when it has several (GitHub issue 4: a symbol font that
 *        also has a Unicode-platform one). For each C:\F0.TTF, F1.TTF...: its .FOT made and added, what the font says of
 *        itself, and the widths of some codes' glyphs, which name the map (tools/ttcmaps.py). Run by hand: 3.1 and w16 differ
 *        for some (ARCHITECTURE.md 6.9.3).
 */
#include <windows.h>

#define TK_REF "fn12ref.h"
#include "tklog.h"

static char face[40];

int CALLBACK __loadds __export first(const LOGFONT FAR *lf, const TEXTMETRIC FAR *tm, int type, LPARAM l)
{
    static char line[120];
    l = l;
    lstrcpy(face, lf->lfFaceName);
    wsprintf(line, "OBS enum %s charset %d type %d first %02X last %02X default %02X break %02X\r\n", (LPSTR)face, lf->lfCharSet, type,
             tm->tmFirstChar, tm->tmLastChar, tm->tmDefaultChar, tm->tmBreakChar);
    out(line);
    return 1;
}

int __cdecl tmain(void)
{
    static char ttf[] = "C:\\F0.TTF", fot[] = "C:\\F0.FOT", line[160];
    static const BYTE codes[] = { 0x10, 0x1F, 0x20, 0x26, 0x3F, 0x41, 0x42, 0x61, 0x7E, 0x80, 0x85, 0x91, 0x99, 0xA0, 0xC4, 0xE4, 0xFF };
    static const BYTE sets[] = { SYMBOL_CHARSET, ANSI_CHARSET };
    HDC dc = CreateCompatibleDC(NULL);
    OFSTRUCT of;
    TEXTMETRIC tm;
    HFONT f, old;
    int i, k, c;
    char n;
    out("FN12 start\r\n");
    for (i = 0; i < 24; i++) {
        ttf[4] = fot[4] = n = (char)(i < 10 ? '0' + i : 'A' + i - 10);
        if (OpenFile(ttf, &of, OF_EXIST) == HFILE_ERROR) break;
        wsprintf(line, "OBS file %c create %d", n, CreateScalableFontResource(0, fot, ttf, NULL) != 0);
        out(line);
        wsprintf(line, " add %d\r\n", AddFontResource(fot));
        out(line);
        wsprintf(face, "Fcmap%c", n);
        EnumFontFamilies(dc, face, (FONTENUMPROC)first, 0L);
        for (k = 0; k < 2; k++) {
            f = CreateFont(-2048, 0, 0, 0, 0, 0, 0, 0, sets[k], 0, 0, 0, 0, face);
            old = SelectObject(dc, f);
            GetTextMetrics(dc, &tm);
            wsprintf(line, "OBS %c asked for charset %d: charset %d", n, sets[k], tm.tmCharSet);
            out(line);
            GetTextFace(dc, 40, line);
            out(lstrcmpi(line, face) ? " another face\r\n" : " it\r\n");
            if (!lstrcmpi(line, face))
                for (c = 0; c < sizeof codes; c++) {
                    int w = 0;
                    GetCharWidth(dc, codes[c], codes[c], &w);
                    wsprintf(line, "OBS %c %02X width %d\r\n", n, codes[c], w);
                    out(line);
                }
            DeleteObject(SelectObject(dc, old));
        }
        RemoveFontResource(fot);
    }
    out("FN12 end\r\n");
    return 0;
}
