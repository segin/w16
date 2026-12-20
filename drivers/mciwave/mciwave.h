/**
 * @file mciwave.h
 * @brief w16's MCIWAVE.DRV: the MCI driver for waveform audio (definitions).
 *
 * Sources: the Multimedia Programmer's Guide (the MCI commands, their
 * parameter blocks and flags, the waveaudio device type), the Multimedia
 * DDK's installable-driver and MCI-driver interface (DriverProc,
 * MCI_OPEN_DRIVER_PARMS, mciDriverNotify, mciDriverYield, mciGet/
 * SetDriverData, mciLoadCommandResource, mmTaskCreate), the RIFF WAVE
 * format; what each command answers was observed on Windows 3.1's
 * MCIWAVE.DRV with the MCI probe (tests/mmsystem/mci/wave1.txt and
 * wave2.txt, run behind the logging driver MDSC1: drivers/mciwave/README.md).
 */
#ifndef MCIWAVE_H
#define MCIWAVE_H

#include <windows.h>
#include <mmsystem.h>
#include <string.h>                     /* _fmemset, _fmemcpy: inline */

/* the installable-driver messages and DefDriverProc: win16.h */
#define MCI_OPEN_DRIVER     0x0801
#define MCI_CLOSE_DRIVER    0x0802

/** @brief What MMSYSTEM passes with DRV_OPEN for an MCI device. */
typedef struct {
    WORD wDeviceID;
    LPCSTR lpstrParams;             /**< the rest of the [mci] line */
    WORD wCustomCommandTable;
    WORD wType;
} OPENDRV;

typedef DRVCONFIGINFO DRVCONFIG;      /* DRV_CONFIGURE's second parameter */

/* ---- MMSYSTEM's helpers for MCI drivers (DDK) ---- */
UINT FAR PASCAL mciLoadCommandResource(HINSTANCE, LPCSTR, UINT);
BOOL FAR PASCAL mciFreeCommandResource(UINT);
BOOL FAR PASCAL mciDriverNotify(HWND, UINT, UINT);
UINT FAR PASCAL mciDriverYield(UINT);
BOOL FAR PASCAL mciSetDriverData(UINT, DWORD);
DWORD FAR PASCAL mciGetDriverData(UINT);
UINT FAR PASCAL mmTaskCreate(FARPROC, HTASK FAR *, DWORD);
UINT FAR PASCAL mmTaskBlock(HTASK);
BOOL FAR PASCAL mmTaskSignal(HTASK);
void FAR PASCAL mmTaskYield(void);
void FAR PASCAL hmemcpy(void _huge *, const void _huge *, long);

/* MAKEMCIRESOURCE(value, string): a value MMSYSTEM shows as its string */
#define MCIRES(v, id)       ((DWORD)(WORD)(v) | ((DWORD)(WORD)(id) << 16))
#define MCI_RESOURCE_RETURNED 0x00010000L
#define S_TRUE              532         /* MCI_TRUE */
#define S_FALSE             531         /* MCI_FALSE */
#define S_PCM               1152        /* MMSYSTEM's "pcm" */
#define S_MAPPER            1153        /* MMSYSTEM's "mapper" */
#define S_FMT_MS            533         /* time formats' strings: */
#define S_FMT_BYTES         541         /* MCI_FORMAT_x + 533 */
#define S_FMT_SAMPLES       542

/* ---- one open device ---- */
#define MAXBUF  9                       /* buffer seconds: 2 to 9 */
#define ST_STOPPED  MCI_MODE_STOP
#define ST_PLAYING  MCI_MODE_PLAY
#define ST_RECORDING MCI_MODE_RECORD
#define ST_PAUSED   MCI_MODE_PAUSE

/** @brief A waveaudio device opened with an element (a file or "new"). */
typedef struct {
    UINT id;                            /**< the MCI device ID */
    BOOL element;                       /**< FALSE: "open waveaudio" alone */
    BOOL isnew;                         /**< no file yet (open new) */
    char path[144];                     /**< the file, full and upper case */
    PCMWAVEFORMAT fmt;
    HGLOBAL hdata;                      /**< the samples */
    DWORD len;                          /**< their bytes */
    DWORD pos;                          /**< the position, in bytes */
    DWORD tfmt;                         /**< MCI_FORMAT_* */
    UINT in, out;                       /**< devices: WAVE_MAPPER (-1) or n */
    UINT nbuf;                          /**< buffer seconds */
    HTASK task;                         /**< its mmTask */
    BOOL quit;                          /**< the task is to end */
    BOOL taskdone;                      /**< it has */
    UINT state;                         /**< ST_* */
    BOOL cuedin;                        /**< cue input: paused for recording */
    HWAVEOUT wo;
    HWAVEIN wi;
    HGLOBAL hhdr;                       /**< nbuf WAVEHDRs */
    LPWAVEHDR hdr;
    HGLOBAL hbuf[MAXBUF];
    DWORD bufsize;                      /**< bytes a buffer */
    DWORD cur;                          /**< next byte to queue (play) or
                                             where the next comes (record) */
    DWORD end;                          /**< where to stop; FFFFFFFF: none */
    DWORD start;                        /**< where this play or record began */
    UINT queued;                        /**< buffers with the device */
    HWND notify;                        /**< a play's or record's MCI_NOTIFY */
} DEV;

extern HINSTANCE mw_hinst;

#endif
