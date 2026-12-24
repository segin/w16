/**
 * @file ws.h
 * @brief w16's WINSOCK.DLL: what its parts share (ARCHITECTURE.md 12.36).
 *
 * entry.asm  the library's entry, WEP, calls to the virtual devices
 * sock.c     tasks, sockets, waiting, select, WSAAsyncSelect
 * names.c    names and addresses: tables, DNS, NetBIOS, the cache
 *
 * Large model, SS is not DS: whatever has its address taken lies on the
 * caller's stack or in global memory. Every export loads DS.
 */
#ifndef W16_WS_H
#define W16_WS_H
#include <windows.h>

typedef WORD SOCK;
#define NOSOCK          0xFFFF
#define WSAPI             FAR PASCAL __loadds

/* errors */
#define EINTR           10004
#define EFAULT          10014
#define EINVAL          10022
#define EMFILE          10024
#define EWOULDBLOCK     10035
#define EINPROGRESS     10036
#define ENOTSOCK        10038
#define EOPNOTSUPP      10045
#define EAFNOSUPPORT    10047
#define ENETDOWN        10050
#define ENOBUFS         10055
#define ETIMEDOUT       10060
#define ESYSNOTREADY    10091
#define EVERNOTSUPP     10092
#define ENOTINIT        10093
#define EHOSTNOTFOUND   11001
#define ETRYAGAIN       11002
#define ENORECOVERY     11003
#define ENODATA         11004

#define OOB             1
#define PEEK            2
#define DONTROUTE       4

#pragma pack(1)
typedef struct { short family; WORD port; DWORD ip; char zero[8]; } ADDR;
typedef struct { LPSTR name; LPSTR FAR *aliases; short type, length; LPSTR FAR *list; } HOSTENT;
typedef struct { LPSTR name; LPSTR FAR *aliases; short number; } PROTOENT;
typedef struct { LPSTR name; LPSTR FAR *aliases; WORD port; LPSTR proto; } SERVENT;
typedef struct { LPSTR name; LPSTR FAR *aliases; short type; DWORD net; } NETENT;
typedef struct { WORD version, high; char descr[257], status[129]; WORD maxsock, maxdg; LPSTR vendor; } WSADATA;

/** what a program asks WSASRV.EXE for; the message 1401h's lParam */
typedef struct {
    LPVOID next, prev;                  /* the server's */
    WORD handle, op;                    /* 1 by address, 2 by name */
    HWND wnd; WORD msg;
    LPSTR what; WORD len, type;
    LPSTR buf; WORD buflen;
    HTASK task;
} REQUEST;
#define SRV_CLASS "WSASRV"
#define SRV_TITLE "Windows Sockets Asynchronous Request Server"
#define WM_REQUEST 0x1401
#define WM_CANCEL  0x1402
#define WM_EXITED  0x1403
#pragma pack()

#define MAXALIAS 34
#define MAXIP    35
#define TEXTMAX  1024
/** names and addresses found, without pointers in it */
typedef struct {
    int nip, nalias;
    DWORD ip[MAXIP];
    WORD name, alias[MAXALIAS];         /* places in text */
    WORD used;
    char text[TEXTMAX];
} FOUND;

/** a program that called WSAStartup; global memory that does not move: the
    virtual device writes status and done */
typedef struct task {
    struct task FAR *next;
    HTASK task;
    int starts;
    DWORD status;                       /* (these two together: the device's) */
    BYTE done, pad;
    BOOL waiting, cancelled, timedout, naming, namecancel;
    BOOL (FAR PASCAL *hook)(void);
    int error;
    char ntoa[20];
    /* what the get... functions return */
    HOSTENT host; LPSTR hostalias[MAXALIAS + 1]; LPSTR hostlist[MAXIP + 1];
    FOUND found;
    LPSTR alias[MAXALIAS + 1];          /* of the three below: each call's until the next of its kind */
    PROTOENT proto; LPSTR protoalias[MAXALIAS + 1]; char protoline[270];
    SERVENT serv; LPSTR servalias[MAXALIAS + 1]; char servline[270];
    NETENT net; LPSTR netalias[MAXALIAS + 1]; char netline[270];
} TASK;

/* sock.c */
extern DWORD wsock;                     /* WSOCK.386's entry, 0: none */
TASK FAR *me(BOOL make);                /* this program's, or 0 */
TASK FAR *enter(BOOL blocking);         /* the same, checked: 0 with the error set */
int fail(TASK FAR *t, int error);       /* sets it; -1 */
DWORD tick_after(DWORD ms);
int WSAPI WSASTARTUP(WORD version, WSADATA FAR *d);
SOCK WSAPI SOCKET(int af, int type, int proto);
int WSAPI CLOSESOCKET(SOCK s);
int WSAPI CONNECT(SOCK s, ADDR FAR *a, int len);
int WSAPI SEND(SOCK s, LPSTR buf, int len, int flags);
int WSAPI RECV(SOCK s, LPSTR buf, int len, int flags);
DWORD WSAPI WSCONTROL(DWORD proto, DWORD action, LPVOID in, DWORD FAR *inlen, LPVOID out, DWORD FAR *outlen);
DWORD WSAPI INET_ADDR(LPCSTR s);
int wait_read(SOCK s, DWORD ms);        /* 1 something is there, 0 time is up, -1 */
WORD swap16(WORD v);
#pragma aux swap16 = "xchg al, ah" parm [ax] value [ax] modify exact [ax];
DWORD swap32(DWORD v);
#pragma aux swap32 = "xchg al, dh" "xchg ah, dl" parm [dx ax] value [dx ax] modify exact [ax dx];

/* names.c */
void names_end(void);
void async_start(void);                 /* WSASRV.EXE runs from now on */

/* entry.asm */
DWORD __cdecl far vxd_entry(WORD id);
WORD __cdecl far vxd_call(DWORD entry, WORD ax, WORD cx, void FAR *esbx, WORD di);
void __cdecl far netbios(void FAR *ncb);
#endif
