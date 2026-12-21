/**
 * @file klondike.h
 * @brief w16 Klondike: shared definitions.
 *
 * w16's own patience game (ARCHITECTURE.md 15.15): Klondike's rules with
 * w16's own table, layout, scoring and options, drawn with CARDS.DLL
 * (shell/cards). Not a recreation of any other program's game
 * (ARCHITECTURE.md 6.8).
 */
#ifndef W16_KLONDIKE_H
#define W16_KLONDIKE_H

#include <windows.h>
#include <shellapi.h>

int FAR PASCAL ShellAbout(HWND, LPCSTR, LPCSTR, HICON);   /* SHELL.22 */

/* ---- resources ---- */
#define IDI_KLONDIKE    1
#define IDM_MENU        1
#define IDA_ACCEL       1
#define IDD_OPTIONS     100
#define IDD_STATS       101
#define IDD_RULES       102

/* menu commands: the menus are laid out as Windows 3.1's Solitaire's
   (observed with SNAP: names, order, separators, IDs) */
#define IDM_DEAL        1000
#define IDM_UNDO        1001
#define IDM_DECK        1002
#define IDM_OPTIONS     1003
#define IDM_EXIT        1004
#define IDM_HELPSEARCH  33
#define IDM_HELPHELP    0xFFFC
#define IDM_HELPCONTENTS 0xFFFF
#define IDM_ABOUT       2000
/* keyboard only (no menu item) */
#define IDM_RESTART     1100
#define IDM_HINT        1101
#define IDM_AUTOPLAY    1102

#define IDD_DECK        103
#define IDC_DRAW1       200
#define IDC_DRAW3       201
#define IDC_PASSANY     202
#define IDC_PASS3       203
#define IDC_PASS1       204
#define IDC_SCORENONE   205
#define IDC_SCOREPTS    206
#define IDC_SCORECASH   207
#define IDC_TIMER       208
#define IDC_AUTOFOUND   209
#define IDC_STATTEXT    210
#define IDC_RESETSTATS  211
#define IDC_RULETEXT    212
#define IDC_STATS       213

/* ---- CARDS.DLL (imported in klondike.lnk) ---- */
BOOL FAR PASCAL cdtInit(int FAR *pdx, int FAR *pdy);
BOOL FAR PASCAL cdtDraw(HDC hdc, int x, int y, int cd, int md, DWORD bg);
BOOL FAR PASCAL cdtDrawExt(HDC hdc, int x, int y, int dx, int dy, int cd,
                           int md, DWORD bg);
BOOL FAR PASCAL cdtAnimate(HDC hdc, int cd, int x, int y, int ispr);
VOID FAR PASCAL cdtTerm(void);

#define MD_FACEUP       0
#define MD_FACEDOWN     1
#define MD_HILITE       2
#define MD_INVISGHOST   5
#define MD_DECKX        6
#define MD_DECKO        7
#define FIRST_BACK      54
#define NBACKS          12

/* ---- cards and piles ---- */
#define FACEUP          0x80            /* in a pile's byte: shown */
#define CARD(b)         ((b) & 0x3F)    /* CARDS.DLL's number: rank*4+suit */
#define RANK(c)         ((c) >> 2)      /* 0 ace .. 12 king */
#define SUIT(c)         ((c) & 3)       /* clubs, diamonds, hearts, spades */
#define ISRED(c)        (SUIT(c) == 1 || SUIT(c) == 2)

#define P_STOCK         0
#define P_WASTE         1
#define P_FOUND         2               /* 2..5 */
#define P_TABLE         6               /* 6..12 */
#define NPILES          13
#define NCARDS          52

/** @brief A pile: its cards bottom first. */
typedef struct {
    BYTE n;
    BYTE c[NCARDS];
} PILE;

/** @brief One move, enough to take it back. */
typedef struct {
    BYTE from, to, count;
    BYTE flipped;                       /* the card under it was turned */
    BYTE recycle;                       /* the waste went back to the stock */
    int score;                          /* what it changed the score by */
} MOVE;

/* scoring kinds */
#define SC_NONE         0
#define SC_POINTS       1
#define SC_CASH         2

/** @brief The options, kept in KLONDIKE.INI. */
typedef struct {
    int draw;                           /* 1 or 3 */
    int passes;                         /* 0 any number, else 1 or 3 */
    int scoring;
    int timer;                          /* show the time */
    int autofound;                      /* cards go up by themselves */
    int back;                           /* 0..11 */
} OPTIONS;

/** @brief The statistics, kept in KLONDIKE.INI. */
typedef struct {
    long played, won;
    long best;                          /* seconds, 0 none */
    long streak, longest;
    long cash;                          /* running total, cash scoring */
} STATS;

/** @brief The game in progress. */
typedef struct {
    PILE p[NPILES];
    HGLOBAL hmoves;                     /* the undo list, grown as needed */
    MOVE FAR *moves;
    int nmoves, maxmoves;
    int passes;                         /* times the stock was gone through */
    long score;
    long seconds;
    BOOL started, won, counted;
    DWORD seed;                         /* the deal, for Restart */
} GAME;

/* ---- game.c ---- */
extern GAME g;
extern OPTIONS opt;
extern int dxCard, dyCard;

void game_deal(DWORD seed);
BOOL game_move(int from, int index, int to);
BOOL game_stock_click(void);
BOOL game_undo(void);
BOOL game_to_foundation(int from);
int game_autoplay(BOOL safeonly);
BOOL game_can_move(int from, int index, int to);
BOOL game_is_won(void);
BOOL game_hint(int *from, int *index, int *to);
BOOL game_stock_exhausted(void);

/* layout and drawing */
void layout_size(int cx, int cy);
void layout_card_rect(int pile, int index, RECT *r);
int layout_pile_at(int x, int y, int *index);
void draw_table(HDC hdc, const RECT *clip, int skipPile, int skipFrom);
void draw_pile(HDC hdc, int pile, int skipFrom);
void draw_cards_at(HDC hdc, int pile, int from, int x, int y, BOOL hilite);
extern COLORREF rgbTable;
extern int selPile, selIndex;           /* the selection, -1 none */
extern int focusPile;                   /* the keyboard's pile */

#endif
