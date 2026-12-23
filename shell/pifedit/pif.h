/**
 * @file pif.h
 * @brief A .PIF file in memory (pif.c): for the PIF Editor and for Setup
 *        (shell/winsetup).
 */
#ifndef PIF_H
#define PIF_H

#define PIF_BUFMAX      1024    /* the largest file read */

typedef struct {
    char title[31], program[64], params[65], dir[65];
    int memreq, memdes;         /* KB (std: base min; 386: min, max) */
    int xmsreq, xmslim, emsreq, emslim;
    int fgprio, bgprio;
    WORD f63, f16f, std286, flags386, video386;
    WORD hkscan, hkmods;
    BOOL hotkey;
    BOOL closeset;              /* Close Window on Exit was used */
} PIFVIEW;

extern BYTE g_pif[PIF_BUFMAX + 80];
extern UINT g_pifsize;
extern UINT g_off386, g_off286;
extern BOOL g_fieldfix, g_badsum;		/* [w16] PifFieldFix */

void pif_new(void);
int pif_load(LPCSTR path, HWND owner);       /* 0 ok, else IDS_ error */
BOOL pif_save(LPCSTR path);
void pif_get(PIFVIEW FAR *v, BOOL enh);
void pif_put(const PIFVIEW FAR *v, BOOL enh);
void pif_trimloaded(void);

#endif
