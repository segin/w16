/**
 * @file local.c
 * @brief IFSMGR.386: 32-bit file access: disks of the machine given to a
 * local file system (service 1: Microsoft's VFAT.386; ARCHITECTURE.md 12.52).
 *
 * As recorded with Microsoft's: once all devices are there (Init_Complete) the
 * file systems are asked for each hard disk's drive. To DOS a drive that one of
 * them takes is a network's from then on: its entry in DOS's table says so, and
 * its files, names and searches go the way the network's do (dos.c, file.c,
 * redir.c). DOS itself does not touch the disk any more; at the end of Windows
 * it gets it back.
 *
 * Two that write to one disk destroy it. So DOS writes and forgets all it has of
 * the disk before (INT 21h AH=0Dh) and looks at it anew afterwards, and a drive
 * is left to DOS when a file on it is open, or WIN386 may page to it through DOS
 * (a temporary swap file).
 */
#include "ifs.h"

void __cdecl blockdev_find(struct vregs *r);    /* BlockDev_Find_Int13_Drive: AL, back EDI */

static fsproc fs[11] = { 0 };                   /* the first: the one that is asked last */
static vu32 nfs = 0;
vu32 nlocal = 0;                                /* drives that are not DOS's now */

/** @brief What DOS had in its drive's entry. */
static struct { vu32 mark; vu16 id2, user; vu8 ours, cached; } kept[NDRIVE] = { 0 };

/* DOS's drive data (INT 2Fh AX=0803h) and parameter blocks */
#define BDS_BIOS    0x04
#define BDS_DRIVE   0x05
#define BDS_HIDDEN  0x17
#define BDS_TRACK   0x13                    /* sectors of a track, heads */
#define BDS_HEADS   0x15
#define BDS_EXTENDED 0x47                   /* 1: in an extended partition, which starts at the cylinder at +49h */
#define BDS_CYLINDER 0x49
#define DPB_UNIT    0x01                        /* its number among its driver's */
#define DPB_DRIVER  0x13                        /* the driver (4.00 on) */
#define DPB_FIRST   0x18                        /* FFh: look at the disk again */
#define DPB_FREE    0x1F
#define CDS_DPB     0x45

/** @brief Service 1. @param first 1: number 0, which is asked when no other
 * wants a disk @return its
 * number, or -1 */
vu32 __cdecl svc_register_local(fsproc f, vu32 version, vu32 first)
{
    if (version != 0x16)
        return ERR_PROVIDER;
    if (first == 1) {
        if (fs[0])
            return ERR_PROVIDER;
        fs[0] = f;
        return 0;
    }
    if (nfs >= 10)
        return ERR_PROVIDER;
    fs[++nfs] = f;
    return nfs;
}

/** @brief DOS writes all it has and forgets it. */
static void reset_disks(void)
{
    struct client_regs c;
    zero(&c, sizeof c);
    c.eax = 0x0D00;
    v86_int(0x21, &c);
}

/** @brief Has DOS a file open on a drive, to read or to write? (Microsoft's leaves such
 * a drive to DOS, too.) */
static int in_use(vu32 drive)
{
    vu32 i;
    vu8 *s;
    for (i = 0; i < 0xFF && (s = sft_of(sys_vm, i)) != 0; i++)
        if (R16(s + SF_REFS) && !(R16(s + SF_FLAGS) & (SFF_NET | 0x80)) && (R16(s + SF_FLAGS) & 0x3F) == drive)
            return 1;
    return 0;
}

static int pages_by_dos = 1;
static vu32 no_lazy = 0;                        /* [386Enh] ForceLazyOff, but not ForceLazyOn: a bit a drive */
static vu32 no_direct = 0;                      /* ForceMapper */
static vu32 no_warning = 0;                     /* DisableVFATWarning */

/** @brief A setting of [386Enh]'s that is drive letters, CDE for example. What comes
 * after something else does not count. @return a bit a drive */
static vu32 letters(const char *name)
{
    struct vregs r;
    const char *s;
    vu32 set = 0;
    r.edx = 0;
    r.esi = 0;
    r.edi = (vu32)name;
    r.eflags = 0;
    vmm_profile_string(&r);
    for (s = (const char *)r.edx; s && (*s & 0xDF) >= 'A' && (*s & 0xDF) <= 'Z'; s++)
        set |= 1UL << ((*s & 0xDF) - 'A');
    return set;
}

/** @brief Device_Init: may WIN386 page to a file through DOS? Without paging, or
 * with a permanent swap file, it does not. */
void local_init(void)
{
    struct vregs r;
    no_lazy = letters("ForceLazyOff") & ~letters("ForceLazyOn");
    no_direct = letters("ForceMapper");
    r.eax = 0;
    r.esi = 0;
    r.edi = (vu32)"DisableVFATWarning";
    r.eflags = 0;
    vmm_profile_bool(&r);
    no_warning = r.eax;
    r.eax = 0xFFFFFFFF;
    r.esi = 0;                                  /* [386Enh] */
    r.edi = (vu32)"Paging";
    r.eflags = 0;
    vmm_profile_bool(&r);
    if (!r.eax) {
        pages_by_dos = 0;
        return;
    }
    r.edx = 0;
    r.esi = 0;
    r.edi = (vu32)"PermSwapDOSDrive";
    r.eflags = 0;
    vmm_profile_string(&r);
    pages_by_dos = !r.edx;
}

/** @brief A drive's entry in a VM's copy of DOS's table made a file system's; the
 * current directory stays. */
void local_cds(vu32 vm, vu32 drive)
{
    vu8 *d = cds_of(vm, drive);
    if (!d || (R16(d + CDS_FLAGS) & CDSF_NET))
        return;
    R32(d + CDS_ID) = (vu32)drives[drive].vol;
    if (dos.cdslen > CDS_MARK)
        R32(d + CDS_MARK) = dos.mark;
    R16(d + CDS_FLAGS) |= CDSF_NET;
}

/**
 * @brief The entries of drives we had are DOS's again, and DOS is to look at
 * their disks as at new ones.
 *
 * At the end WIN386 puts back what it kept of DOS's data as Windows started,
 * our mark in it: so this is done once more at System_Exit and
 * Sys_Critical_Exit, there in the memory DOS will find, too.
 * @param base where a real-mode address 0 is
 */
static void give_back(vu32 base)
{
    vu32 i;
    vu8 *d, *b;
    for (i = 0; i < NDRIVE && i < dos.lastdrive; i++) {
        if (!kept[i].ours)
            continue;
        d = (vu8 *)(base + (dos.cds >> 16 << 4) + (dos.cds & 0xFFFF) + i * dos.cdslen);
        if (!(R16(d + CDS_FLAGS) & CDSF_NET))
            continue;
        R16(d + CDS_FLAGS) &= ~CDSF_NET;
        R16(d + CDS_ID) = 0xFFFF;               /* the directory's first cluster: DOS is to look */
        R16(d + CDS_ID + 2) = kept[i].id2;
        R16(d + CDS_USER) = kept[i].user;
        if (dos.cdslen > CDS_MARK)
            R32(d + CDS_MARK) = kept[i].mark;
        b = (vu8 *)(base + (R32(d + CDS_DPB) >> 16 << 4) + (R32(d + CDS_DPB) & 0xFFFF));
        b[DPB_FIRST] = 0xFF;
        R16(b + DPB_FREE) = 0xFFFF;
    }
}
/** @brief System_Exit, Sys_Critical_Exit. */
void local_last(void)
{
    give_back(CB_HIGH_LINEAR(sys_vm));
    give_back(0);
}

/* ---- SMARTDRV (INT 2Fh AX=4A10h), which has its own idea of a disk ---- */

#define SD_FLUSH    1                           /* BX: all is written */
#define SD_RESET    2                           /* and forgotten */
#define SD_DRIVE    3                           /* a drive: DL what is wanted, */
#define SD_DRIVER   7                           /* whose place it has taken for a drive: ES:DI */
#define SD_SELF     10                          /* ES its own segment */
#define SD_NOREAD   0x80                        /* its state: not what is read, */
#define SD_NOWRITE  0x40                        /* not what is written */
static vu8 smartdrv_there = 0;

/** @brief A call of SMARTDRV's. @param drive BP @param want DL @return DL, FFh it is not there */
static vu32 smartdrv(vu32 func, vu32 drive, vu32 want)
{
    struct client_regs c;
    zero(&c, sizeof c);
    c.eax = 0x4A10;
    c.ebx = func;
    c.ecx = 0xEBAB;
    c.ebp = drive;
    c.edx = want;
    v86_int(0x2F, &c);
    return (c.eax & 0xFFFF) == 0xBABE ? c.edx & 0xFF : 0xFF;
}

/** @brief A call of SMARTDRV's that tells a segment. (AX does not say whether it did:
 * found by asking it.) @return ES, 0 none */
static vu32 smartdrv_seg(vu32 func, vu32 drive)
{
    struct client_regs c;
    zero(&c, sizeof c);
    c.eax = 0x4A10;
    c.ebx = func;
    c.ecx = 0xEBAB;
    c.ebp = drive;
    v86_int(0x2F, &c);
    return c.es & 0xFFFF;
}

/** @brief A drive's disk is written behind SMARTDRV's back from now on: it keeps off. */
static void smartdrv_off(vu32 drive)
{
    vu32 s = smartdrv_there ? smartdrv(SD_DRIVE, drive, 0) : 0xFF;
    kept[drive].cached = 0;
    if (s == 0xFF)
        return;
    kept[drive].cached = (vu8)(~s & (SD_NOREAD | SD_NOWRITE));
    if (kept[drive].cached & SD_NOWRITE)
        smartdrv(SD_DRIVE, drive, 4);
    if (kept[drive].cached & SD_NOREAD)
        smartdrv(SD_DRIVE, drive, 2);
}

/** @brief The drive is DOS's again: as it was. */
static void smartdrv_on(vu32 drive)
{
    if (kept[drive].cached & SD_NOREAD)
        smartdrv(SD_DRIVE, drive, 1);
    if (kept[drive].cached & SD_NOWRITE)
        smartdrv(SD_DRIVE, drive, 3);
    kept[drive].cached = 0;
}

/** @brief Asks the file systems for a drive. @param bdd BLOCKDEV's record of the disk
 * @param start the partition's first sector */
static void mount(vu32 drive, vu32 bdd, vu32 start)
{
    struct call *k = call_new();
    struct vol *v = (struct vol *)mem(sizeof *v);
    vu8 *d = cds_of(sys_vm, drive);
    ioreq *p;
    int i;
    vu32 e = E_FUNC;
    if (!k || !v || !d) {
        if (k)
            call_free(k);
        memfree(v);
        return;
    }
    p = &k->r;
    k->vm = sys_vm;
    fill_request(k);
    p->user = (vu8)drive;
    p->pid = 0;
    p->sfn = 0;
    p->ax = 0x85 | drive << 8;
    copy(k->a.text, d + R16(d + CDS_END), 64);  /* DOS's directory there */
    k->a.text[63] = 0;
    for (i = nfs; i >= 0 && e; i--) {           /* the last one registered first, number 0 at the end */
        if (!fs[i])
            continue;
        p->path = k->a.text;
        p->flags = 0;
        p->options = p->error = 0;
        p->aux1 = p->rh = 0;
        p->fh = p->vol = (vu32)v;
        p->pos = start;
        p->aux2 = bdd;
        p->provider = 0;
        e = ask_fs(p, fs[i]);
        if (!e && (!p->aux1 || R32(p->aux1) != 0x0D010314))
            e = E_FUNC;
        if (!e) {
            v->mount = fs[i];
            v->provider = i;
        }
    }
    if (e) {
        call_free(k);
        memfree(v);
        return;
    }
    v->rh = p->rh;
    v->f = (struct volprocs *)p->aux1;
    v->type = VT_DISK;
    v->local = 1;
    v->through = (vu8)(no_lazy >> drive & 1);
    v->drives = 1;
    kept[drive].id2 = R16(d + CDS_ID + 2);
    kept[drive].user = R16(d + CDS_USER);
    kept[drive].mark = dos.cdslen > CDS_MARK ? R32(d + CDS_MARK) : 0;
    drives[drive].vol = v;
    nlocal++;
    kept[drive].ours = 1;
    local_cds(sys_vm, drive);
    p->flags = 2;
    p->error = 0;
    p->path = k->a.text;
    p->ax = 0x385;
    ask_fs(p, v->f->dir);
    call_free(k);
    if (debug) {
        dbg("IFS local drive "); dbgx(drive); dbgx(v->provider); dbg("\r\n");
    }
}

/** @brief The first sector on the disk of a drive's partition. In an extended partition
 * DOS counts the hidden sectors from the cylinder it keeps beside them.
 * @param b DOS's data of the drive */
static vu32 first_sector(const vu8 *b)
{
    vu32 at = R32(b + BDS_HIDDEN);
    if (R16(b + BDS_EXTENDED) == 1)
        at += (vu32)R16(b + BDS_CYLINDER) * R16(b + BDS_HEADS) * R16(b + BDS_TRACK);
    return at;
}

/** @brief Is a drive of DOS's the partition itself? With a disk compressor (DBLSPACE,
 * Stacker) it is a volume kept in a file there, of the compressor's driver, and
 * another letter is the partition: both stay DOS's then.
 * @param bds DOS's data of the partition, segment and offset */
static int is_partition(vu32 drive, vu32 bds)
{
    vu32 dpb = R32(cds_of(sys_vm, drive) + CDS_DPB), driver, unit;
    const vu8 *p = low(sys_vm, dpb);
    if (!dpb || p[0] != drive)
        return 0;
    driver = R32(p + DPB_DRIVER) >> 16;
    unit = p[DPB_UNIT];
    if (driver != bds >> 16 && smartdrv_there && smartdrv_seg(SD_SELF, drive) == driver)
        driver = smartdrv_seg(SD_DRIVER, drive);        /* SMARTDRV's, in the place of this one */
    if (debug) {
        dbg("IFS drive "); dbgx(drive); dbgx(driver); dbgx(unit); dbg("\r\n");
    }
    return driver == bds >> 16 && unit == drive;
}

void __cdecl shell_message(struct vregs *r);

/** @brief A box, or a screen of its own while Windows starts; a key ends it. */
static void tell(const char *s)
{
    struct vregs r;
    zero(&r, sizeof r);
    r.eax = 0x1030;                             /* a warning, OK, before all else */
    r.ebx = sys_vm;
    r.ecx = (vu32)s;
    r.edi = (vu32)"32-bit File System";
    shell_message(&r);
}

/** @brief Has SUBST or JOIN made a drive of a directory, or a directory of a
 * drive? DOS works on its disk by another name then, and would do so beside us. */
static int renamed(void)
{
    vu32 i;
    for (i = 0; i < NDRIVE && i < dos.lastdrive; i++)
        if (R16(cds_of(sys_vm, i) + CDS_FLAGS) & (CDSF_SUBST | CDSF_JOIN))
            return 1;
    return 0;
}

/** @brief Init_Complete: the machine's disks. */
void local_start(void)
{
    struct client_regs c;
    struct vregs r;
    vu32 at, n, drive, asked = 0, warned = 0;
    vu8 *b;
    if ((!nfs && !fs[0]) || !dos.ok || dos.version < 0x0400 || pages_by_dos)
        return;
    if (renamed()) {
        tell("32-bit file access and the SUBST and JOIN commands do not work together. "
             "To use 32-bit file access, do not use them before you start this system.");
        return;
    }
    smartdrv_there = smartdrv(0, 0, 0) != 0xFF;
    zero(&c, sizeof c);
    c.eax = 0x0803;                             /* DOS's own data of its drives */
    v86_int(0x2F, &c);
    at = (c.ds & 0xFFFF) << 16 | c.edi & 0xFFFF;
    if (!at)
        return;
    for (n = 0; (at & 0xFFFF) != 0xFFFF && n < NDRIVE; n++, at = R32(b)) {
        b = low(sys_vm, at);
        drive = b[BDS_DRIVE];
        if (b[BDS_BIOS] < 0x80 || drive < 2 || drive >= NDRIVE || drives[drive].vol || !cds_of(sys_vm, drive)
                || R16(cds_of(sys_vm, drive) + CDS_FLAGS) != CDSF_USED   /* (nor a SUBST or JOIN drive) */
                || no_direct >> drive & 1)
            continue;
        if (!is_partition(drive, at)) {
            if (!warned++ && !no_warning)
                tell("There is a compressed drive, or one with a driver of its own. It is "
                     "used without 32-bit file access. ([386Enh] DisableVFATWarning=TRUE in "
                     "SYSTEM.INI: this is not shown.)");
            continue;
        }
        r.eax = b[BDS_BIOS];
        r.edi = 0;
        r.eflags = 0;
        blockdev_find(&r);
        if ((r.eflags & VF_CF) || !r.edi || in_use(drive))
            continue;
        if (!asked++) {
            reset_disks();
            if (smartdrv_there)
                smartdrv(SD_FLUSH, 0, 0);
        }
        smartdrv_off(drive);
        mount(drive, r.edi, first_sector(b));
        if (!kept[drive].ours)
            smartdrv_on(drive);
    }
}

/** @brief INT 21h AX=440Dh, CX=0860h: a drive's parameters. DOS knows them, and does
 * not look at the disk for them; it answers when the drive looks like its own.
 * (Microsoft's answers this one, too, but sets the program's first byte to 0, and
 * refuses the others.) @return 0: not ours */
int local_params(vu32 vm, vu32 drive, struct client_regs *c)
{
    struct client_regs q = *c;
    vu8 *d = cds_of(vm, drive);
    if (!d || !drives[drive].vol || !drives[drive].vol->local || (c->ecx & 0xFFFF) != 0x0860
            || !(R16(d + CDS_FLAGS) & CDSF_NET))        /* (our own call, on its way to DOS) */
        return 0;
    R16(d + CDS_FLAGS) &= ~CDSF_NET;
    v86_int(0x21, &q);
    R16(d + CDS_FLAGS) |= CDSF_NET;
    R16(&c->eax) = (vu16)q.eax;
    c->eflags = c->eflags & ~VF_CF | q.eflags & VF_CF;
    return 1;
}

/** @brief INT 21h AH=0Dh, and before the disks are given back. */
void local_flush(vu32 vm, struct client_regs *c)
{
    struct call *k;
    struct vol *v;
    vu32 i;
    for (i = 0; i < NDRIVE; i++) {
        v = drives[i].vol;
        if (!v || !v->local || !(k = call_new()))
            continue;
        k->c = c;
        k->vm = vm;
        fill_request(k);
        k->r.flags = 1;
        k->r.rh = v->rh;
        k->r.vol = (vu32)v;
        k->r.provider = 0;
        v->pins++;
        ask_fs(&k->r, v->f->flush);
        v->pins--;
        call_free(k);
    }
}

/** @brief Windows ends: the disks are DOS's again. */
void local_end(void)
{
    struct call *k;
    struct vol *v;
    struct file *f;
    vu32 i, fl;
    if (!nlocal)
        return;
    fl = cli_();                                /* (we come with interrupts off; the disk needs them) */
    sti_(fl | VF_IF);
again:
    for (f = files; f; f = f->next)
        if (f->vol->local && !f->dead) {
            file_drop(f);
            goto again;
        }
    local_flush(sys_vm, 0);
    for (i = 0; i < NDRIVE; i++) {
        v = drives[i].vol;
        if (!v || !v->local)
            continue;
        k = call_new();
        if (k) {
            k->vm = sys_vm;
            fill_request(k);
            k->r.flags = 1;                     /* it is over */
            k->r.user = 0;
            k->r.rh = v->rh;
            k->r.fh = 0;
            k->r.vol = (vu32)v;
            k->r.path = 0;
            k->r.provider = 0;
            k->r.ax = 0x84 | i << 8;
            ask_fs(&k->r, v->mount);
            call_free(k);
        }
        drives[i].vol = 0;
        nlocal--;
        memfree(v);
    }
    if (smartdrv_there) {                       /* (it forgets what it has from before) */
        smartdrv(SD_RESET, 0, 0);
        for (i = 0; i < NDRIVE; i++)
            if (kept[i].ours)
                smartdrv_on(i);
    }
    give_back(CB_HIGH_LINEAR(sys_vm));
    sti_(fl);
}
