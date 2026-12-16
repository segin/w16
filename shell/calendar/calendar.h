/**
 * @file calendar.h
 * @brief w16 Calendar (CALENDAR.EXE): shared declarations.
 *
 * Windows 3.1's Calendar as its behavioural specification describes it: an
 * appointment book of one .CAL file (64-byte blocks: a header, the date
 * descriptors, the day records), a Day view of time slots with a floating
 * appointment edit, a Month view, a three-line scratchpad, alarms on a
 * one-second timer, and printing. Dates run from January 1, 1980 (date
 * code 0) to December 31, 2099 (43829).
 *
 * w16's day records live each in a global block of their own while a file
 * is open (Windows 3.1's keeps three in memory and pages the rest through a
 * temporary file): what the program shows and the file it writes are the
 * same.
 */
#ifndef CALENDAR_H
#define CALENDAR_H

#include <windows.h>

/* ---- dates and times ---- */
#define DTMAX       43829u          /**< December 31, 2099 */
#define DTNIL       0xFFFFu
#define TMNIL       1440u
#define CDDMAX      512u            /**< dates a file may hold */

/** A date taken apart: month 0-11, day 0-30, year 0-119 (1980-2099). */
typedef struct {
    WORD wMonth, wDay, wYear;
} D3;

/** A moment: a date code and minutes since midnight. */
typedef struct {
    WORD dt, tm;
} FT;

WORD DtFromD3(const D3 *d);
void D3FromDt(WORD dt, D3 *d);
WORD DaysInMonth(WORD wMonth, WORD wYear);
WORD DayOfWeek(WORD dt);
int FtCmp(const FT *a, const FT *b);
void FtAddMin(FT *f, WORD cMin);
void GetNow(FT *f);

/* ---- the .CAL file ---- */
#define CBK         64u
#define DLNIL       0xFFFFu
#define IDRNIL      0xFFFFu

/** A date descriptor, 12 bytes, as the file has it. */
typedef struct {
    WORD dt;
    WORD tdd;                       /**< the day's markings (0080h-0800h) */
    WORD cAlarms;
    WORD dl;                        /**< its day record's block, or DLNIL */
    WORD idr;                       /**< IDRNIL in the file */
    WORD dlSave;
} DD;

/* the markings */
#define MARK_BOX    0x0080u
#define MARK_PAREN  0x0100u
#define MARK_CIRCLE 0x0200u
#define MARK_CROSS  0x0400u
#define MARK_UNDER  0x0800u
#define MARK_ALL    0x0F80u

/** A day record's header: notes and appointments follow (2048 bytes in all). */
typedef struct {
    WORD wReserved, dt, fDirty, cbNotes, cbTqr;
} DRH;
#define CBDR        2048u
#define CBNOTESMAX  394u            /**< 393 characters and the NUL */
#define CBTQRMAX    1638u

/** An appointment: its size, flags, time, then its text and NUL. */
#define QR_ALARM    0x01
#define QR_SPECIAL  0x02

/** The file's header values. */
typedef struct {
    WORD cMinEarlyRing, fSound, mdInterval, cMinInterval, fHour24, tmStart;
} CALHDR;

/* the open file (cal.c) */
extern DD vrgdd[CDDMAX];
extern WORD vcdd;
extern CALHDR vhdr;
extern BOOL vfDirty, vfReadOnly;
extern char vszFile[144];           /**< "" when untitled */

int FindDd(WORD dt, BOOL *found);
DD *GetDd(WORD dt);
DD *MakeDd(WORD dt);
void PruneDd(WORD dt);
BYTE FAR *GetDr(WORD dt, BOOL create);
void DrChanged(WORD dt);
void CalNew(void);
BOOL CalOpen(LPCSTR path);
BOOL CalSave(LPCSTR path);
void CalRemove(WORD dtFrom, WORD dtTo);
void CalFreeAll(void);

/* appointments in a record */
BYTE FAR *QrFind(BYTE FAR *dr, WORD tm);
BYTE FAR *QrNextAfter(BYTE FAR *dr, WORD tm);
BOOL QrSet(WORD dt, WORD tm, LPCSTR text, BYTE flags);
BYTE QrFlags(WORD dt, WORD tm);
void QrText(WORD dt, WORD tm, LPSTR out, int cb);
BOOL QrDelete(WORD dt, WORD tm);
void NotesGet(WORD dt, LPSTR out, int cb);
void NotesSet(WORD dt, LPCSTR text);
void RecountAlarms(WORD dt);

/* ---- [intl] (intl.c) ---- */
typedef struct {
    int iDate, iTime, iLzero, iTLZero, iYearOffset;
    char s1159[6], s2359[6], sDate, sTime, sDecimal;
} INTL;
extern INTL vintl;
extern BOOL vfHour24;               /**< the open file's hour format (its header's) */
void IntlRead(void);
int FmtTime(WORD tm, LPSTR out, BOOL fAmPm);
int FmtShortDate(WORD dt, LPSTR out);
int FmtLongDate(WORD dt, LPSTR out, BOOL fWeekdayAndDay);
int ParseTime(LPCSTR s, WORD *tm);
int ParseDate(LPCSTR s, WORD *dt);
int TimeMaxChars(void);
int LongDateMaxChars(void);

/* ---- the program (main.c) ---- */
extern HINSTANCE vhInst;
extern HWND vhwndMain, vhwndSub, vhwndHeader, vhwndScrollH, vhwndDisplay, vhwndApptEdit, vhwndNotes;
extern BOOL vfDayView;
extern D3 vd3Sel, vd3Today;
extern WORD vdtSel, vdtToday;
extern FT vftCur;
extern int cxChar, cyChar, cxMaxChar, cyExtLead, vcyLine, cxBorder, cyBorder;
extern int vcxSub, vcySub, vcxClientSub, vcxDisplay, vcyHeader, vcyDisplay, vySep, vyMonthGridTop, vcyMonthGrid;
extern int vxTimeHdr, vxDate;
extern HBITMAP vhbmBell;
extern int vcxBell, vcyBell;
void CalSetTitle(void);
void SelectDate(WORD dt);
void ShowView(BOOL fDay);
void MarkDirty(void);
void UpdateHeader(void);
void LoadNotes(void);
void SaveNotes(void);
int MsgBox(HWND h, int ids, UINT style, LPCSTR arg);
void LoadStr(int ids, LPSTR out, int cb);

/* the views (day.c, month.c) */
void DayLayout(void);
void DayPaint(HDC dc);
void DayGoto(WORD tm);
void DayClick(int x, int y);
void DayKey(UINT vk);
void DayVScroll(int code, int pos);
void DayCommit(void);
void DayRefresh(void);
BOOL DayInText(int x);
WORD DayCurTm(void);
void DaySetFocusEdit(void);
void MonthBuild(void);
void MonthPaint(HDC dc);
void MonthClick(int x, int y, BOOL fDouble);
void MonthKey(UINT vk);
void MonthVScroll(int code, int pos);
void MonthCaret(BOOL fShow);

/* dialogs (dlgs.c) and printing (print.c) */
void CmdShowDate(void);
void CmdAlarmControls(void);
void CmdSpecialTime(void);
void CmdDaySettings(void);
void CmdMark(void);
void CmdRemove(void);
void CmdPageSetup(void);
void CmdPrint(void);
void CmdPrintSetup(void);
BOOL CanPrint(void);
void AckAlarms(void);
int DoDialog(int id, FARPROC proc);
BOOL GetRange(HWND h, WORD *from, WORD *to);
BOOL CALLBACK __export FnAckAlarms(HWND h, UINT m, WPARAM w, LPARAM l);
void PageSetupDefaults(void);
void PageSetupDecimal(char cOld, char cNew);

/* alarms (main.c) */
extern FT vftNextAlarm, vftAlarmFirst;
void FindNextAlarm(const FT *from);
void CheckAlarms(void);

/* small helpers (cal.c) */
void MemSet(void FAR *p, BYTE b, WORD n);
void MemCopy(void FAR *d, const void FAR *s, WORD n);

/* ---- resource IDs ---- */
#define IDM_NEW         0
#define IDM_OPEN        1
#define IDM_SAVE        2
#define IDM_SAVEAS      3
#define IDM_PRINT       4
#define IDM_REMOVE      5
#define IDM_CUT         6
#define IDM_COPY        7
#define IDM_PASTE       8
#define IDM_DAY         9
#define IDM_MONTH       10
#define IDM_TODAY       11
#define IDM_PREVIOUS    12
#define IDM_NEXT        13
#define IDM_DATE        14
#define IDM_ALARMSET    15
#define IDM_ALARMCTRL   16
#define IDM_MARK        17
#define IDM_SPECIAL     18
#define IDM_DAYSET      19
#define IDM_ABOUT       20
#define IDM_EXIT        22
#define IDM_HOME        23
#define IDM_END         24
#define IDM_SEARCH      33
#define IDM_HOWTO       40
#define IDM_CONTENTS    41
#define IDM_PRINTSETUP  100
#define IDM_PAGESETUP   132

#define ID_APPTEDIT     100
#define ID_NOTES        101
#define ID_SCROLLH      201

/* dialog control IDs (the specification's) */
#define IDD_FROM        6
#define IDD_TO          7
#define IDD_EARLY       8
#define IDD_SOUND       9
#define IDD_STIME       3
#define IDD_INSERT      10
#define IDD_DELETE      11
#define IDD_I15         12
#define IDD_I30         13
#define IDD_I60         14
#define IDD_H12         15
#define IDD_H24         16
#define IDD_START       17
#define IDD_MARK1       18
#define IDD_AM          23
#define IDD_PM          24
#define IDD_ALARMLIST   4
#define IDD_HEADER      28
#define IDD_FOOTER      29
#define IDD_LEFT        30
#define IDD_RIGHT       31
#define IDD_TOP         32
#define IDD_BOTTOM      33
#define IDD_PRINTNAME   40

#define DLG_PRINT       2
#define DLG_REMOVE      3
#define DLG_DATE        4
#define DLG_CONTROLS    5
#define DLG_SPECIAL     6
#define DLG_DAYSET      7
#define DLG_ACK         9
#define DLG_PAGESETUP   10
#define DLG_MARK        12
#define DLG_PRINTING    14

/* strings (the specification's numbers where it gives them) */
#define IDS_DATEFMT     2
#define IDS_BADRANGE    3
#define IDS_SAVENAME    11
#define IDS_NOSAVE      12
#define IDS_EARLY       19
#define IDS_NOTSPECIAL  20
#define IDS_NOSUCHTIME  21
#define IDS_DUPTIME     22
#define IDS_NOMORE      26
#define IDS_TRUNC       27
#define IDS_CLOCK       34
#define IDS_NOTIMER     35
#define IDS_DATERANGE   36
#define IDS_DAYMONTH    37
#define IDS_READONLY    42
#define IDS_MARGINS     51
#define IDS_HFCODES     52
#define IDS_UNTITLED    60
#define IDS_APPNAME     61
#define IDS_SAVECHANGES 62
#define IDS_NOTCAL      63
#define IDS_CANTOPEN    64
#define IDS_FILTER      65
#define IDS_BADTIME     66
#define IDS_NOPRINT     67
#define IDS_FIRSTMONTH  70          /**< 70-81 the months */
#define IDS_FIRSTDAY    82          /**< 82-88 the days of the week */
#define IDS_HEADER      100         /**< 100-105 Page Setup's defaults */
#define IDS_WEEKLETTER  32755       /**< 32755-32761 S M T W T F S */

#endif
