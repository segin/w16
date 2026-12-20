/**
 * @file soundrec.h
 * @brief w16 Sound Recorder (SOUNDREC.EXE): shared definitions.
 *
 * A clean-room Sound Recorder, made to match Windows 3.1's in look and
 * behaviour: a dialog window with a status line, position and length, a
 * wave display, a position bar and five buttons; RIFF WAVE files opened,
 * played, recorded, edited (insert, mix, delete), changed by effects and
 * saved; an OLE 1.0 server for sound objects. Sources: a clean-room
 * behavioural account of 3.1's, the Multimedia Programmer's Guide (wave
 * and mmio functions), the OLE 1.0 server interface (OLESVR), and 3.1's
 * screens and menus as seen at run time (tests/mmsystem/mprog.sh srec).
 * Built medium model without a C runtime, for Windows 3.1.
 */
#ifndef SOUNDREC_H
#define SOUNDREC_H

#include <windows.h>
#ifndef RC_INVOKED
#include <mmsystem.h>
#include <shellapi.h>
#include <commdlg.h>
#include <string.h>

int WINAPI ShellAbout(HWND, LPCSTR, LPCSTR, HICON);
void FAR PASCAL hmemcpy(void _huge *, const void _huge *, long);
#endif

/* ---- resources ---- */
#define IDI_SOUNDREC    1
#define IDD_SOUNDREC    1
#define IDA_SOUNDREC    "SoundRec"
#define IDM_APPMENU     "AppMenu"

/* the dialog's controls */
#define ID_STATUSTXT    200
#define ID_CURPOSTXT    201
#define ID_FILELENTXT   202
#define ID_WAVEDISPLAY  203
#define ID_CURPOSSB     204
#define ID_REWINDBTN    205
#define ID_PLAYBTN      206
#define ID_STOPBTN      207
#define ID_RECORDBTN    208
#define ID_FORWARDBTN   209
#define ID_STATUSFRAME  300
#define ID_POSFRAME     301
#define ID_POSLABEL     302
#define ID_LENFRAME     304
#define ID_LENLABEL     305

/* menu commands */
#define IDM_NEW         1000
#define IDM_OPEN        12
#define IDM_SAVE        13
#define IDM_SAVEAS      14
#define IDM_REVERT      15
#define IDM_EXIT        16
#define IDM_COPY        20
#define IDM_INSERTFILE  22
#define IDM_MIXWITHFILE 23
#define IDM_PASTE_INSERT 24
#define IDM_PASTE_MIX   25
#define IDM_DELETEBEFORE 31
#define IDM_DELETEAFTER 32
#define IDM_INCREASEVOLUME 33
#define IDM_DECREASEVOLUME 34
#define IDM_INCREASESPEED 35
#define IDM_DECREASESPEED 36
#define IDM_ADDECHO     37
#define IDM_REVERSE     38
#define IDM_INDEX       91
#define IDM_HELPONHELP  95
#define IDM_ABOUT       96
#define IDM_SEARCH      97

/* strings */
#define IDS_APPTITLE    100
#define IDS_UNTITLED    101
#define IDS_FILTER      102
#define IDS_HELPFILE    103
#define IDS_STOPPED     104
#define IDS_PLAYING     105
#define IDS_RECORDING   106
#define IDS_PAUSED      107
#define IDS_SECFMT      108
#define IDS_ERRORWRITE  109
#define IDS_OUTOFMEM    110
#define IDS_ERRORREAD   111
#define IDS_NOTWAVE     112
#define IDS_DEVICEBUSY  113
#define IDS_SAVECHANGES 114
#define IDS_POSITION    115
#define IDS_LENGTH      116
#define IDS_MONO        117
#define IDS_STEREO      118
#define IDS_FMTABOUT    119
#define IDS_NOTPCM      120
#define IDS_REVERT      121
#define IDS_CANTRECORD  122
#define IDS_CANTRECFILE 123
#define IDS_BADFORMAT   124
#define IDS_UPDATEOBJ   125
#define IDS_CLOSEOBJ    126
#define IDS_NOSERVER    127
#define IDS_DELBEFORE   137
#define IDS_DELAFTER    138
#define IDS_EMBEDDING   147
#define IDS_NODEVICE    149
#define IDS_OBJECTIN    154
#define IDS_SOUND       146
#define IDS_VERBPLAY    160
#define IDS_VERBEDIT    161
#define IDS_UPDATE      162
#define IDS_SAVE        163
#define IDS_INSERTTITLE 164
#define IDS_MIXTITLE    165
#define IDS_MAXREC      166

#define WM_SR_KILL      (WM_USER + 10)  /* the server released: end */


#ifndef RC_INVOKED
/* ---- the document ---- */
extern HINSTANCE ghInst;
extern HWND ghwndApp;
extern LPWAVEFORMAT gpWaveFormat;      /**< its format (a LocalAlloc'd copy) */
extern UINT gcbWaveFormat;
extern HGLOBAL ghWaveData;              /**< the samples, locked while open */
extern char _huge *gpWaveData;
extern long glWaveSamples;              /**< samples (frames) */
extern long glWavePosition;
extern BOOL gfDirty;
extern BOOL gfEmbedded;                 /**< an embedded object's document */
extern BOOL gfCloseAtEndOfPlay;
extern char gachFileName[144];          /**< "(Untitled)" or the full path */
extern char gachUntitled[32];
extern char gachApp[40];
extern char gchDecimal;

/* main.c */
void UpdateDisplay(BOOL all);
void SetTitle(void);
int ErrorBox(UINT id, LPCSTR arg, UINT flags);
LPSTR LoadStr(UINT id);
void SetDirty(BOOL dirty);
void FormatSeconds(char *buf, long samples);
BOOL IsPCM(LPWAVEFORMAT f);
DWORD MulDiv32(DWORD a, DWORD b, DWORD c);
long BytesToSamples(DWORD b);
DWORD SamplesToBytes(long s);

/* ctrls.c */
BOOL RegisterControls(HINSTANCE inst);
void WaveDisplayChanged(HWND w);

/* wave.c */
extern HWAVEOUT ghWaveOut;
extern HWAVEIN ghWaveIn;
extern BOOL gfStopping;
BOOL PlayWave(void);
BOOL RecordWave(void);
void StopWave(void);
void PauseWave(BOOL pause);
void WaveDone(BOOL out, LPWAVEHDR h);
void PollPosition(void);
BOOL CanPlay(void);
BOOL CanRecord(void);

/* file.c */
BOOL AllocWaveBuffer(long samples, BOOL keep);
void FreeWave(void);
BOOL ReadWave(HMMIO h, LPWAVEFORMAT FAR *pfmt, UINT FAR *pcb, HGLOBAL FAR *phdata, long FAR *psamples);
BOOL WriteWave(HMMIO h);
BOOL FileNew(UINT fmt, BOOL ask);
BOOL FileOpen(LPCSTR name);
BOOL FileSave(BOOL as);
BOOL FileRevert(void);
BOOL CheckDirty(void);
void CreateWaveFormat(PCMWAVEFORMAT *f, UINT fmt);
void BeginEdit(void);
void EndEdit(void);

/* edit.c */
void InsertOrMix(BOOL mix, BOOL clip);
void DeleteBefore(void);
void DeleteAfter(void);
void Effect(UINT id);

/* server.c */
BOOL ServerInit(void);
void ServerRegisterDoc(void);
void ServerRevokeDoc(void);
void ServerSaved(void);
void ServerRenamed(void);
void ServerEnd(void);
BOOL CopyToClipboard(void);
HANDLE RenderFormat(UINT cf);
void RenderAll(void);
HGLOBAL WaveToMemory(void);
BOOL WaveFromMemory(HGLOBAL h, BOOL replace);
extern UINT cfNative, cfOwnerLink, cfObjectLink;
extern BOOL gfClipboard;

#endif /* RC_INVOKED */

#endif
