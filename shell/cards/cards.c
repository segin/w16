/**
 * @file cards.c
 * @brief w16's CARDS.DLL: playing cards drawn for card games.
 *
 * The interface of Windows for Workgroups 3.11's CARDS.DLL ("Card Display
 * Technology"), which card games load to draw cards (cdtInit, cdtDraw,
 * cdtDrawExt, cdtAnimate, cdtTerm, ordinals 1-5): card numbers 0-51 (rank
 * in bits 2 and up, suit in bits 0-1: clubs, diamonds, hearts, spades),
 * the drawing modes 0-7, a 71 x 96 card whose four rounded corners keep
 * what was under them, the backs 53-65 and the empty-stock markers 67
 * and 68. Observed against Microsoft's with tests/cards/cdp.c
 * (ARCHITECTURE.md 25). The pictures are w16's own
 * (tools/mkcards.py; ARCHITECTURE.md 6.8).
 *
 * Unlike Microsoft's, cdtTerm's last call forgets the bitmaps it deleted
 * and a failed cdtInit is not counted, so cdtInit after them starts
 * afresh.
 */
#include <windows.h>

#define CAPI __loadds FAR PASCAL        /* exported by cards.lnk */

/* drawing modes (the interface's) */
#define MD_FACEUP       0
#define MD_FACEDOWN     1
#define MD_HILITE       2
#define MD_GHOST        3
#define MD_REMOVE       4
#define MD_INVISGHOST   5
#define MD_DECKX        6
#define MD_DECKO        7

#define ID_GHOST        53
#define ID_DECKX        67
#define ID_DECKO        68
#define NCARDS          52
/* face bitmaps kept loaded at once: the interface's own number (GDI's
   memory, 3.1's 64 KB heap, is the limit it guards) */
#define MAXLOADED       5

/** @brief One frame of a back's animation: its bitmap and where it goes. */
typedef struct {
    WORD id;                            /* bitmap; the back's own: restore */
    int x, y;                           /* in the card */
} ANIFRAME;

/** @brief A back's animation. */
typedef struct {
    WORD cd;                            /* the back */
    int dx, dy;                         /* the frames' size */
    int cFrames;
    ANIFRAME frame[4];
} ANI;

#include "cardsani.h"

static HINSTANCE hinstDll;
static int cInits;
static int dxCard, dyCard;
static HBITMAP hbmGhost, hbmDeckX, hbmDeckO;
static HBITMAP hbmBack;
static int idBack;
static HBITMAP rghbmCard[NCARDS];
static int cLoaded;
static int iEvict;

/**
 * @brief Remembers the instance handle (from entry.asm).
 * @param hinst the DLL's instance handle
 */
void FAR cards_setinst(HINSTANCE hinst)
{
    hinstDll = hinst;
}

/**
 * @brief The resource of card @p cd: suit by suit, ace to king.
 * @param cd card number 0-51
 * @return its bitmap's resource number, 1-52
 */
static int res_of(int cd)
{
    return (cd & 3) * 13 + (cd >> 2) % 13 + 1;
}

/**
 * @brief Deletes the face bitmap after the eviction cursor, round robin.
 */
static void evict_one(void)
{
    int i;
    for (i = 0; i < NCARDS; i++) {
        if (rghbmCard[iEvict]) {
            DeleteObject(rghbmCard[iEvict]);
            rghbmCard[iEvict] = 0;
            cLoaded--;
            iEvict = (iEvict + 1) % NCARDS;
            return;
        }
        iEvict = (iEvict + 1) % NCARDS;
    }
}

/**
 * @brief The face bitmap of a card, loaded if need be (at most MAXLOADED
 * kept; when GDI is short of memory, the others go first).
 * @param cd card number 0-51
 * @return the bitmap, 0 if it cannot be loaded
 */
static HBITMAP hbm_from_cd(int cd)
{
    HBITMAP hbm;
    if (cd < 0 || cd >= NCARDS)
        return 0;
    if (rghbmCard[cd])
        return rghbmCard[cd];
    if (cLoaded >= MAXLOADED)
        evict_one();
    for (;;) {
        hbm = LoadBitmap(hinstDll, MAKEINTRESOURCE(res_of(cd)));
        if (hbm || cLoaded == 0)
            break;
        evict_one();
    }
    if (!hbm)
        return 0;
    rghbmCard[cd] = hbm;
    cLoaded++;
    return hbm;
}

/**
 * @brief Loads back @p cd into the one-back cache.
 * @param cd a back's resource number
 * @return TRUE if it is there
 */
static BOOL load_back(int cd)
{
    if (cd == idBack && hbmBack)
        return TRUE;
    if (hbmBack)
        DeleteObject(hbmBack);
    hbmBack = LoadBitmap(hinstDll, MAKEINTRESOURCE(cd));
    idBack = hbmBack ? cd : 0;
    return idBack != 0;
}

/**
 * @brief Deletes every bitmap and forgets them.
 */
static void free_all(void)
{
    int i;
    for (i = 0; i < NCARDS; i++) {
        if (rghbmCard[i])
            DeleteObject(rghbmCard[i]);
        rghbmCard[i] = 0;
    }
    cLoaded = 0;
    iEvict = 0;
    if (hbmGhost)
        DeleteObject(hbmGhost);
    if (hbmDeckX)
        DeleteObject(hbmDeckX);
    if (hbmDeckO)
        DeleteObject(hbmDeckO);
    if (hbmBack)
        DeleteObject(hbmBack);
    hbmGhost = hbmDeckX = hbmDeckO = hbmBack = 0;
    idBack = 0;
}

/**
 * @brief Starts using the cards (counted: one cdtTerm for each).
 * @param pdxCard receives a card's width
 * @param pdyCard receives a card's height
 * @return TRUE, FALSE if the bitmaps cannot be loaded
 */
BOOL CAPI cdtInit(int FAR *pdxCard, int FAR *pdyCard)
{
    BITMAP bm;
    if (cInits == 0) {
        hbmGhost = LoadBitmap(hinstDll, MAKEINTRESOURCE(ID_GHOST));
        hbmDeckX = LoadBitmap(hinstDll, MAKEINTRESOURCE(ID_DECKX));
        hbmDeckO = LoadBitmap(hinstDll, MAKEINTRESOURCE(ID_DECKO));
        if (!hbmGhost || !hbmDeckX || !hbmDeckO) {
            free_all();
            return FALSE;
        }
        GetObject(hbmGhost, sizeof bm, (LPSTR)&bm);
        dxCard = bm.bmWidth;
        dyCard = bm.bmHeight;
    }
    cInits++;
    *pdxCard = dxCard;
    *pdyCard = dyCard;
    return TRUE;
}

/**
 * @brief Draws a card (or a back, outline or marker) at any size.
 * @param hdc where
 * @param x left
 * @param y top
 * @param dx width (the card's own: its corners keep what was there)
 * @param dy height
 * @param cd card 0-51 (modes 0 and 2) or back 53-65 (mode 1)
 * @param md drawing mode 0-7
 * @param rgbBgnd the table's colour (modes 3 and 4), the background
 *        colour for two-colour bitmaps
 * @return TRUE if drawn
 */
BOOL CAPI cdtDrawExt(HDC hdc, int x, int y, int dx, int dy, int cd, int md,
                     DWORD rgbBgnd)
{
    HBITMAP hbm = 0, hbmOld;
    HDC hdcMem;
    DWORD rop = SRCCOPY;
    COLORREF rgbOld, corner[12];
    BOOL natural;
    int r;

    switch (md) {
    case MD_GHOST:
    case MD_REMOVE: {
        HBRUSH hbr = CreateSolidBrush(rgbBgnd), hbrOld;
        DWORD org;
        if (!hbr)
            return FALSE;
        org = GetDCOrg(hdc);
        SetBrushOrg(hdc, LOWORD(org), HIWORD(org));
        UnrealizeObject(hbr);
        hbrOld = SelectObject(hdc, hbr);
        PatBlt(hdc, x, y, dx, dy, PATCOPY);
        SelectObject(hdc, hbrOld);
        DeleteObject(hbr);
        if (md == MD_REMOVE)
            return TRUE;
        }
        /* fall through: the outline over the fill */
    case MD_INVISGHOST:
        hbm = hbmGhost;
        rop = SRCAND;
        break;
    case MD_FACEDOWN:
        if (!load_back(cd))
            return FALSE;
        hbm = hbmBack;
        break;
    case MD_FACEUP:
        hbm = hbm_from_cd(cd);
        rgbBgnd = RGB(255, 255, 255);
        break;
    case MD_HILITE:
        hbm = hbm_from_cd(cd);
        rop = NOTSRCCOPY;
        break;
    case MD_DECKX:
        hbm = hbmDeckX;
        break;
    case MD_DECKO:
        hbm = hbmDeckO;
        break;
    default:
        return FALSE;
    }
    if (!hbm)
        return FALSE;
    hdcMem = CreateCompatibleDC(hdc);
    if (!hdcMem)
        return FALSE;
    hbmOld = SelectObject(hdcMem, hbm);
    if (!hbmOld) {
        DeleteDC(hdcMem);
        return TRUE;
    }
    rgbOld = SetBkColor(hdc, rgbBgnd);
    natural = dx == dxCard && dy == dyCard;
    if (natural) {
        /* the three pixels outside each rounded corner */
        corner[0] = GetPixel(hdc, x, y);
        corner[1] = GetPixel(hdc, x + 1, y);
        corner[2] = GetPixel(hdc, x, y + 1);
        corner[3] = GetPixel(hdc, x + dx - 1, y);
        corner[4] = GetPixel(hdc, x + dx - 2, y);
        corner[5] = GetPixel(hdc, x + dx - 1, y + 1);
        corner[6] = GetPixel(hdc, x + dx - 1, y + dy - 1);
        corner[7] = GetPixel(hdc, x + dx - 1, y + dy - 2);
        corner[8] = GetPixel(hdc, x + dx - 2, y + dy - 1);
        corner[9] = GetPixel(hdc, x, y + dy - 1);
        corner[10] = GetPixel(hdc, x + 1, y + dy - 1);
        corner[11] = GetPixel(hdc, x, y + dy - 2);
        BitBlt(hdc, x, y, dx, dy, hdcMem, 0, 0, rop);
    } else {
        StretchBlt(hdc, x, y, dx, dy, hdcMem, 0, 0, dxCard, dyCard, rop);
    }
    SelectObject(hdcMem, hbmOld);
    if (md == MD_FACEUP) {
        /* the red pip cards' black border (the interface's: a deck kept
           as red-on-white bitmaps needs it; w16's has it drawn already) */
        r = res_of(cd);
        if ((r >= 14 && r <= 23) || (r >= 27 && r <= 36)) {
            PatBlt(hdc, x + 2, y, dx - 4, 1, BLACKNESS);
            PatBlt(hdc, x + dx - 1, y + 2, 1, dy - 4, BLACKNESS);
            PatBlt(hdc, x + 2, y + dy - 1, dx - 4, 1, BLACKNESS);
            PatBlt(hdc, x, y + 2, 1, dy - 4, BLACKNESS);
            SetPixel(hdc, x + 1, y + 1, RGB(0, 0, 0));
            SetPixel(hdc, x + dx - 2, y + 1, RGB(0, 0, 0));
            SetPixel(hdc, x + dx - 2, y + dy - 2, RGB(0, 0, 0));
            SetPixel(hdc, x + 1, y + dy - 2, RGB(0, 0, 0));
        }
    }
    if (natural) {
        SetPixel(hdc, x, y, corner[0]);
        SetPixel(hdc, x + 1, y, corner[1]);
        SetPixel(hdc, x, y + 1, corner[2]);
        SetPixel(hdc, x + dx - 1, y, corner[3]);
        SetPixel(hdc, x + dx - 2, y, corner[4]);
        SetPixel(hdc, x + dx - 1, y + 1, corner[5]);
        SetPixel(hdc, x + dx - 1, y + dy - 1, corner[6]);
        SetPixel(hdc, x + dx - 1, y + dy - 2, corner[7]);
        SetPixel(hdc, x + dx - 2, y + dy - 1, corner[8]);
        SetPixel(hdc, x, y + dy - 1, corner[9]);
        SetPixel(hdc, x + 1, y + dy - 1, corner[10]);
        SetPixel(hdc, x, y + dy - 2, corner[11]);
    }
    SetBkColor(hdc, rgbOld);
    DeleteDC(hdcMem);
    return TRUE;
}

/**
 * @brief Draws a card at its own size.
 * @param hdc where
 * @param x left
 * @param y top
 * @param cd card or back
 * @param md drawing mode 0-7
 * @param rgbBgnd the table's colour
 * @return TRUE if drawn
 */
BOOL CAPI cdtDraw(HDC hdc, int x, int y, int cd, int md, DWORD rgbBgnd)
{
    return cdtDrawExt(hdc, x, y, dxCard, dyCard, cd, md, rgbBgnd);
}

/**
 * @brief Draws one frame of a back's animation over the back at x, y.
 * @param hdc where
 * @param cd the back
 * @param x the card's left
 * @param y the card's top
 * @param ispr the frame, from 0
 * @return TRUE if drawn; FALSE when the back has no such frame (callers
 *         start again from 0) or is not animated
 */
BOOL CAPI cdtAnimate(HDC hdc, int cd, int x, int y, int ispr)
{
    const ANI *a;
    const ANIFRAME *f;
    HBITMAP hbm, hbmOld;
    HDC hdcMem;
    int i, xs, ys;
    if (ispr < 0)
        return FALSE;
    for (i = 0; i < NANI; i++)
        if (aniTable[i].cd == (WORD)cd && ispr < aniTable[i].cFrames)
            break;
    if (i == NANI)
        return FALSE;
    a = &aniTable[i];
    f = &a->frame[ispr];
    /* the last frame is the back itself: the same region of it */
    xs = f->id == (WORD)cd ? f->x : 0;
    ys = f->id == (WORD)cd ? f->y : 0;
    hbm = LoadBitmap(hinstDll, MAKEINTRESOURCE(f->id));
    if (!hbm)
        return FALSE;
    hdcMem = CreateCompatibleDC(hdc);
    if (!hdcMem) {
        DeleteObject(hbm);
        return FALSE;
    }
    hbmOld = SelectObject(hdcMem, hbm);
    BitBlt(hdc, x + f->x, y + f->y, a->dx, a->dy, hdcMem, xs, ys, SRCCOPY);
    SelectObject(hdcMem, hbmOld);
    DeleteObject(hbm);
    DeleteDC(hdcMem);
    return TRUE;
}

/**
 * @brief Stops using the cards; the last call frees them.
 */
VOID CAPI cdtTerm(void)
{
    if (cInits <= 0)
        return;
    if (--cInits > 0)
        return;
    free_all();
}
