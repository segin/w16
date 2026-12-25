/**
 * @file pci.c
 * @brief The PCI bus for w16's network card drivers (card.h): cards found and
 * set up by configuration mechanism 1 (ports CF8h and CFCh), which every PCI
 * machine since 1994 has. Addresses and interrupts are those the BIOS gave.
 */
#include "card.h"

#define ADDR 0xCF8
#define DATA 0xCFC

vu32 pci_read(const struct pci *p, vu32 reg)
{
    vu32 f = lock(), was = inpd(ADDR), v;
    outpd(ADDR, p->at | reg & 0xFC);
    v = inpd(DATA);
    outpd(ADDR, was);                   /* (somebody interrupted, perhaps) */
    flags_back(f);
    return v;
}
void pci_write(const struct pci *p, vu32 reg, vu32 v)
{
    vu32 f = lock(), was = inpd(ADDR);
    outpd(ADDR, p->at | reg & 0xFC);
    outpd(DATA, v);
    outpd(ADDR, was);
    flags_back(f);
}
/** @brief Is there a PCI bus with mechanism 1? */
static int pci_there(void)
{
    vu32 f = lock(), was = inpd(ADDR), v;
    outpd(ADDR, 0x80000000);
    v = inpd(ADDR);
    outpd(ADDR, was);
    flags_back(f);
    return v == 0x80000000;
}
int pci_find(struct pci *p, const vu32 *ids, vu32 nth)
{
    vu32 bus, dev, fn, n, id, i;
    if (!pci_there()) return 0;
    for (bus = 0; bus < 256; bus++) for (dev = 0; dev < 32; dev++) {
        p->at = 0x80000000 | bus << 16 | dev << 11;
        if ((pci_read(p, 0) & 0xFFFF) == 0xFFFF) continue;
        n = pci_read(p, 0x0C) & 0x800000 ? 8 : 1;       /* several functions? */
        for (fn = 0; fn < n; fn++) {
            p->at = 0x80000000 | bus << 16 | dev << 11 | fn << 8;
            id = pci_read(p, 0);
            for (i = 0; ids[i] && ids[i] != id; i++) ;
            if (!ids[i] || nth--) continue;
            p->vendor = (vu16)id; p->device = (vu16)(id >> 16);
            return 1;
        }
    }
    return 0;
}
void pci_enable(const struct pci *p)
{
    vu32 at, n, v, i, keep[6], line, cache;
    /* asleep (as another system may leave it)? Waking, it forgets its addresses */
    if (pci_read(p, 4) & 0x100000)
        for (at = pci_read(p, 0x34) & 0xFC, n = 0; at >= 0x40 && n < 48; at = pci_read(p, at) >> 8 & 0xFC, n++) {
            if ((pci_read(p, at) & 0xFF) != 1) continue;
            v = pci_read(p, at + 4);
            if (!(v & 3)) break;
            for (i = 0; i < 6; i++) keep[i] = pci_read(p, 0x10 + 4 * i);
            line = pci_read(p, 0x3C); cache = pci_read(p, 0x0C);
            pci_write(p, at + 4, v & ~0x8103u);
            nd_stall(20000);
            for (i = 0; i < 6; i++) pci_write(p, 0x10 + 4 * i, keep[i]);
            pci_write(p, 0x3C, line); pci_write(p, 0x0C, cache);
            break;
        }
    pci_write(p, 4, pci_read(p, 4) & 0xFFFF & ~0x400u | 7);     /* ports, memory, master; its interrupt not off */
}
