/* vcomm.h - what w16's VCOMM.386, SERIAL.386 and LPT.386 share (Windows for
 * Workgroups 3.11's 32-bit communications: ARCHITECTURE.md 12.33). VCOMM's
 * structures are an interface: port drivers and VCOMM's clients of other
 * makers have them too, so every field that crosses it is where Windows for
 * Workgroups' are (a clean-room specification, checked with the probe
 * VXO.386 between Microsoft's drivers).
 */
#ifndef VCOMM_H
#define VCOMM_H
#include "w16vxd.h"

#define NULL ((void *)0)

/* the serial driver's errors (the SDK's IE_ and CE_ values) */
#define IE_BADID     (-1)
#define IE_OPEN      (-2)
#define IE_NOPEN     (-3)
#define IE_MEMORY    (-4)
#define IE_DEFAULT   (-5)
#define IE_INVALID   (-6)       /* a function the port driver does not have */
#define IE_HARDWARE  (-10)
#define IE_BYTESIZE  (-11)
#define IE_BAUDRATE  (-12)
#define IE_EXTINVALID (-20)
#define CE_RXOVER    0x0001
#define CE_OVERRUN   0x0002
#define CE_RXPARITY  0x0004
#define CE_FRAME     0x0008
#define CE_BREAK     0x0010
#define CE_TXFULL    0x0100
#define CE_PTO       0x0100     /* a parallel port's time-out */
#define CE_IOE       0x0400
#define CE_DNS       0x0800
#define CE_OOP       0x1000

/* events (the SDK's EV_ values; the high ones are the lines' states) */
#define EV_RXCHAR    0x0001
#define EV_RXFLAG    0x0002
#define EV_TXEMPTY   0x0004
#define EV_CTS       0x0008
#define EV_DSR       0x0010
#define EV_RLSD      0x0020
#define EV_BREAK     0x0040
#define EV_ERR       0x0080
#define EV_RING      0x0100
#define EV_PERR      0x0200
#define EV_CTSS      0x0400
#define EV_DSRS      0x0800
#define EV_RLSDS     0x1000
#define EV_RINGTE    0x2000
#define EV_TXCHAR    0x4000

/* what a notification is about (the SDK's CN_ values) */
#define CN_RECEIVE   0x01
#define CN_TRANSMIT  0x02
#define CN_EVENT     0x04

#pragma pack(1)
struct dcb {                    /* 30h bytes */
    vu32 length, baud, flags, xon_lim, xoff_lim;
    vu16 res1;                  /* 14 */
    vu8  byte_size, parity, stop_bits, xon, xoff, err_char, eof_char, evt_char, evt_char2, res2;
    vu32 rls_timeout, cts_timeout, dsr_timeout, tx_delay;       /* 20 */
};
/* dcb.flags: Windows 3.1's DCB's bits as they are */
#define DF_BINARY    0x0001
#define DF_RTSDIS    0x0002
#define DF_PARITY    0x0004
#define DF_CTSOUT    0x0008
#define DF_DSROUT    0x0010
#define DF_DTRDIS    0x0080
#define DF_OUTX      0x0100
#define DF_INX       0x0200
#define DF_PECHAR    0x0400
#define DF_NULL      0x0800
#define DF_CHEVT     0x1000
#define DF_DTRFLOW   0x2000
#define DF_RTSFLOW   0x4000

struct comstat32 { vu32 flags, in_queue, out_queue; };

/* the first part of every port's structure: its driver allocates it,
 * VCOMM and its clients read it */
struct portdata {
    vu16 length, version;       /* 00 94h, 0100h */
    vu32 *functions;            /* 04 the driver's (PF_ below) */
    vu32 n_functions;           /* 08 */
    vu32 last_error;            /* 0C */
    vu32 res1;
    vu32 user_proc;             /* 14 the API's notification: a far procedure of the program's */
    vu32 res2[2];
    vu32 user_ref;              /* 20 */
    vu32 res3;
    vu32 user_events;           /* 28 what it has not been told yet (CN_) */
    vu32 user_vm;               /* 2C */
    vu32 event_word;            /* 30 */
    vu32 comm_error;            /* 34 */
    vu8  msr_shadow;            /* 38 */
    vu16 user_pending;          /* 39 bit 0: the call is on its way */
    vu8  lost;                  /* 3B bit 0: a DOS box has the port (VCD sets it) */
    vu32 in_buf, in_size, out_buf, out_size;    /* 3C */
    vu32 in_count, in_get, in_put;              /* 4C */
    vu32 out_count, out_get, out_put;           /* 58 */
    vu32 valid;                 /* 64 PORT_VALID while the port is open */
    vu32 res4[8];
    vu32 last_receive;          /* 88 (Get_Last_Updated_System_Time) */
    vu32 res5[2];
};                              /* 94 */
#pragma pack()
#define PORT_VALID   0x534D5446u        /* "FTMS" */

/* the functions, by index */
#define PF_SETSTATE     0       /* (port, DCB, which fields) */
#define PF_GETSTATE     1       /* (port, DCB) */
#define PF_SETUP        2       /* (port, receive buffer, size, transmit buffer, size, 0) */
#define PF_TXCHAR       3       /* (port, a byte to go first) */
#define PF_CLOSE        4       /* (port) */
#define PF_QUEUESTATUS  5       /* (port, comstat32) */
#define PF_CLEARERROR   6       /* (port, comstat32, &errors) */
#define PF_MSRSHADOW    7       /* (port, a byte kept up to date) */
#define PF_PROPERTIES   8       /* (port, COMMPROP) */
#define PF_ESCAPE       9       /* (port, function, in, &out) */
#define PF_PURGE        10      /* (port, 0 what waits to go, 1 what came) */
#define PF_SETEVENTS    11      /* (port, mask, the event word's place) */
#define PF_GETEVENTS    12      /* (port, bits to clear, &events) */
#define PF_WRITE        13      /* (port, buffer, n, &written) */
#define PF_READ         14      /* (port, buffer, n, &read) */
#define PF_NOTIFY       15      /* (port, procedure, reference) */
#define PF_READCB       16      /* (port, how many bytes, procedure, reference) */
#define PF_WRITECB      17      /* (port, below how many, procedure, reference) */
#define PF_MODEMSTATUS  18      /* (port, &the modem status) */
#define N_FUNCTIONS     19

/* a port driver's client told of something (vcomm.inc, NOTIFIER) */
void __cdecl notify(vu32 (__cdecl *proc)(struct portdata *p, ...), struct portdata *p, vu32 ref, vu32 event, vu32 detail);

typedef vu32 (__cdecl *portfn)(struct portdata *p, ...);

static void clr(struct vregs *r)
{
    vu32 *p = (vu32 *)r, i;
    for (i = 0; i < sizeof(*r) / 4; i++) p[i] = 0;
}
#endif
