/**
 * @file printman.h
 * @brief w16 Print Manager: shared definitions (ARCHITECTURE.md 15.18).
 *
 * Windows 3.1's Print Manager, observed from outside: its window, texts and
 * settings, and what GDI's spooler and it say to each other (gdi/spool.c;
 * tests/apps/pmx.c). Works with Windows 3.1's GDI as with w16's.
 */
#ifndef W16_PRINTMAN_H
#define W16_PRINTMAN_H

#include <windows.h>
#include <shellapi.h>

int FAR PASCAL ShellAbout(HWND, LPCSTR, LPCSTR, HICON);   /* SHELL.22 */
DWORD FAR PASCAL GetSpoolJob(int, LONG);                  /* GDI.245 */

/* ---- resources; the menu's IDs as 3.1's (SNAP's dumpmenu) ---- */
#define IDI_PRINTMAN    1
#define IDM_MENU        1
#define IDA_ACCEL       1
#define IDD_NETOPTIONS  29
#define IDD_NETQUEUE    57
#define IDD_OTHERQUEUE  58

#define IDC_PAUSE       2
#define IDC_RESUME      3
#define IDC_DELETE      4
#define IDC_STATUS      5
#define IDM_HIGH        10
#define IDM_MEDIUM      11
#define IDM_LOW         12
#define IDM_ABOUT       24
#define IDM_EXIT        25
#define IDM_NETSETTINGS 29
#define IDM_CONTENTS    30
#define IDM_USEHELP     31
#define IDM_SEARCH      32
#define IDM_TIME        51
#define IDM_SIZE        52
#define IDM_REFRESH     54
#define IDM_NETQUEUE    57
#define IDM_OTHERQUEUE  58
#define IDM_ALWAYS      100
#define IDM_FLASH       101
#define IDM_IGNORE      102
#define IDM_SETUP       8001
#define IDM_CONNECT     8021

#define IDC_NETUPDATE   0x51            /* the dialogs' controls, as 3.1's */
#define IDC_NETDIRECT   0x52
#define IDC_NETNAME     0x5A
#define IDC_NETLIST     0x5B
#define IDC_NETHELP     0x5D
#define IDC_NETLABEL    0x68

/* strings */
#define IDS_TITLE       1
#define IDS_DISABLED    2
#define IDS_CLOSING     3
#define IDS_QUITDOC     4
#define IDS_OFFLINE     5
#define IDS_NOPAPER     6
#define IDS_TIMEOUT     7
#define IDS_NOPORT      8
#define IDS_NOPRINT     9
#define IDS_NOSPOOLFILE 10
#define IDS_PORTUSED    12
#define IDS_BADPORT     13
#define IDS_NOMAINCPL   11
#define IDS_STATE       20              /* + Q_* */
#define IDS_HEADER      30              /* "%1 on %2 [%3]" */
#define IDS_PRINTERIS   31
#define IDS_CURRENT     32
#define IDS_WAITING     33
#define IDS_NETPRINTERIS 34
#define IDS_SENDING     35
#define IDS_NETJOB      36
#define IDS_ONNET       37
#define IDS_NOTITLE     38
#define IDS_PARMS       39
#define IDS_NETSTATE    45              /* + WNPRQ_*; + 5: network error */
#define IDS_JOBSTATE    51              /* + WNPRJ_QS_* */
#define IDS_ERROR       55
#define IDS_WN          1000            /* + WN_* */

/* ---- the queues ---- */

#define MAXQUEUES       16
#define MAXJOBS         100

/* a queue's state */
#define Q_IDLE          0
#define Q_PRINTING      1
#define Q_PAUSED        2
#define Q_ALERT         3               /* a driver's message to be answered */
#define Q_STALLED       4               /* trouble, and the user chose Cancel */
#define Q_WAITING       5               /* another printer's queue has the port */

/** @brief A job in a queue. */
typedef struct job {
    struct job *next;
    HGLOBAL jcb;                        /* GDI's block for it */
    DWORD done;                         /* bytes printed */
    char title[32];
    char when[32];                      /* when it came, as shown */
    /* a job in a network's queue */
    WORD id, position, status;
    DWORD size;
} JOB;

/** @brief A printer and what is waiting for it. */
typedef struct {
    char port[64], name[32];
    int state;
    int njobs;
    JOB *jobs;                          /* the first is the one printed */
    /* the first job's printing */
    BOOL started;                       /* its output is open */
    BOOL asked;                         /* a box is up for it */
    WORD page;                          /* of its pages */
    int in;                             /* the page's file, -1 none */
    DWORD pos;                          /* read so far of it */
    WORD part;                          /* the next message of it, 1 on */
    DWORD base;                         /* 64K passed by the messages' places */
    BYTE *buf;                          /* a block read */
    int have, sent;                     /* bytes in it, gone */
    int out;                            /* file or port, -1 none */
    BOOL comm;                          /* it is a COM or LPT port */
    BOOL some;                          /* the port has taken something */
    DWORD since;                        /* its last progress */
    char *message;                      /* a driver's message (Q_ALERT) */
    /* the network's (net.c) */
    char remote[80];                    /* the queue its port goes to, or "" */
    BOOL netlist;                       /* the network's jobs are listed */
    BOOL watched;
    WORD netstate, neterr;              /* WNPRQ_*; why it cannot be read */
    int nnet;
    JOB *net;                           /* its jobs that are the user's */
    BOOL sending;                       /* out is the network driver's file */
} QUEUE;

extern QUEUE queues[MAXQUEUES];
extern int nqueues;

/* what is listed of a queue */
#define LIST(q) ((q)->netlist ? (q)->net : (q)->jobs)
#define ROWS(q) ((q)->netlist ? (q)->nnet : (q)->njobs)

/* ---- queue.c ---- */
void queues_load(void);
LONG job_new(HGLOBAL jcb, int port);
void job_gone(HGLOBAL jcb);
void job_drop(QUEUE *q, JOB *j);
void jobs_drop_all(void);
BOOL queue_step(QUEUE *q);
int jobs_left(void);
DWORD job_size(const JOB *j);
void queue_alert_answer(QUEUE *q, BOOL go_on);

/* ---- port.c ---- */
int port_open(QUEUE *q);
int port_write(QUEUE *q, const BYTE *p, int n, int *trouble);
BOOL port_empty(QUEUE *q);
void port_close(QUEUE *q, BOOL flush);

/* ---- net.c ---- */
extern BOOL net_update, net_direct;
FARPROC net_fn(LPCSTR name);
WORD net_caps(int i);
BOOL net_can_look(void);
void net_text(WORD err, char *d, int size);
void net_error(HWND owner, WORD err);
void net_look(QUEUE *q);
void net_open(void);
void net_close(void);
void net_command(QUEUE *q, JOB *j, int id);
int net_dialog(int id, DLGPROC proc, LPARAM lp);
void net_view(QUEUE *q);
BOOL FAR PASCAL __export NetOptionsDlg(HWND, UINT, WPARAM, LPARAM);

/* ---- main.c ---- */
extern int selq;
extern JOB *selj;
extern BOOL network;
extern UINT help_msg;
int box(HWND owner, LPCSTR s, LPCSTR cap, UINT flags);
void string(char *d, int size, int id, LPCSTR a1, LPCSTR a2, LPCSTR a3);
void time_text(char *d, int year, int mon, int day, int h, int m);
void help_topic(int id);
extern HINSTANCE inst;
extern HWND wnd;
void show_queue(QUEUE *q);
void show_status(void);
void trouble(QUEUE *q, int id);
void port_error(QUEUE *q, int id);
void temp_error(QUEUE *q);
void driver_message(QUEUE *q);
void spooler_status(void);
void now_text(char *d);

#endif
