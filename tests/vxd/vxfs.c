/**
 * @file vxfs.c
 * @brief VXFS.386, a probe VxD of w16's own (test only): a local file system
 * beside VFAT.386, to see how Windows for Workgroups' file system manager
 * (IFSMGR) shares the disks out between two (tests/smb/ifscmp.sh, vfatfs and
 * vfatfs1). It takes the partition that starts at sector [386Enh] VXFSStart
 * and shows a few files that are in no disk; the disk is not touched. It is
 * read-only (error 5). VXFSFirst=1: it registers as number 0, which is asked last.
 *
 * To COM1, a line each: "VXFS number" the number it got, "VXFS mount" the
 * first sector and what is asked, "VXFS end".
 */
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

void __cdecl vmm_profile_dec(struct vregs *r);

#pragma pack(1)
/** @brief A request block, as far as it is used here (ARCHITECTURE.md 12.52). */
struct ioreq {
    vu32 len;
    vu8 flags, user;
    vu16 sfn;
    vu32 pid;
    char *path;
    vu32 aux1;
    vu8 *data;
    vu16 options, error;
    vu32 rh, fh, pos, aux2;
};
#pragma pack()
typedef vu32 (__cdecl *proc)(struct ioreq *);
vu32 __cdecl ifs_register_local(proc f, vu32 version, vu32 first);

static vu32 start = 0;

static void put(char c)
{
    int i;
    for (i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) ;
    outb(0x3F8, c);
}
static void text(const char *s) { while (*s) put(*s++); }
static void hex(vu32 v)
{
    int n = 8;
    put(' ');
    while (n--)
        put("0123456789abcdef"[v >> n * 4 & 15]);
}

/* ---- what is there ---- */

#define WHEN 0x18217A00                 /* 1992-01-01 15:16 */
#define A_DIR 0x10
struct node { const char *path, *name; vu32 attr, size; };      /* name: as DOS has it, 8 and 3 */
static const struct node nodes[] = {
    { "\\HELLO.TXT", "HELLO   TXT", 0x21, 5000 },
    { "\\SUB", "SUB        ", A_DIR | 1, 0 },
    { "\\SUB\\INNER.TXT", "INNER   TXT", 0x21, 70000 },
    { "\\ZERO.DAT", "ZERO    DAT", 0x01, 0 },
};
#define NNODES (sizeof nodes / sizeof nodes[0])

/** @brief A file's byte. */
static vu8 byte_at(vu32 node, vu32 pos) { return (vu8)(pos * 7 + (pos >> 8) + node); }

/** @brief The node of a name. @return -1 none, -2 the root */
static int find(const char *s)
{
    vu32 i, k;
    if (!s[0] || (s[0] == '\\' && !s[1]))
        return -2;
    for (i = 0; i < NNODES; i++) {
        for (k = 0; nodes[i].path[k] && nodes[i].path[k] == s[k]; k++) ;
        if (!nodes[i].path[k] && !s[k])
            return i;
    }
    return -1;
}
/** @brief How much of a name is its directory's (without the last \). */
static vu32 parent(const char *s)
{
    vu32 i, n = 0;
    for (i = 0; s[i]; i++)
        if (s[i] == '\\')
            n = i;
    return n;
}
/** @brief Is the directory a name is in there? */
static int has_parent(const char *s)
{
    char d[16];
    vu32 i, n = parent(s);
    if (!n)
        return 1;
    if (n > 15)
        return 0;
    for (i = 0; i < n; i++)
        d[i] = s[i];
    d[n] = 0;
    return find(d) >= 0 && nodes[find(d)].attr & A_DIR;
}
static vu32 done(struct ioreq *p, vu32 e)
{
    p->error = (vu16)e;
    return e;
}
static vu32 missing(struct ioreq *p) { return done(p, has_parent(p->path) ? 2 : 3); }

/* ---- a file's procedures ---- */

static vu32 __cdecl f_read(struct ioreq *p)
{
    vu32 i, n = p->fh - 1, size = nodes[n].size;
    if (p->pos >= size)
        p->len = 0;
    else if (p->len > size - p->pos)
        p->len = size - p->pos;
    for (i = 0; i < p->len; i++)
        p->data[i] = byte_at(n, p->pos + i);
    p->data += p->len;
    p->pos += p->len;
    return done(p, 0);
}
static vu32 __cdecl f_seek(struct ioreq *p)
{
    if (p->flags == 2)
        p->pos += nodes[p->fh - 1].size;
    return done(p, 0);
}
static vu32 __cdecl f_times(struct ioreq *p)
{
    if (p->flags)
        return done(p, 5);
    p->aux2 = WHEN;
    return done(p, 0);
}
static vu32 __cdecl ok(struct ioreq *p) { return done(p, 0); }
static vu32 __cdecl denied(struct ioreq *p) { return done(p, 5); }
static vu32 __cdecl unknown(struct ioreq *p) { return done(p, 1); }

static const struct { vu32 head; proc f[7]; } fileprocs = {
    0x07010314, { f_seek, ok, ok, ok, f_times, unknown, unknown }
};

/* ---- the volume's ---- */

static vu32 __cdecl v_dir(struct ioreq *p)
{
    int n = find(p->path);
    if (p->flags != 2)
        return done(p, 5);
    return done(p, n == -2 || (n >= 0 && nodes[n].attr & A_DIR) ? 0 : 3);
}
static vu32 __cdecl v_attrib(struct ioreq *p)
{
    int n = find(p->path);
    if (n < 0)
        return missing(p);
    if (p->flags)
        return done(p, 5);
    p->len = nodes[n].attr;
    p->pos = nodes[n].size;
    p->aux2 = WHEN;
    return done(p, 0);
}
static vu32 __cdecl v_space(struct ioreq *p)
{
    p->len = 512;
    p->options = 2;
    p->pos = 1234;
    p->aux2 = 0;
    return done(p, 0);
}
static vu32 __cdecl v_open(struct ioreq *p)
{
    int n = find(p->path);
    vu32 *out = (vu32 *)p->aux1;
    if (n < 0 && !(p->options & 0x10))
        return missing(p);
    if (n < 0 || nodes[n].attr & A_DIR || p->options != 1 || (p->flags & 7) == 1 || (p->flags & 7) == 2)
        return done(p, 5);
    out[0] = (vu32)f_read;
    out[1] = (vu32)denied;
    out[2] = (vu32)&fileprocs;
    p->fh = n + 1;
    p->len = nodes[n].attr;
    p->pos = nodes[n].size;
    p->aux2 = WHEN;
    p->options = 1;
    return done(p, 0);
}

/** @brief A search: its own bytes of the transfer area are 1 to 11 the
 * pattern, 12 the attributes, 13 the next node, 14 the directory (node + 1, 0 the root). */
static vu32 __cdecl v_search(struct ioreq *p)
{
    vu8 *d = p->data;
    vu32 i, k, n;
    if (!p->flags) {
        const char *s = p->path + parent(p->path);
        if (!has_parent(p->path))
            return done(p, 3);
        if (*s == '\\')
            s++;
        for (i = 0; i < 11; i++)
            d[1 + i] = ' ';
        for (i = 0; *s && i < 11; s++) {
            if (*s == '.')
                i = 8;
            else if (*s == '*') {
                for (k = i < 8 ? 8 : 11; i < k; i++)
                    d[1 + i] = '?';
            } else
                d[1 + i++] = *s;
        }
        d[12] = (vu8)p->len;
        d[13] = 0;
        d[14] = parent(p->path) ? 2 : 0;        /* (there is only one) */
    }
    for (n = d[13]; n < NNODES; n++) {
        if ((parent(nodes[n].path) != 0) != (d[14] != 0) || nodes[n].attr & A_DIR & ~d[12])
            continue;
        for (i = 0; i < 11 && (d[1 + i] == '?' || d[1 + i] == nodes[n].name[i]); i++) ;
        if (i < 11)
            continue;
        d[13] = (vu8)(n + 1);
        d[21] = (vu8)nodes[n].attr;
        *(vu32 *)(d + 22) = WHEN;
        *(vu32 *)(d + 26) = nodes[n].size;
        for (i = k = 0; i < 11; i++) {
            if (i == 8 && nodes[n].name[8] != ' ')
                d[30 + k++] = '.';
            if (nodes[n].name[i] != ' ')
                d[30 + k++] = nodes[n].name[i];
        }
        d[30 + k] = 0;
        return done(p, 0);
    }
    return done(p, 18);
}

static const struct { vu32 head; proc f[13]; } volprocs = {
    0x0D010314, { denied, v_dir, v_attrib, ok, v_space, v_open, denied, v_search, ok, ok, unknown, unknown, unknown }
};

/** @brief Is this partition ours? (4 1: it is given back.) */
static vu32 __cdecl mount(struct ioreq *p)
{
    text("VXFS mount");
    if (p->flags) {
        text(" back");
        hex(p->flags);
        text("\r\n");
        return done(p, 0);
    }
    hex(p->pos);
    text(p->pos == start ? " mine\r\n" : " no\r\n");
    if (p->pos != start)
        return done(p, 5);               /* (as VFAT refuses) */
    p->aux1 = (vu32)&volprocs;
    p->rh = 0x5658;
    return done(p, 0);
}

static vu32 setting(const char *name)
{
    struct vregs p;
    p.eax = 0;
    p.esi = 0;                                  /* [386Enh] */
    p.edi = (vu32)name;
    p.eflags = 0;
    vmm_profile_dec(&p);
    return p.eax;
}

/** @brief The control procedure. */
void __cdecl vxfs_control(struct vregs *r)
{
    r->eflags &= ~VF_CF;
    if (r->eax == DEVICE_INIT && (start = setting("VXFSStart")) != 0) {
        text("VXFS number");
        hex(ifs_register_local(mount, 0x16, setting("VXFSFirst")));
        text("\r\n");
    }
    if (r->eax == SYS_CRITICAL_EXIT && start)
        text("VXFS end\r\n");
}
