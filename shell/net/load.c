/**
 * @file load.c
 * @brief NET.EXE: device drivers loaded after DOS has started, as DEVICE= in
 * CONFIG.SYS does it (ARCHITECTURE.md 15.27).
 */
#include <dos.h>
#include <i86.h>
#include <io.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "net.h"
#include "load.h"

extern void jump_high(unsigned psp, unsigned ss, unsigned sp, unsigned cs, unsigned ip);
extern void call_driver(void far *request, unsigned segment, unsigned strategy, unsigned routine);
extern void call_protman(void far *request, unsigned seg, unsigned off, unsigned its_ds);

static union REGS r;
static struct SREGS s;

/** @brief INT 21h with ES. @return an error */
static int dos_es(unsigned es)
{
    segread(&s);
    s.es = es;
    int86x(0x21, &r, &r, &s);
    return r.x.cflag ? r.x.ax : 0;
}

static int resize(unsigned segment, unsigned paragraphs)
{
    r.h.ah = 0x4A;
    r.x.bx = paragraphs;
    return dos_es(segment);
}

static void strategy(unsigned how)
{
    r.x.ax = 0x5801;
    r.x.bx = how;
    intdos(&r, &r);
}

/** @brief @return the block's segment, 0: not enough memory */
static unsigned allocate(unsigned paragraphs)
{
    r.h.ah = 0x48;
    r.x.bx = paragraphs;
    intdos(&r, &r);
    return r.x.cflag ? 0 : r.x.ax;
}

static void release(unsigned segment)
{
    r.h.ah = 0x49;
    dos_es(segment);
}

/* ---- out of the way ---- */

#define MOVED 0x5716
/* (in the program segment, where nothing of DOS's is: 5716h, the segment, its size) */
static unsigned far *mark(void) { return MK_FP(_psp, 0x4A); }

/* (a program segment starts as a copy of the parent's: it counts only where the code is up there) */
static int mark_set(void) { return mark()[0] == MOVED && FP_SEG((void far *)jump_high) >= mark()[1]; }

/** @brief DOS keeps what was set for the next program, too. */
static void strategy_back(void) { strategy(0); }

void low_memory(int on) { if (mark_set()) strategy(on ? 0 : 2); }

int go_high(const char *self)
{
    static struct { unsigned id, last, pages, relocations, head, least, most, ss, sp, sum, ip, cs; } h;
    struct { unsigned at, by; } where;
    unsigned size, top = *(unsigned far *)MK_FP(_psp, 2), n;
    int f;
    if (mark_set()) {                   /* it has been done: the memory below is given back */
        /* (first cut where this copy begins: DOS makes a free block of the rest, which is ours) */
        if (resize(_psp, mark()[1] - 1 - _psp)) return 8;
        *(unsigned far *)MK_FP(mark()[1] - 1, 1) = _psp;
        resize(_psp, 0x10);
        atexit(strategy_back);
        strategy(2);
        return 0;                       /* (what else this program needs comes from the top, too) */
    }
    if (_dos_open(self, 0, &f)) return 2;
    _dos_read(f, &h, sizeof h, &n);
    _dos_close(f);
    if (h.id != 0x5A4D) return 0;
    size = h.pages * 32 - h.head + h.least;
    if (size < h.ss + 0x1001) size = h.ss + 0x1001;     /* (the C library's start wants its data segment whole) */
    if (resize(_psp, top - _psp)) { resize(_psp, size + 0x10); return 0; }      /* (something is above: it stays here) */
    where.at = where.by = top - size;    /* (its memory block's head is before it) */
    if (where.at < _psp + size + 0x100) { resize(_psp, size + 0x10); return 0; }   /* (no room for two: it stays, too) */
    r.x.ax = 0x4B03;
    r.x.dx = FP_OFF(self);
    r.x.bx = FP_OFF(&where);
    segread(&s);
    s.ds = FP_SEG(self);
    s.es = FP_SEG(&where);
    int86x(0x21, &r, &r, &s);
    if (r.x.cflag) { size = r.x.ax; resize(_psp, h.ss + 0x1011); return size; }
    mark()[0] = MOVED;
    mark()[1] = where.at;
    mark()[2] = size;
    jump_high(_psp, where.at + h.ss, h.sp, where.at + h.cs, h.ip);
    return 0;
}

/* ---- a driver ---- */

#pragma pack(push, 1)
struct header { struct header far *next; unsigned attributes, strategy, routine; char name[8]; };

/** @brief INIT, as DOS asks a driver */
struct request {
    unsigned char length, unit, command;
    unsigned status;
    char reserved[8];
    unsigned char units;
    void far *end;
    char far *line;
    unsigned char drive;
};
#pragma pack(pop)

/** @brief The blocks of memory that are this program's. With 0: noted down; else those that are
 * new since then get another owner, so that they stay when this program ends. */
static void own_blocks(unsigned owner)
{
    static unsigned known[24];
    static int n;
    unsigned at;
    char far *mcb;
    int i;
    if (!owner) n = 0;
    r.h.ah = 0x52;
    dos_es(0);
    for (at = *(unsigned far *)MK_FP(s.es, r.x.bx - 2); ; at += *(unsigned far *)(mcb + 3) + 1) {
        mcb = MK_FP(at, 0);
        if (*(unsigned far *)(mcb + 1) == _psp) {
            for (i = 0; i < n && known[i] != at; i++) ;
            if (!owner) { if (n < 24) known[n++] = at; }
            else if (i == n) *(unsigned far *)(mcb + 1) = owner;
        }
        if (*mcb != 'M') break;
    }
}

int load_driver(const char *command, int high, int *was_high)
{
    static char line[160], file[96];
    static struct request request;
    struct { unsigned at, by; } where;
    struct header far *d, far *nul;
    unsigned segment, most, kept;
    long length;
    char far *mcb;
    int f, e, i, links = -1;
    strcpy(file, command);
    file[strcspn(file, " \t/")] = 0;
    if (_dos_open(file, 0, &f)) return 2;
    length = filelength(f);
    _dos_close(f);
    *was_high = 0;
    segment = 0;
    if (high && _osmajor >= 5) {        /* upper memory first */
        r.x.ax = 0x5802;
        intdos(&r, &r);
        links = r.h.al;
        r.x.ax = 0x5803;
        r.x.bx = 1;
        intdos(&r, &r);
        if (!r.x.cflag) {               /* (there is some; else "only there" would give low memory all the same) */
            strategy(0x40);
            r.h.ah = 0x48;
            r.x.bx = 0xFFFF;
            intdos(&r, &r);
            most = r.x.bx;
            if (most > (unsigned)(length >> 4) + 0x100 && (segment = allocate(most)) != 0) {
                if (segment >= 0xA000) *was_high = 1;
                else { release(segment); segment = 0; }
            }
        }
    }
    if (!segment) {
        unsigned enough = (unsigned)(length >> 4) + 0x1000;     /* (it may want some more itself, by INT 21h AH=48h) */
        strategy(0);
        r.h.ah = 0x48;
        r.x.bx = 0xFFFF;
        intdos(&r, &r);
        most = r.x.bx;
        if (most > enough) most = enough;
        if (most <= (unsigned)(length >> 4) + 0x100 || !(segment = allocate(most))) { low_memory(0); return 8; }
    }
    where.at = where.by = segment;
    r.x.ax = 0x4B03;
    r.x.dx = FP_OFF(file);
    r.x.bx = FP_OFF(&where);
    segread(&s);
    s.ds = FP_SEG(file);
    s.es = FP_SEG(&where);
    int86x(0x21, &r, &r, &s);
    e = r.x.cflag ? r.x.ax : 0;
    d = MK_FP(segment, 0);
    kept = 0;
    if (!e) {
        /* its line as in CONFIG.SYS, after DEVICE= */
        sprintf(line, "%s\r\n", command);
        memset(&request, 0, sizeof request);
        request.length = 23;
        request.end = MK_FP(segment + most - 1, 0);
        request.line = line;
        strategy(0);
        own_blocks(0);
        call_driver(&request, segment, d->strategy, d->routine);
        own_blocks(segment);
        kept = FP_SEG(request.end) - segment + (FP_OFF(request.end) + 15 >> 4);
        if (request.status & 0x8000 || !kept || kept > most) e = ERR_DRIVER;
        else if (!(d->attributes & 0x8000)) e = ERR_BLOCK_DRIVER;       /* (a disk's: DOS would need more than this) */
    }
    if (e) release(segment);
    else {
        resize(segment, kept);
        mcb = MK_FP(segment - 1, 0);
        *(unsigned far *)(mcb + 1) = segment;           /* its own owner: it stays when this program ends */
        for (i = strlen(file); i && file[i - 1] != '\\' && file[i - 1] != ':'; i--) ;
        _fmemset(mcb + 8, 0, 8);
        for (e = 0; e < 8 && file[i + e] && file[i + e] != '.'; e++) mcb[8 + e] = file[i + e];
        e = 0;
        r.h.ah = 0x52;
        dos_es(0);
        nul = MK_FP(s.es, r.x.bx + (_osmajor < 3 ? 0x17 : 0x22));
        d->next = nul->next;
        nul->next = d;
    }
    if (links >= 0) {
        r.x.ax = 0x5803;
        r.x.bx = links;
        intdos(&r, &r);
    }
    low_memory(0);
    return e;
}

/* ---- PROTMAN ---- */

struct protman { unsigned what, status; void far *one, far *two; unsigned word; };

int bind_all(void)
{
    static struct protman q;
    static struct { char module[16], bound_to[16]; unsigned long more; } failing;
    unsigned n;
    int f, e;
    if (_dos_open("PROTMAN$", 0, &f)) return ERR_NO_NETWORK;
    q.what = 4;                         /* where is its entry? */
    r.x.ax = 0x4402;
    r.x.bx = f;
    r.x.cx = sizeof q;
    r.x.dx = FP_OFF(&q);
    segread(&s);
    s.ds = FP_SEG(&q);
    int86x(0x21, &r, &r, &s);
    n = r.x.cflag;
    _dos_close(f);
    if (n || q.status || !q.one) return ERR_ALREADY;            /* (it only says so until all is bound) */
    {
        void far *entry = q.one;
        n = q.word;
        memset(&q, 0, sizeof q);
        q.what = 3;                     /* bind, and start */
        q.one = &failing;
        strategy(0);                    /* (it runs PROTMAN.EXE) */
        own_blocks(0);
        call_protman(&q, FP_SEG(entry), FP_OFF(entry), n);
        e = q.status;                   /* (AX has what its last call to DOS has left there) */
        own_blocks(8);                  /* (DOS's: for good) */
        low_memory(0);
    }
    if (e == 3 || e == 8) return ERR_ALREADY;
    return e ? 5700 + (e & 0xFF) : 0;
}
