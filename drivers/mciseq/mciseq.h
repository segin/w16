/**
 * @file mciseq.h
 * @brief w16's MCISEQ.DRV: the MCI driver for MIDI files (definitions).
 *
 * Sources: the Multimedia Programmer's Guide (the MCI commands, their
 * parameter blocks and flags, the sequencer device type), the Multimedia
 * DDK's installable-driver and MCI-driver interface, the Standard MIDI
 * File 1.0 format and the RIFF RMID form; what each command answers was
 * observed on Windows 3.1's MCISEQ.DRV with the MCI probe
 * (tests/mmsystem/mci/seq1.txt, seq2.txt; drivers/mciseq/README.md).
 */
#ifndef MCISEQ_H
#define MCISEQ_H

#include <windows.h>
#include <mmsystem.h>
#include <string.h>

#define MCI_OPEN_DRIVER     0x0801
#define MCI_CLOSE_DRIVER    0x0802

/** @brief What MMSYSTEM passes with DRV_OPEN for an MCI device. */
typedef struct {
    WORD wDeviceID;
    LPCSTR lpstrParams;
    WORD wCustomCommandTable;
    WORD wType;
} OPENDRV;

UINT FAR PASCAL mciDriverYield(UINT);
BOOL FAR PASCAL mciDriverNotify(HWND, UINT, UINT);
BOOL FAR PASCAL mciSetDriverData(UINT, DWORD);
DWORD FAR PASCAL mciGetDriverData(UINT);
UINT FAR PASCAL mmTaskCreate(FARPROC, HTASK FAR *, DWORD);
UINT FAR PASCAL mmTaskBlock(HTASK);
BOOL FAR PASCAL mmTaskSignal(HTASK);
void FAR PASCAL mmTaskYield(void);
void FAR PASCAL hmemcpy(void _huge *, const void _huge *, long);

/** @brief The one-shot timer's callback (mstimer.c, a fixed segment): the
 *  device's task signalled. */
void FAR PASCAL ms_timecb(UINT id, UINT msg, DWORD user, DWORD r1, DWORD r2);

#define MCIRES(v, id)       ((DWORD)(WORD)(v) | ((DWORD)(WORD)(id) << 16))
#define MCI_RESOURCE_RETURNED 0x00010000L
#define MCI_COLONIZED4_RETURN 0x00040000L
#define S_TRUE              532
#define S_FALSE             531

/* the sequencer's values and the strings MMSYSTEM shows for them */
#define SEQ_DIV_PPQN        1216        /* MCI_SEQ_DIV_PPQN .. SMPTE_30 */
#define SEQ_FORMAT_SONGPTR  0x4001
#define SEQ_FILE            0x4002
#define SEQ_MIDI            0x4003
#define SEQ_SMPTE           0x4004
#define SEQ_NONE            0xFFFD
#define SEQ_MAPPER          0xFFFF
#define S_SONGPTR           1225
#define S_FILE              1222
#define S_NONE              1226
#define S_MAPPER            1227

/* MCI_SEQ_STATUS_* and MCI_SEQ_SET_* (flags): mmsystem.h */

/** @brief MCI_SEQ_SET_PARMS (Multimedia Programmer's Guide). */
typedef struct {
    DWORD dwCallback;
    DWORD dwTimeFormat;
    DWORD dwAudio;
    DWORD dwTempo;
    DWORD dwPort;
    DWORD dwSlave;
    DWORD dwMaster;
    DWORD dwOffset;
} SEQSET;

/** @brief One event of the merged, time-ordered list. */
typedef struct {
    DWORD tick;
    DWORD msg;          /**< a short message; FF000000 | tempo for a tempo
                             change; F0000000 | n for system exclusive n */
} EVENT;

#define EV_TEMPO    0xFF000000UL
#define EV_SYSEX    0xF0000000UL

/** @brief A tempo change: from tick on, usq microseconds a quarter note;
 *  us the time at tick. */
typedef struct {
    DWORD tick, usq, us;
} TEMPO;

/** @brief A sequencer device opened with a MIDI file. */
typedef struct {
    UINT id;
    BOOL element;
    char path[144];
    HGLOBAL hfile;                      /**< the file's bytes */
    HGLOBAL hev;                        /**< EVENTs */
    DWORD nev;
    HGLOBAL htempo;                     /**< TEMPOs: times as 3.1 reports them */
    UINT ntempo;
    HGLOBAL htrue;                      /**< TEMPOs: the music's own times */
    UINT ntrue;
    HGLOBAL hsx;                        /**< system exclusive: offsets */
    UINT nsx;                           /**< into the file and lengths */
    WORD div;                           /**< the header's division */
    BOOL smpte;                         /**< SMPTE division */
    DWORD fps, tpf;                     /**< frames a second, ticks a frame */
    DWORD lenticks;                     /**< the song's end */
    DWORD offset;                       /**< the SMPTE offset (packed) */
    DWORD lastusq;                      /**< the file's last tempo */
    DWORD pos;                          /**< position in ticks */
    DWORD tfmt;
    UINT port;                          /**< SEQ_MAPPER, SEQ_NONE or n */
    UINT slave, master;
    DWORD tempo;                        /**< set tempo (BPM), 0: the file's */
    HTASK task;
    BOOL quit, taskdone;
    UINT state;                         /**< MCI_MODE_* */
    HMIDIOUT mo;
    DWORD cur;                          /**< next event to play */
    DWORD from, to;                     /**< the play's range in ticks */
    DWORD t0;                           /**< timeGetTime when it began */
    DWORD us0;                          /**< the time of `from` */
    UINT timer;
    HWND notify;
    BYTE notes[16][16];                 /**< notes sounding: a bit each */
} DEV;

extern HINSTANCE ms_hinst;

#endif
