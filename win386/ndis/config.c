/**
 * @file config.c
 * @brief NDIS.386: PROTOCOL.INI, read once when Windows starts; files for
 * cards' drivers; the log NDISLOG.TXT in the Windows directory (ndis.h).
 */
#include "ndis.h"

void __cdecl vmm_cur_vm(struct vregs *r);
void __cdecl vmm_begin_crit(struct vregs *r);
void __cdecl vmm_end_crit(struct vregs *r);
void __cdecl vmm_nest_v86(struct vregs *r);
void __cdecl vmm_exec_int(struct vregs *r);
void __cdecl vmm_nest_end(struct vregs *r);
void __cdecl vmm_save_client(struct vregs *r);
void __cdecl vmm_restore_client(struct vregs *r);
vu32 __cdecl vmm_temp_v86(vu32 n, vu32 flags);
vu32 __cdecl vmm_temp_v86_free(void);
void __cdecl vmm_profile_string(struct vregs *r);
void __cdecl vmm_config_dir(struct vregs *r);
void __cdecl vmm_machine_info(struct vregs *r);

int started, ending;
static char *ini;                       /* its text; lines end with 0 */
static vu32 inilen;

/* ---- DOS, while Windows starts ---- */

#define ROOM 1024
static vu32 low;                        /* memory for DOS */
static struct client_regs saved;
static struct client_regs *dos_begin(void)
{
    struct vregs r;
    vu32 vm;
    if (!(low = vmm_temp_v86(ROOM, 0))) return 0;
    zero(&r, sizeof r); vmm_cur_vm(&r); vm = r.ebx;
    r.eax = 0; r.ecx = 0; vmm_begin_crit(&r);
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
    vmm_temp_v86_free();
}
/** @brief INT 21h, DS:DX our memory. @return AX, -1: an error */
static int dos(struct client_regs *c, vu32 ax, vu32 bx, vu32 cx)
{
    struct vregs r;
    c->eax = ax; c->ebx = bx; c->ecx = cx; c->edx = low & 15;
    c->ds = c->es = (vu16)(low >> 4);
    c->eflags = c->eflags & ~0x401u | 0x200;
    zero(&r, sizeof r);
    vmm_cur_vm(&r); r.eax = 0x21; r.ebp = (vu32)c;
    vmm_exec_int(&r);
    return c->eflags & 1 ? -1 : (int)(c->eax & 0xFFFF);
}
/** @brief dir and name put together. */
static void path(char *to, const char *dir, const char *name)
{
    vu32 n = 0;
    while (*dir && n < 120) to[n++] = *dir++;
    if (n && to[n - 1] != '\\' && to[n - 1] != ':') to[n++] = '\\';
    while (*name && n < 143) to[n++] = *name++;
    to[n] = 0;
}
/** @brief The Windows directory, or where SYSTEM.INI says network drivers are. */
static const char *place(int k)
{
    struct vregs r;
    zero(&r, sizeof r);
    if (!k) { vmm_config_dir(&r); return r.eflags & VF_CF ? 0 : (const char *)r.edx; }
    r.esi = (vu32)"Network Drivers"; r.edi = (vu32)"DevDir";
    vmm_profile_string(&r);
    return r.eflags & (VF_CF | VF_ZF) ? 0 : (const char *)r.edx;
}
/** @brief A whole file, two bytes 0 behind it. @return 0: not there */
static char *load(const char *name, vu32 *n)
{
    struct client_regs *c;
    char p[144], *t = 0;
    const char *dir;
    int h = -1, k, i;
    vu32 at = 0;
    *n = 0;
    if (started || !(c = dos_begin())) return 0;
    for (k = 0; k < 2 && h < 0; k++) {
        if (!(dir = place(k))) continue;
        path(p, dir, name);
        for (i = 0; (((char *)low)[i] = p[i]) != 0; i++) ;
        h = dos(c, 0x3D00, 0, 0);
    }
    if (h >= 0) {
        i = dos(c, 0x4202, (vu32)h, 0);         /* to the end and low & 15 bytes on: dos() has DX so */
        *n = i < 0 ? 0 : (vu32)i + ((c->edx & 0xFFFF) << 16) - (low & 15);
        if ((t = alloc(*n + 2)) != 0) {
            dos(c, 0x3E00, (vu32)h, 0);         /* opened anew: at its beginning */
            for (i = 0; (((char *)low)[i] = p[i]) != 0; i++) ;
            h = dos(c, 0x3D00, 0, 0);
            while (h >= 0 && at < *n && (k = dos(c, 0x3F00, (vu32)h, ROOM)) > 0) {
                if ((vu32)k > *n - at) k = (int)(*n - at);
                copy(t + at, (void *)low, (vu32)k);
                at += (vu32)k;
            }
            *n = at;
        }
        if (h >= 0) dos(c, 0x3E00, (vu32)h, 0);
    }
    dos_end();
    return t;
}

/* ---- the log ---- */

static char logged[2048];               /* what is to be written yet */
static vu32 nlogged;
/** @brief A line for NDISLOG.TXT. While Windows runs nothing is written (no
 *         DOS call is safe where drivers say something): only at the start. */
void log_line(const char *s)
{
    struct client_regs *c;
    const char *dir;
    char p[144];
    int h, i;
    vu32 n = 0;
    if (started) return;
    if (s) while (*s && nlogged < sizeof logged) logged[nlogged++] = *s++;
    if (!(dir = place(0)) || !(c = dos_begin())) return;
    path(p, dir, "NDISLOG.TXT");
    for (i = 0; (((char *)low)[i] = p[i]) != 0; i++) ;
    if ((h = dos(c, 0x3C00, 0, 0)) >= 0) {
        while (n < nlogged) {
            vu32 k = nlogged - n > ROOM ? ROOM : nlogged - n;
            copy((void *)low, logged + n, k);
            if (dos(c, 0x4000, (vu32)h, k) <= 0) break;
            n += k;
        }
        dos(c, 0x3E00, (vu32)h, 0);
    }
    dos_end();
}

/* ---- PROTOCOL.INI ---- */

int config_read(void)
{
    vu32 i;
    if (!(ini = load("PROTOCOL.INI", &inilen))) return 0;
    for (i = 0; i < inilen; i++) if (ini[i] == '\r' || ini[i] == '\n' || ini[i] == 26) ini[i] = 0;
    return 1;
}
static const char *skip(const char *p) { while (*p == ' ' || *p == '\t') p++; return p; }
/** @brief Is this name, with only blanks behind it up to end, that one? */
static int names(const char *p, const char *name, char end)
{
    while (*name && up(*p) == up(*name)) p++, name++;
    return !*name && *skip(p) == end;
}
/** @brief A key's value in the first section of that name. */
const char *config_get(const char *sec, const char *key)
{
    static char value[256];
    const char *p, *end = ini + inilen;
    int in = 0;
    vu32 n = 0;
    if (!ini) return 0;
    for (p = ini; p < end; ) {
        const char *q = skip(p);
        if (*q == '[') { if (in) return 0; in = names(q + 1, sec, ']'); }
        else if (in && *q != ';' && names(q, key, '=')) {
            while (*q != '=') q++;
            for (q = skip(q + 1); *q && *q != ';' && n < sizeof value - 1; ) value[n++] = *q++;
            while (n && (value[n - 1] == ' ' || value[n - 1] == '\t')) n--;
            value[n] = 0;
            return value;
        }
        while (p < end && *p) p++;
        p++;
    }
    return 0;
}
char *words(const char *v)
{
    vu32 n;
    char *t, *to;
    for (n = 0; v[n]; n++) ;
    if (!(t = to = alloc(n + 2))) return 0;
    while (*v) {
        while (*v == ' ' || *v == '\t' || *v == ',') v++;
        if (!*v) break;
        while (*v && *v != ' ' && *v != '\t' && *v != ',') *to++ = *v++;
        *to++ = 0;
    }
    return t;
}
static int number(const char *p, int hex, vu32 *v)
{
    int some = 0, neg = 0;
    if (*p == '-') neg = 1, p++;
    if (*p == '0' && up(p[1]) == 'X') p += 2, hex = 1;
    for (*v = 0; ; p++, some = 1) {
        char c = up(*p);
        if (c >= '0' && c <= '9') *v = *v * (hex ? 16 : 10) + c - '0';
        else if (hex && c >= 'A' && c <= 'F') *v = *v * 16 + c - 'A' + 10;
        else break;
    }
    if (neg) *v = 0 - *v;
    return some;
}

/** a driver's look at its section, and what it was given */
struct given { struct given *next; struct param p; };
struct cfg { char sec[64]; struct given *given; };
void __cdecl NdisOpenConfiguration(STATUS *st, struct cfg **cfg, struct where *w)
{
    struct cfg *c = alloc(sizeof *c);
    *cfg = c;
    trace("config %s\n", w->section->p);
    if (!c) { *st = ST_RESOURCES; return; }
    upper(c->sec, w->section->p, sizeof c->sec);
    *st = ST_OK;
}
void __cdecl NdisCloseConfiguration(struct cfg *c)
{
    struct given *g, *next;
    if (!c) return;
    for (g = c->given; g; g = next) { next = g->next; mfree(g); }
    mfree(c);
}
/** @param type 0 a number, 1 one in hexadecimal, 2 text, 3 several words */
void __cdecl NdisReadConfiguration(STATUS *st, struct param **out, struct cfg *c, struct str *key, vu32 type)
{
    static const char *const own[] = { "ProcessorType", "DosMajorVersion", "DosMinorVersion", "Environment", "BusType" };
    struct vregs r;
    struct given *g;
    const char *v;
    char *w = 0;
    vu32 i, n = 0, k = 0;
    *st = ST_FAILURE; *out = 0;
    for (i = 0; i < 5; i++) if (names(key->p, own[i], 0)) {
        zero(&r, sizeof r); svc(vmm_machine_info, &r);
        n = i == 1 ? r.eax >> 8 & 0xFF : i == 2 ? r.eax & 0xFF : i == 4 ? r.ebx & 0x40000 ? 3 : r.ebx & 0x80000 ? 2 : 1 : 0;
        break;
    }
    v = i < 5 ? 0 : config_get(c->sec, key->p);
    trace("read %s type %x (%b): %s\n", key->p, type, key, v);
    if (i == 5) {
        if (!v) return;
        if (type < 2 && !number(v, type == 1, &n)) return;
        if (type == 3) { if (!(w = words(v))) { *st = ST_RESOURCES; return; } for (k = 0; w[k]; k++) while (w[k]) k++; }
        else for (k = 0; v[k]; k++) ;
    }
    if (!(g = alloc(sizeof *g + k + 2))) { if (w) mfree(w); *st = ST_RESOURCES; return; }
    g->next = c->given; c->given = g;
    if (i < 5) type = 0;
    g->p.type = type;
    if (type < 2) g->p.u.n = n;
    else {
        copy(g + 1, w ? w : v, k);
        g->p.u.s.p = (char *)(g + 1); g->p.u.s.len = g->p.u.s.max = (vu16)(k + 1);
    }
    if (w) mfree(w);
    *out = &g->p;
    *st = ST_OK;
}
/** @brief A card's address, when PROTOCOL.INI gives it another one. */
void __cdecl NdisReadNetworkAddress(STATUS *st, vu8 **addr, vu32 *len, struct cfg *c)
{
    const char *v = config_get(c->sec, "NETWORKADDRESS");
    struct given *g;
    vu32 n = 0, d = 0;
    vu8 b[16], x = 0;
    *st = ST_FAILURE; *len = 0;
    if (!v && !(v = config_get(c->sec, "NETADDRESS"))) return;
    for (; *v && n < 16; v++) {
        char k = up(*v);
        if (k >= '0' && k <= '9') k -= '0'; else if (k >= 'A' && k <= 'F') k -= 'A' - 10; else continue;       /* (quotes, hyphens) */
        x = (vu8)(x << 4 | k);
        if (d++ & 1) b[n++] = x;
    }
    if (!n || !(g = alloc(sizeof *g + n))) return;
    g->next = c->given; c->given = g;
    copy(g + 1, b, n);
    *addr = (vu8 *)(g + 1); *len = n;
    *st = ST_OK;
}
/* (machines of those kinds: not known here) */
void __cdecl NdisReadEisaSlotInformation(STATUS *st, void *cfg, vu32 *slot, void *data) { (void)cfg; (void)slot; (void)data; *st = ST_FAILURE; }
void __cdecl NdisReadMcaPosInformation(STATUS *st, void *cfg, vu32 *slot, void *data) { (void)cfg; (void)slot; (void)data; *st = ST_FAILURE; }

/* ---- files: what some cards are to be given at the start ---- */

struct file { char *data; vu32 n; };
void __cdecl NdisOpenFile(STATUS *st, struct file **fh, vu32 *n, struct str *name, vu32 highest)
{
    struct file *f = alloc(sizeof *f);
    (void)highest;
    *fh = f; *st = ST_RESOURCES;
    if (!f) return;
    if (!(f->data = load(name->p, &f->n))) { mfree(f); *fh = 0; *st = ST_FAILURE; return; }
    *n = f->n;
    *st = ST_OK;
}
void __cdecl NdisMapFile(STATUS *st, void **buf, struct file *f) { *buf = f->data; *st = ST_OK; }
void __cdecl NdisUnmapFile(struct file *f) { (void)f; }
void __cdecl NdisCloseFile(struct file *f) { if (f) { mfree(f->data); mfree(f); } }

/** @brief A card's driver complains. @param n so many numbers follow */
void __cdecl NdisWriteErrorLogEntry(struct adapter *a, vu32 code, vu32 n, vu32 first, ...)
{
    static const char *const what[] = { "Unknown error", "Not enough memory", "Settings are not right", "Out of what it needs", "No card was found",
        "The interrupt cannot be had", "The driver failed", "The driver's version is not right", "Time ran out", "The card's address is not right",
        "These settings do not go", "It gave wrong data", "A setting is missing", "The adapter is there twice", "The port is not to be read", "It has no memory" };
    char b[300];
    const char *s;
    vu32 k = 0, i, *v = &first;
    if (a) for (s = a->name; *s; ) b[k++] = *s++;
    if (k) { b[k++] = ':'; b[k++] = ' '; }
    for (s = what[code >= 0xAA000001 && code <= 0xAA00000F ? code & 15 : 0]; *s; ) b[k++] = *s++;
    for (i = 0; i <= n && i <= 8; i++) {        /* the code, then the numbers */
        vu32 x = i ? v[i - 1] : code, d;
        b[k++] = i ? ',' : ' '; b[k++] = i ? ' ' : '(';
        for (d = 8; d--; ) b[k++] = "0123456789ABCDEF"[x >> 4 * d & 15];
        if (!i) b[k++] = ')';
    }
    b[k++] = '\r'; b[k++] = '\n'; b[k] = 0;
    log_line(b);
}
