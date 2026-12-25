/**
 * @file ndis.h
 * @brief w16's NDIS.386 (NDIS, device 0028h): what stands between network
 * cards' drivers and protocols, NDIS 3.0 as Windows for Workgroups 3.11 has it
 * (ARCHITECTURE.md 12.40). What its parts share, and what the drivers see:
 * all structures without gaps, the strings single bytes.
 *
 * ndisd.asm   the DDB, the service table, entry points, dynamic links
 * core.c      cards, protocols, what connects them; packets and buffers
 * config.c    PROTOCOL.INI, files, the log NDISLOG.TXT
 * hw.c        interrupts, timers, waiting, memory
 */
#ifndef W16_NDIS_H
#define W16_NDIS_H
#include "w16vxd.h"
#pragma data_seg("_TEXT", "CODE")

typedef vu32 STATUS;
#define ST_OK           0x00000000
#define ST_PENDING      0x00000103
#define ST_FAILURE      0xC0000001
#define ST_RESOURCES    0xC000009A
#define ST_CLOSING      0xC0010002
#define ST_VERSION      0xC0010004
#define ST_CHARS        0xC0010005
#define ST_NOADAPTER    0xC0010006
#define ST_OPENFAILED   0xC0010007

typedef void (__cdecl *PROC)(void *, ...);  /* a driver's procedure */
typedef STATUS (__cdecl *SPROC)(void *, ...);
#pragma pack(1)
struct str { vu16 len, max; char *p; };         /* NDIS_STRING: its last 0 is counted */
/** whose settings are meant: a card's driver gets it with each card, a
    protocol makes its own */
struct where { struct str *section; void *none; };
struct buffer { vu32 none; struct buffer *next; vu8 *va; struct pool *pool; vu32 len; };
struct packet { vu32 none, pages, total; struct buffer *head, *tail; struct pool *pool; vu32 count, mac[7]; };
struct pool { vu32 none[2]; void *free; vu32 size; };
struct param { vu32 type; union { vu32 n; struct str s; } u; };
struct mac_chars { vu8 major, minor; vu32 none; SPROC open, close, send, transfer, reset, request, statistics; PROC unload; SPROC add; PROC remove; struct str name; };
struct prot_chars { vu8 major, minor; vu32 none; PROC opened, closed, sent, transferred, reset, requested; SPROC receive; PROC received, status, status_done; struct str name; };
struct request { vu32 mac[4], type, oid; void *buf; vu32 len, done, needed; };
struct timer { vu32 handle; PROC fn; void *ctx; };
struct intr { vu16 flags, pad; void *ctx; vu32 (__cdecl *isr)(void *); PROC dpc; vu32 irq; struct intr *next; };
#define INT_PENDING 1                   /* its deferred part is to run */
#define INT_SHARED  2
#pragma pack()

struct open;
/** a card's driver */
struct mac { struct mac *next; struct mac_chars c; void *ctx; struct adapter *adapters; };
/** a card */
struct adapter { struct adapter *next, *sibling; struct mac *mac; void *ctx, *info, *shutctx; PROC shutdown; struct open *opens; char name[64]; };
/** a protocol */
struct protocol { struct protocol *next; struct prot_chars c; struct open *opens; };
/** a protocol on a card: the binding both know by this address. The first
 *  fields where Microsoft's are */
#pragma pack(1)
struct open { vu32 none; struct mac *mac; void *macbind; struct adapter *adapter; struct protocol *prot; void *ctx; struct open *anext, *pnext; vu8 closing; };
#pragma pack()

vu32 flags_cli(void);
#pragma aux flags_cli = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
void flags_back(vu32 f);
#pragma aux flags_back = "push eax" "popfd" "cld" parm [eax] modify exact [];
#define lock() flags_cli()
/** @brief A service with registers, interrupts as they were afterwards. */
void svc(void (__cdecl *f)(struct vregs *), struct vregs *r);
void *alloc(vu32 n);                    /* zeroed; 0: none */
void mfree(void *p);
void copy(void *d, const void *s, vu32 n);
void zero(void *d, vu32 n);
char up(char c);
int samestr(const char *a, const char *b);      /* large and small letters alike */
void upper(char *to, const char *from, vu32 size);

/* config.c */
extern int started, ending;             /* Init_Complete, Sys_VM_Terminate have been */
int config_read(void);                  /* PROTOCOL.INI; 0: there is none */
const char *config_get(const char *sec, const char *key);       /* 0: not there */
void config_free(void);
/** @brief A value's words, each with its 0 and one more at the end. */
char *words(const char *v);
void log_line(const char *s);           /* NDISLOG.TXT; 0: begins anew */

/* hw.c */
void hw_init(void);
/* NDIS_TRACE (a build for tests): what drivers ask for, on COM1. %s a string,
   %x a number, %b 16 bytes at an address */
#ifdef NDIS_TRACE
void trace(const char *f, ...);
#else

#define trace(...)
#endif
#endif
