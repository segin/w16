/**
 * @file files.c
 * @brief VNBT.386: LMHOSTS and HOSTS, read when Windows starts and by NBTSTAT
 * -R and kept (Microsoft's reads them for each question, at times when DOS may
 * be busy), and the questions to DNS (nbt.h).
 */
#include "nbt.h"

void __cdecl vmm_cur_vm(struct vregs *r);
void __cdecl vmm_begin_crit(struct vregs *r);
void __cdecl vmm_end_crit(struct vregs *r);
void __cdecl vmm_nest_v86(struct vregs *r);
void __cdecl vmm_exec_int(struct vregs *r);
void __cdecl vmm_nest_end(struct vregs *r);
void __cdecl vmm_save_client(struct vregs *r);
void __cdecl vmm_restore_client(struct vregs *r);
vu32 __cdecl vmm_alloc_global_v86(vu32 n, vu32 flags);
void __cdecl dosmgr_indos(struct vregs *r);

/** a line's name and address */
struct entry { struct entry *next; vu32 ip; char name[16]; vu8 any; };  /* any: for all kinds, the last byte does not count */
static struct entry *entries;
static vu32 v86buf, started;
static struct client_regs saved;
#define BUFSIZE 512

static char up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }

/* ---- DOS ---- */

/** @brief DOS calls from here on. @return the client's registers, 0: DOS is busy */
static struct client_regs *dos_begin(void)
{
    struct vregs r;
    vu32 vm;
    zero(&r, sizeof r); vmm_cur_vm(&r); vm = r.ebx;
    r.eax = 0; r.ecx = 0; vmm_begin_crit(&r);
    if (started) {
        zero(&r, sizeof r); dosmgr_indos(&r);
        if (*(vu16 *)(r.eax + CB_HIGH_LINEAR(vm))) { vmm_end_crit(&r); return 0; }
    }
    zero(&r, sizeof r); r.edi = (vu32)&saved; r.ebx = vm; r.ebp = CB_CLIENT(vm);
    vmm_save_client(&r);
    vmm_nest_v86(&r);
    return (struct client_regs *)CB_CLIENT(vm);
}
static void dos_end(void)
{
    struct vregs r;
    zero(&r, sizeof r); vmm_cur_vm(&r); r.ebp = CB_CLIENT(r.ebx);
    vmm_nest_end(&r);
    r.esi = (vu32)&saved; vmm_restore_client(&r);
    vmm_end_crit(&r);
}
/** @brief INT 21h, DS:DX our buffer. @return AX, -1: an error */
static int dos(struct client_regs *c, vu32 ax, vu32 bx, vu32 cx)
{
    struct vregs r;
    c->eax = ax; c->ebx = bx; c->ecx = cx; c->edx = 0;
    c->ds = c->es = (vu16)(v86buf >> 4);
    c->eflags = c->eflags & ~0x401u | 0x200;
    zero(&r, sizeof r);
    vmm_cur_vm(&r); r.eax = 0x21; r.ebp = (vu32)c;
    vmm_exec_int(&r);
    return c->eflags & 1 ? -1 : (int)(c->eax & 0xFFFF);
}

/* ---- a file's lines ---- */

static const char *skip(const char *p) { while (*p == ' ' || *p == '\t') p++; return p; }
static int word(const char *p, const char *w) { while (*w && up(*p) == *w) p++, w++; return !*w; }
static void add(const char *name, vu32 ip, int any)
{
    struct entry *e = alloc(sizeof *e), **p;
    if (!e) return;
    copy(e->name, name, 16); e->ip = ip; e->any = (vu8)any;
    for (p = &entries; *p; p = &(*p)->next) ;
    *p = e;
}
/** @brief A name known for good; the last line about it counts. */
static void preset(const char *name, vu32 ip, int group)
{
    struct known *k = known_find(name);
    vu32 f = lock();
    if (!k && (k = known_new(name, 1)) != 0) { k->preset = 1; k->group = (vu8)group; }
    if (k && !group) k->n = 0;
    if (k && k->n < (group ? NIPS : 1)) k->ip[k->n++] = ip;
    flags_back(f);
}
static int read_file(struct client_regs *c, const char *path, int hosts, int depth);
/* #BEGIN_ALTERNATE: of the files named up to its end one is enough */
static int among, enough;

/** @brief One line. @param hosts HOSTS, not LMHOSTS @param depth 0: a file
 *         named by #INCLUDE is read too, now */
static void a_line(struct client_regs *c, const char *p, int hosts, int depth)
{
    char name[16];
    vu32 ip = 0, i, v;
    int any = 1;
    p = skip(p);
    if (!hosts && !depth && *p == '#') {
        if (word(p, "#BEGIN_ALTERNATE")) { among = 1; enough = 0; }
        else if (word(p, "#END_ALTERNATE")) among = enough = 0;
        else if (word(p, "#INCLUDE") && !enough) {
            char path[130];
            p = skip(p + 8);
            for (i = 0; *p > ' ' && i < sizeof path - 1; ) path[i++] = *p++;
            path[i] = 0;
            /* (not one on a server: there is no network yet) */
            if (i && !(path[0] == '\\' && path[1] == '\\') && read_file(c, path, 0, 1) && among) enough = 1;
        }
        return;
    }
    for (i = 0; i < 4; i++) {
        if (*p < '0' || *p > '9') return;
        for (v = 0; *p >= '0' && *p <= '9'; p++) v = v * 10 + *p - '0';
        if (v > 255 || i < 3 && *p++ != '.') return;
        ip |= v << (8 * i);
    }
    for (;;) {                          /* (HOSTS: all names of a line) */
        p = skip(p);
        if (!*p || *p == '#' || *p == '\r') return;
        for (i = 0; i < 16; i++) name[i] = i < 15 ? ' ' : 0;
        if (*p == '"' && !hosts) {      /* "NAME           \0x14" */
            for (p++, i = 0; *p && *p != '"'; ) {
                char c = *p++;
                if (c == '\\' && *p == '0' && up(p[1]) == 'X') {
                    for (p += 2, v = 0; *p >= '0' && *p <= '9' || up(*p) >= 'A' && up(*p) <= 'F'; p++) v = v * 16 + (*p <= '9' ? *p - '0' : up(*p) - 55);
                    c = (char)v;
                } else if (c == '\\' && *p == '\\') p++;
                else c = up(c);
                if (i < 16) { if (i == 15) any = 0; name[i++] = c; }
            }
            if (*p) p++;
        } else {
            for (i = 0; *p > ' ' && *p != '#'; p++) { if (i < 15) name[i] = up(*p); i++; }
            if (i > 15 && hosts) continue;      /* (too long for NetBIOS; LMHOSTS's are cut off) */
        }
        add(name, ip, any);
        if (!hosts) break;
    }
    /* LMHOSTS: #PRE known from now on, #DOM: a domain's controller */
    for (v = 0; *p; p++) {
        if (word(p, "#PRE")) {
            v = 1;
            if (!any) preset(name, ip, 0);
            else { name[15] = 0; preset(name, ip, 0); name[15] = 0x20; preset(name, ip, 0); name[15] = 3; preset(name, ip, 0); }
        }
        if (word(p, "#DOM:") && v) {
            char g[16];
            for (p += 5, i = 0; i < 15; i++) g[i] = *p > ' ' && *p != '#' ? up(*p++) : ' ';
            g[15] = 0x1C;
            preset(g, ip, 1);
            if (!*p) break;
        }
    }
}
/** @brief A file's lines. @return 0: it is not there */
static int read_file(struct client_regs *c, const char *path, int hosts, int depth)
{
    static char lines[2][256];
    static vu8 data[2][BUFSIZE];        /* (a file named in it uses DOS's buffer too) */
    char *line = lines[depth];
    vu8 *b = (vu8 *)v86buf;
    vu32 n = 0;
    int h, k, i;
    for (i = 0; path[i] && i < 129; i++) b[i] = path[i];
    b[i] = 0;
    if ((h = dos(c, 0x3D00, 0, 0)) < 0) return 0;
    while ((k = dos(c, 0x3F00, (vu32)h, BUFSIZE)) > 0) {
        copy(data[depth], b, BUFSIZE);
        for (i = 0; i < k; i++) {
            char x = (char)data[depth][i];
            if (x == '\n' || x == 26) { line[n] = 0; n = 0; a_line(c, line, hosts, depth); }
            else if (n < sizeof lines[0] - 1) line[n++] = x;
        }
    }
    line[n] = 0;
    a_line(c, line, hosts, depth);
    dos(c, 0x3E00, (vu32)h, 0);
    return 1;
}
/** @brief LMHOSTS and HOSTS read (anew). When DOS is busy: another time. */
void files_read(void)
{
    struct client_regs *c;
    struct entry *e;
    char path[140];
    vu32 i, k, f;
    const char *s = "HOSTS";
    f = lock(); known_purge(1); flags_back(f);
    if (!lmhosts[0] && !set_dns) { started = 1; return; }
    if (!v86buf) {
        v86buf = vmm_alloc_global_v86(BUFSIZE + 16, 0);
        if (!v86buf) return;
        v86buf = (v86buf + 15) & ~15u;
    }
    if (!(c = dos_begin())) return;
    f = lock();
    while ((e = entries) != 0) { entries = e->next; mfree(e); }
    flags_back(f);
    if (lmhosts[0]) {
        among = enough = 0;
        read_file(c, lmhosts, 0, 0);
    }
    if (set_dns) {
        for (i = 0; windir[i]; i++) path[i] = windir[i];
        if (i && path[i - 1] != '\\') path[i++] = '\\';
        for (k = 0; s[k]; k++) path[i++] = s[k];
        path[i] = 0;
        read_file(c, path, 1, 0);
    }
    dos_end();
    started = 1;
}
int files_find(const char *name, struct known *k)
{
    struct entry *e;
    for (e = entries; e; e = e->next) if (same(e->name, name, 15) && (e->any || e->name[15] == name[15])) {
        k->ip[0] = e->ip; k->n = 1; k->group = 0;
        return 1;
    }
    return 0;
}

/* ---- DNS ---- */

vu32 dns_server(vu32 which) { return dns[1] ? dns[which & 1] : dns[0]; }
vu32 dns_ask(vu8 *b, const char *name, vu32 which, vu32 id)
{
    struct nshdr *h = (struct nshdr *)b;
    vu8 *p = (vu8 *)(h + 1), *l;
    const char *s = domains;
    vu32 n;
    if (!dns[0]) return 0;
    for (which = dns[1] ? which >> 1 : which; ; which--) {      /* that suffix */
        while (*s == ' ' || *s == '\t') s++;
        if (!which) break;
        if (!*s) return 0;
        while (*s && *s != ' ' && *s != '\t') s++;
    }
    if (!*s && domains[0]) return 0;
    zero(h, sizeof *h);
    h->id = swap16((vu16)id); h->flags = swap16(0x100); h->qd = swap16(1);
    for (n = 15; n && name[n - 1] == ' '; n--) ;
    if (!n) return 0;
    *p++ = (vu8)n;
    copy(p, name, n); p += n;
    for (l = p, n = 0; *s && *s != ' ' && *s != '\t' && n < 200; s++, n++) {
        if (l == p) { *p++ = 0; }
        if (*s == '.') { l = p; continue; }
        *p++ = (vu8)*s; ++*l;
    }
    *p++ = 0; *p++ = 0; *p++ = 1; *p++ = 0; *p++ = 1;
    return (vu32)(p - b);
}
/** @brief Behind a name at b[at:]. @return 0: it does not end */
static vu32 behind(const vu8 *b, vu32 n, vu32 at)
{
    while (at < n && b[at]) { if (b[at] & 0xC0) return at + 2 <= n ? at + 2 : 0; at += b[at] + 1u; }
    return at < n ? at + 1 : 0;
}
vu32 dns_answer(vu8 *b, vu32 n, vu32 *ip)
{
    struct nshdr *h = (struct nshdr *)b;
    vu32 at = 12, k = swap16(h->qd), len;
    *ip = 0;
    if (swap16(h->flags) & 15) return 0;
    while (k--) if (!(at = behind(b, n, at)) || (at += 4) > n) return 0;
    for (k = swap16(h->an); k; k--) {
        if (!(at = behind(b, n, at)) || at + 10 > n) return 0;
        len = swap16(*(vu16 *)(b + at + 8));
        if (at + 10 + len > n) return 0;
        if (swap16(*(vu16 *)(b + at)) == 1 && len == 4) { copy(ip, b + at + 10, 4); return 1; }
        at += 10 + len;
    }
    return 0;
}
