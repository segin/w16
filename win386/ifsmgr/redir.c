/**
 * @file redir.c
 * @brief IFSMGR.386: INT 2Fh AH=11h, by which DOS asks the network about
 * drives and files that are not its own (ARCHITECTURE.md 12.52): for what
 * does not come by INT 21h: programs being loaded, file control blocks, calls
 * from within DOS and from a server (INT 21h AX=5D00h), files closed when a
 * program ends. And the network functions 1180h to 118Fh.
 *
 * DOS's own data are the arguments: the names it has made whole, its entry
 * for the open file (ES:DI), the program's transfer area. (The interface is
 * as MS-DOS 4.00's published source uses it.)
 */
#include "ifs.h"

static vu8 *esdi(struct call *k) { return (vu8 *)pointer(k, k->c->es, k->c->edi); }

/** @brief The word DOS pushed before its INT. */
static vu32 pushed(struct call *k)
{
    return R16(pointer(k, k->c->ss, k->c->esp));
}

/** @brief One of the names DOS works on. @return 0: not a network's */
static int dos_name(struct call *k, vu32 which, struct name *n, vu32 *e)
{
    vu8 *sda = low(k->vm, dos.sda);
    const char *s = (const char *)low(k->vm, dos.sda & 0xFFFF0000 | R16(sda + which));
    *e = name_parse(k, s, n, 1);
    return n->kind != N_DOS && n->kind != N_DEVICE;
}

/** @brief DOS's number of the entry ES:DI. */
static vu32 number_of(struct call *k, const vu8 *s)
{
    vu32 i;
    vu8 *t;
    for (i = 0; i < 0xFF && (t = sft_of(k->vm, i)) != 0; i++)
        if (t == s)
            return i;
    return 0xFF;
}

/** @brief AX=1116h, 1117h, 1118h, 112Eh: a file opened for DOS. */
static int opened(struct call *k, vu32 al)
{
    struct client_regs *c = k->c;
    vu8 *s = esdi(k), *sda = low(k->vm, dos.sda);
    struct file *f;
    vu32 e, mode, what, attr = 0, did, refs = R16(s + SF_REFS), fcb = R16(s + SF_MODE) & 0x8000;
    if (!dos_name(k, dos.name1, &k->a, &e))
        return 0;
    if (e)
        return fail(k, e);
    if (al == 0x16) {
        mode = pushed(k) & 0xFF;
        what = 1;
    } else if (al == 0x2E) {
        mode = R16(sda + dos.xmode) & 0xFF;
        what = R16(sda + dos.xact) & 0xFF;
        attr = pushed(k) & 0xFF;
    } else {
        mode = 2;
        attr = pushed(k);
        what = attr >> 8 ? 0x10 : 0x12;
        attr &= 0xFF;
    }
    R16(s + SF_SFN) = (vu16)number_of(k, s);
    if (k->a.kind == N_PRINTER)
        mode = 0x21, what = 0x12, attr = 0;
    e = file_open(k, &k->a, mode, what, attr, s, &f, &did);
    R16(s + SF_REFS) = (vu16)refs;      /* (DOS counts them) */
    if (e)
        return fail(k, e);
    R16(s + SF_MODE) |= (vu16)fcb;
    if (al == 0x2E)
        R16(&c->ecx) = (vu16)did;
    return good(k);
}

/** @brief Calls about the open file ES:DI. */
static int with_file(struct call *k, vu32 al)
{
    struct client_regs *c = k->c;
    ioreq *p = &k->r;
    vu8 *s = esdi(k);
    struct file *f = file_of_sft(s);
    vu32 e = 0, n, refs;
    if (!f)
        return 0;
    switch (al) {
    case 6:
        refs = R16(s + SF_REFS);
        R16(s + SF_REFS) = refs > 1 ? (vu16)(refs - 1) : 0;
        e = file_close(f, p, refs <= 1 ? 1 : 2);
        return e ? fail(k, e) : good(k);
    case 8:
    case 9:
        n = c->ecx & 0xFFFF;
        e = file_rw(k, f, s, al == 9, low(k->vm, R32(low(k->vm, dos.sda + SDA_DTA))), &n);
        R16(&c->ecx) = (vu16)n;
        return e ? fail(k, e) : good(k);
    }
    if (f->dead)
        return fail(k, E_ACCESS);
    f->pins++;
    p->rh = f->vol->rh;
    p->fh = f->fh;
    p->sfn = f->sfn;
    p->vol = (vu32)f->vol;
    p->file = (vu32)f;
    p->provider = f->vol->provider;
    p->flags = 0;
    p->pos = R32(s + SF_POS);
    if (al == 7)
        e = ask_fs(p, f->f->commit);
    else if (dos.version < 0x0400 && (al == 0x0A || al == 0x0B)) {      /* 3.30: 0Bh unlocks; from CX:DX, SI and the stack how much */
        p->flags = (vu8)(al == 0x0B);
        p->pos = (c->ecx & 0xFFFF) << 16 | c->edx & 0xFFFF;
        p->aux2 = (c->esi & 0xFFFF) << 16 | pushed(k);
        e = ask_fs(p, f->f->lock);
    } else if (al == 0x0A) {            /* BL 1 unlock; DS:DX */
        vu32 *range = (vu32 *)pointer(k, c->ds, c->edx);
        p->flags = (vu8)(c->ebx & 1);
        p->pos = range[0];
        p->aux2 = range[1];
        e = ask_fs(p, f->f->lock);
    } else {                            /* 21h: from its end */
        p->flags = 2;
        p->pos = (c->ecx & 0xFFFF) << 16 | c->edx & 0xFFFF;
        e = ask_fs(p, f->f->seek);
        if (!e) {
            R16(&c->eax) = (vu16)p->pos;
            R16(&c->edx) = (vu16)(p->pos >> 16);
        }
    }
    f->pins--;
    return e ? fail(k, e) : good(k);
}

/** @brief A search's answer for DOS: behind the 21 bytes an entry as a
 * directory has it, not as programs get it. */
static void found(vu8 *dta, const vu8 *d)
{
    vu8 *e = dta + 21;
    const vu8 *s = d + 30;
    vu32 i;
    copy(dta, d, 21);
    zero(e, 32);
    for (i = 0; i < 11; i++)
        e[i] = ' ';
    if (s[0] == '.')                    /* . and .. */
        for (i = 0; s[i]; i++)
            e[i] = '.';
    else {
        for (i = 0; *s && *s != '.'; s++)
            if (i < 8)
                e[i++] = *s;
        if (*s)
            for (s++, i = 8; *s && i < 11; s++)
                e[i++] = *s;
    }
    e[11] = d[21];
    R32(e + 22) = R32(d + 22);          /* time and date */
    R32(e + 28) = R32(d + 26);          /* size */
}

/** @brief Calls with a name. */
static int with_name(struct call *k, vu32 al)
{
    struct client_regs *c = k->c;
    ioreq *p = &k->r;
    vu8 *sda = low(k->vm, dos.sda), *dta;
    struct volprocs *f;
    vu8 d[44];
    vu32 e;
    if (al == 0x1C) {
        dta = low(k->vm, R32(sda + SDA_DTA));
        if (!search_ours(k->vm, dta))
            return 0;
        copy(d, dta, 21);
        e = search_next(k, d);
        if (e)
            return fail(k, e);
        found(dta, d);
        return good(k);
    }
    if (!dos_name(k, dos.name1, &k->a, &e))
        return 0;
    if (e || k->a.kind == N_PRINTER)
        return fail(k, e ? e : E_ACCESS);
    if (al == 0x19 || al == 0x1B) {
        dta = low(k->vm, R32(sda + SDA_DTA));
        zero(d, sizeof d);
        e = search_first(k, &k->a, sda[dos.sattr] & 0x3F, d);
        if (e)
            return fail(k, e);
        found(dta, d);
        return good(k);
    }
    if (al == 0x11 && !dos_name(k, dos.name2, &k->b, &e))
        return fail(k, E_DEVICE);
    if (e || (al == 0x11 && k->a.kind == N_DRIVE && k->b.kind == N_DRIVE && k->a.drive != k->b.drive))
        return fail(k, e ? e : E_DEVICE);
    if ((e = name_volume(k, &k->a)) != 0)
        return fail(k, e);
    f = k->vol->f;
    switch (al) {
    case 1: case 2:
        p->flags = 1;
        e = name_op(k, f->dir);
        break;
    case 3: case 4:
        e = name_op(k, f->dir);
        break;
    case 5:
        p->flags = 2;
        e = name_op(k, f->dir);
        break;
    case 0x0E:
        p->flags = 1;
        p->len = pushed(k);
        e = name_op(k, f->attrib);
        break;
    case 0x0F:
        e = name_op(k, f->attrib);
        if (!e) {
            R16(&c->eax) = (vu16)p->len;
            R16(&c->ebx) = (vu16)(p->pos >> 16);
            R16(&c->edi) = (vu16)p->pos;
        }
        break;
    case 0x11:
        p->len = 0x16;
        p->aux1 = (vu32)(k->b.text + (k->b.kind == N_UNC ? k->b.root : 0));
        e = name_op(k, f->rename);
        break;
    default:                            /* 13h */
        p->len = 6;
        e = name_op(k, f->del);
        break;
    }
    return e ? fail(k, e) : good(k);
}

/** @brief AX=1123h: a name (DS:SI) made whole (ES:DI): only those DOS has no
 * drive for: servers', network printers'. */
static int whole(struct call *k)
{
    char *s = pointer(k, k->c->ds, k->c->esi);
    vu32 e = name_parse(k, s, &k->a, 1);
    if (k->a.kind != N_UNC && k->a.kind != N_PRINTER)
        return 0;
    if (e)
        return fail(k, e);
    if (k->a.kind == N_PRINTER)         /* (name_parse knows it again) */
        copy(k->a.text, "LPT1", 5), k->a.text[3] = (char)('1' + k->a.drive);
    copy(esdi(k), k->a.text, len(k->a.text) + 1);
    return good(k);
}

/** @brief AX=110Ch: room on the drive whose entry is ES:DI. */
static int room(struct call *k)
{
    struct client_regs *c = k->c;
    vu8 *d = esdi(k);
    vu32 e, i;
    if (!(R16(d + CDS_FLAGS) & CDSF_NET))
        return 0;
    for (i = 0; i < NDRIVE && (!drives[i].vol || cds_of(k->vm, i) != d); i++) ;
    if (i == NDRIVE)
        return 0;
    drives[i].vol->pins++;
    k->vol = drives[i].vol;
    k->r.rh = k->vol->rh;
    k->r.vol = (vu32)k->vol;
    k->r.provider = k->vol->provider;
    e = name_op(k, k->vol->f->space);
    if (e)
        return fail(k, e);
    R16(&c->eax) = k->r.options;
    R16(&c->ebx) = (vu16)k->r.pos;
    R16(&c->ecx) = (vu16)k->r.len;
    R16(&c->edx) = (vu16)k->r.aux2;
    return good(k);
}

/** @brief AX=111Eh: DOS hands an INT 21h AH=5Fh on: its AX is on the stack, the
 * program's other registers where INT 2Fh AX=1218h says. Those of ours have been
 * taken by dos.c; this is for calls that did not come by an INT 21h. */
static int function(struct call *k)
{
    struct client_regs *c = k->c, x = *c;
    vu32 ax = pushed(k);
    vu16 *u;
    if ((ax >> 8 & 0xFF) != 0x5F)
        return 0;
    if (dos.version >= 0x0400)          /* AX BX CX DX SI DI BP DS ES */
        u = (vu16 *)low(k->vm, R32(low(k->vm, dos.sda + SDA_USER)));
    else {
        struct client_regs q;
        zero(&q, sizeof q);
        q.eax = 0x1218;
        v86_int(0x2F, &q);
        u = (vu16 *)low(k->vm, (q.ds & 0xFFFF) << 16 | q.esi & 0xFFFF);
    }
    x.eax = ax & 0xFFFF;
    x.ebx = u[1];
    x.ecx = u[2];
    x.edx = u[3];
    x.esi = u[4];
    x.edi = u[5];
    x.ebp = u[6];
    x.ds = u[7];
    x.es = u[8];
    k->c = &x;
    k->r.ax = ax & 0xFFFF;
    if (!net_call(k, ax & 0xFF))
        return 0;
    k->c = c;
    R16(&c->eax) = (vu16)x.eax;
    if (x.eflags & VF_CF)
        c->eflags |= VF_CF;
    else {
        c->eflags &= ~VF_CF;
        u[1] = (vu16)x.ebx;
        u[2] = (vu16)x.ecx;
        u[3] = (vu16)x.edx;
    }
    return 1;
}

/** @brief The V86 chain's hook: carry back passes the call on. */
void __cdecl redir_int2f(struct vregs *r)
{
    struct client_regs *c = (struct client_regs *)r->ebp;
    vu32 ax = c->eax & 0xFFFF, al = ax & 0xFF;
    struct call *k;
    int mine = 0;
    r->eflags |= VF_CF;
    if ((!nproviders && !nlocal) || ended)
        return;
    if (!nproviders && (ax >> 8 == 0xB8 || ax == 0x1100))
        return;                         /* (no network: disks alone) */
    if (ax == 0xB800) {                 /* a network? A redirector */
        c->eax = c->eax & 0xFFFF0000 | 0xB801;
        R16(&c->ebx) = 8;
        r->eflags &= ~VF_CF;
        return;
    }
    if (ax == 0xB809) {
        R16(&c->eax) = 0x1401;
        r->eflags &= ~VF_CF;
        return;
    }
    if (ax >> 8 != 0x11)
        return;
    if (!al) {
        *(vu8 *)&c->eax = 0xFF;
        r->eflags &= ~VF_CF;
        return;
    }
    if (!(k = call_new()))
        return;
    k->c = c;
    k->vm = r->ebx;
    fill_request(k);
    switch (al) {
    case 1: case 2: case 3: case 4: case 5: case 0x0E: case 0x0F: case 0x11: case 0x13: case 0x19: case 0x1B: case 0x1C:
        mine = with_name(k, al);
        break;
    case 0x0B:
        if (dos.version >= 0x0400)
            break;                      /* (fall through) */
    case 6: case 7: case 8: case 9: case 0x0A: case 0x21:
        mine = with_file(k, al);
        break;
    case 0x0C:
        mine = room(k);
        break;
    case 0x16: case 0x17: case 0x18: case 0x2E:
        mine = opened(k, al);
        break;
    case 0x1D: {                        /* a program ends: its files are closed already */
        vu32 bx = c->eax, fl = c->eflags;
        mail_process_end(k->vm, sda_psp(k->vm));
        print_process_end(k->vm);
        net_other(k, al);
        c->eax = bx;
        c->eflags = fl;
        break;                          /* (others hear of it, too) */
    }
    case 0x1E:
        mine = function(k);
        break;
    case 0x23:
        mine = whole(k);
        break;
    default:
        if (al >= 0x80 && al <= 0x8F && 0xF857 >> (al - 0x80) & 1) {   /* (80h-82h, 84h, 86h, 8Bh-8Fh) */
            net_other(k, al);
            mine = 1;
        }
    }
    call_free(k);
    if (mine)
        r->eflags &= ~VF_CF;
}
