/**
 * @file cfb.h
 * @brief w16's STORAGE.DLL, the parts without Windows: compound files
 *        ([MS-CFB]) on anything that reads and writes bytes, and
 *        transactions over them (ARCHITECTURE.md 16.15).
 *
 * tests/cfbtest.c builds them on the host (CFB_HOST) too.
 */
#ifndef W16_CFB_H
#define W16_CFB_H

#ifdef CFB_HOST
#include <stdint.h>
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t  u8;
typedef uintptr_t eid;          /* an element: a number, or a pointer of trans.c's */
#define FAR
#else
#include <windows.h>
typedef unsigned long  u32;
typedef unsigned short u16;
typedef unsigned char  u8;
typedef unsigned long  eid;
#endif

typedef u32 HR;
#define OK              0x00000000uL
#define E_FUNCTION      0x80030001uL
#define E_NOTFOUND      0x80030002uL
#define E_ACCESS        0x80030005uL
#define E_MEMORY        0x80030008uL
#define E_READFAULT     0x8003001EuL
#define E_EXISTS        0x80030050uL
#define E_FULL          0x80030070uL
#define E_HEADER        0x800300FBuL
#define E_OLDFORMAT     0x80030104uL
#define E_OLDDLL        0x80030105uL
#define BAD(h)          (((h) & 0x80000000uL) != 0)

#define NONE            0xFFFFFFFFuL    /* no sector, no entry; a free one in the tables */
#define CHAIN_END       0xFFFFFFFEuL
#define FAT_SECT        0xFFFFFFFDuL
#define DIF_SECT        0xFFFFFFFCuL
#define SECT_MAX        0xFFFFFFFAuL
#define SECT            512
#define CUTOFF          4096uL          /* streams below it are in the small ones' stream */
#define NAMELEN         32              /* with its NUL */

#define T_STORAGE       1
#define T_STREAM        2
#define T_ROOT          5

/** What a compound file is on. */
struct io {
    HR (*read)(struct io FAR *, u32 at, void FAR *buf, u32 n, u32 FAR *got);
    HR (*write)(struct io FAR *, u32 at, const void FAR *buf, u32 n);
    HR (*resize)(struct io FAR *, u32 size);
    HR (*size)(struct io FAR *, u32 FAR *size);
    HR (*flush)(struct io FAR *);
    u8 grows;                       /* a write at its end makes it longer */
};

/** What is known of an element. */
struct info {
    u8  type;
    char name[NAMELEN];
    u8  clsid[16];
    u32 bits, ctime[2], mtime[2], size;
};
#define I_CLSID 1
#define I_BITS  2
#define I_CTIME 4
#define I_MTIME 8

/** A tree of storages and streams: a file's (cfb.c), or one with changes of its
 * own over another (trans.c). Elements are known by an eid that stays theirs. */
struct store {
    const struct storeops FAR *op;
};
struct storeops {
    HR (*find)(struct store FAR *, eid dir, const char FAR *name, eid FAR *e);
    /** the first child whose name is after the given one (0: the very first) */
    HR (*after)(struct store FAR *, eid dir, const char FAR *name, eid FAR *e);
    HR (*create)(struct store FAR *, eid dir, const char FAR *name, int type, eid FAR *e);
    HR (*remove)(struct store FAR *, eid dir, eid e);       /* with all in it */
    HR (*rename)(struct store FAR *, eid dir, eid e, const char FAR *name);
    HR (*get)(struct store FAR *, eid e, struct info FAR *);
    HR (*set)(struct store FAR *, eid e, const struct info FAR *, int what);
    HR (*read)(struct store FAR *, eid e, u32 at, void FAR *buf, u32 n, u32 FAR *got);
    HR (*write)(struct store FAR *, eid e, u32 at, const void FAR *buf, u32 n);
    HR (*resize)(struct store FAR *, eid e, u32 size);
};

/* ---- cfb.c ---- */
#define PAGES   12
struct page {
    u32 sec, used;
    u8  dirty, buf[SECT];
};
/** A chain of sectors, and where in it one was last; mark, msec: where it was
 * made longer last, as what comes next is written there. */
struct chain {
    u32 start, index, sec, mark, msec;
};
struct cfb {
    struct store s;
    struct io FAR *io;
    u32 iosize, clock;
    u32 nfat, minifat, nminifat, dif, ndif, sig;
    struct chain dir, mini, root;   /* the directory, the small streams' table, and their data */
    struct chain last;              /* the long stream used last */
    u32 rootsize, ndir;
    u32 fat0[109];
    u32 FAR *difs; u32 maxdifs;     /* the DIFAT's sectors */
    u32 hint, minihint, dirhint;    /* nothing is free below */
    u8  changed;                    /* since the last cfb_flush */
    u8  cow;                        /* between cfb_begin and cfb_end */
    u8  FAR *old[128];              /* the sectors of the state in the file: 4,096 bytes a piece */
    struct page FAR *pg[PAGES];
};
HR cfb_create(struct cfb FAR *c, struct io FAR *io);
HR cfb_open(struct cfb FAR *c, struct io FAR *io);
HR cfb_flush(struct cfb FAR *c, int hard);      /* hard: the io's flush too */
void cfb_close(struct cfb FAR *c);              /* its memory; nothing is written */
HR cfb_begin(struct cfb FAR *c);                /* changes from now on leave the file's state alone */
HR cfb_end(struct cfb FAR *c, int hard);        /* they are the file's state now */
HR cfb_abort(struct cfb FAR *c);                /* they never were */
/* chains without an entry, as trans.c's scratch file has them */
HR cfb_rw(struct cfb FAR *c, struct chain FAR *h, u32 at, void FAR *buf, u32 n, int write);
HR cfb_length(struct cfb FAR *c, struct chain FAR *h, u32 from, u32 to, u32 clear);
int name_cmp(const char FAR *a, const char FAR *b);

/* ---- trans.c ---- */
struct ent;
struct trans {
    struct store s;
    struct store FAR *under;
    eid dir;                        /* our root there */
    struct cfb FAR *scratch;
    struct ent FAR *root;
    u8  changed;
};
HR trans_open(struct trans FAR *t, struct store FAR *under, eid dir, struct cfb FAR *scratch);
#define TRANS_ROOT(t) ((eid)(t)->root)
HR trans_commit(struct trans FAR *t);           /* written under; trans_settle then */
void trans_settle(struct trans FAR *t, int done);       /* done: what was written counts */
void trans_revert(struct trans FAR *t);
void trans_close(struct trans FAR *t);
HR copy_tree(struct store FAR *from, eid a, struct store FAR *to, eid b);

/* ---- from whoever uses them ---- */
void FAR *mem_get(u32 n);           /* zeroed; 0 when there is none */
void mem_free(void FAR *p);
void time_now(u32 FAR *t);          /* a FILETIME */
void fcopy(void FAR *d, const void FAR *s, unsigned n);
void fzero(void FAR *d, unsigned n);
#ifdef CFB_HOST
#define far_add(p, n) ((u8 *)(p) + (n))
#else
u8 FAR *far_add(void FAR *p, u32 n);    /* across segments: selectors 8 apart */
#endif

#endif
