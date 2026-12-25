/**
 * @file heap.c
 * @brief The memory of TCP/IP-32's drivers (win386/tcpip): IFSMGR's heap in
 * WfW 3.11, as Microsoft's drivers take it; without IFSMGR (w16, Windows 3.1)
 * one of the driver's own, which can also be asked at interrupt time and
 * grows when IFSMGR's would (ARCHITECTURE.md 12.42).
 */
#include "w16vxd.h"
#pragma data_seg("_TEXT", "CODE")

void __cdecl real_version(struct vregs *r);
void *__cdecl real_getheap(vu32 n);
void __cdecl real_retheap(void *p);
void __cdecl real_fillspare(void);
vu32 __cdecl heap_vmm(vu32 n, vu32 flags);

#define PIECE   0x10000                 /* so much more at a time */
#define SPARE   0x6000                  /* so much is to be free */
/** before each block; blocks follow one another up to one of size 0 */
struct block { vu32 size, used; };
static struct { struct block *first; vu32 free; } pieces[32];
static vu32 npieces, own;

vu32 hflags(void);
#pragma aux hflags = "pushfd" "pop eax" "cli" value [eax] modify exact [eax];
void hback(vu32 f);
#pragma aux hback = "push eax" "popfd" parm [eax] modify exact [];

void __cdecl ifs_fillspare(void)
{
    struct block *b, *end;
    vu32 i, room = 0, f;
    if (!own) { real_fillspare(); return; }
    for (i = 0; i < npieces; i++) room += pieces[i].free;
    if (room >= SPARE || npieces == 32) return;
    if (!(b = (struct block *)heap_vmm(PIECE, 0))) return;
    b->size = PIECE - sizeof *b; b->used = 0;
    end = (struct block *)((vu8 *)b + b->size); end->size = 0; end->used = 1;
    f = hflags();
    pieces[npieces].first = b; pieces[npieces].free = b->size; npieces++;
    hback(f);
}
/** @brief IFSMGR's version, or our own heap is made. Carry only if neither is there. */
void __cdecl ifs_version(struct vregs *r)
{
    real_version(r);
    if (!(r->eflags & VF_CF) && r->eax & 0xFFFF) return;
    own = 1;
    ifs_fillspare();
    r->eax = 0x100;
    if (npieces) r->eflags &= ~VF_CF; else r->eflags |= VF_CF;
}
/** @brief n bytes. @return 0: there are not so many (now) */
void *__cdecl ifs_getheap(vu32 n)
{
    struct block *b, *x;
    vu32 i, f;
    if (!own) return real_getheap(n);
    n = (n + sizeof *b + 15) & ~7u;
    f = hflags();
    for (i = 0; i < npieces; i++) {
        if (pieces[i].free < n) continue;
        for (b = pieces[i].first; b->size; b = (struct block *)((vu8 *)b + b->size)) {
            if (b->used) continue;
            /* free neighbours are one */
            while (x = (struct block *)((vu8 *)b + b->size), x->size && !x->used) b->size += x->size;
            if (b->size < n) continue;
            if (b->size - n >= 32) {
                x = (struct block *)((vu8 *)b + n);
                x->size = b->size - n; x->used = 0;
                b->size = n;
            }
            b->used = 1;
            pieces[i].free -= b->size;
            hback(f);
            return b + 1;
        }
    }
    hback(f);
    return 0;
}
void __cdecl ifs_retheap(void *p)
{
    struct block *b = (struct block *)p - 1;
    vu32 i, f;
    if (!own) { real_retheap(p); return; }
    f = hflags();
    for (i = 0; i < npieces; i++) if ((vu32)((vu8 *)b - (vu8 *)pieces[i].first) < PIECE) { b->used = 0; pieces[i].free += b->size; break; }
    hback(f);
}
