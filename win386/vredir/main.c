/**
 * @file main.c
 * @brief VREDIR.386: start-up and end, settings, small things
 * (ARCHITECTURE.md 12.29).
 */
#include "vr.h"

struct settings set = { 1 };
vu32 sys_vm = 0, provider = 0, started = 0;
vu8 rank[NNET] = { 1 };

/* ---- small things ---- */

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

/** @brief Text for COM1 with [network] RedirDebug=1. */
void dbg(const char *s)
{
    int i;
    if (!set.debug)
        return;
    for (; *s; s++) {
        for (i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) ;
        outb(0x3F8, *s);
    }
}
void dbgx(vu32 v)
{
    char s[10];
    int i;
    for (i = 0; i < 8; i++)
        s[i] = "0123456789ABCDEF"[v >> (28 - 4 * i) & 15];
    s[8] = ' ';
    s[9] = 0;
    dbg(s);
}

void *alloc(vu32 n) { return (void *)_HeapAllocate(n, HEAPZERO); }
void mfree(void *p)
{
    if (p)
        _HeapFree((vu32)p, 0);
}

static void movs(void *d, const void *s, vu32 n);
#pragma aux movs = "mov edx, ecx" "shr ecx, 2" "rep movsd" "mov ecx, edx" "and ecx, 3" "rep movsb" \
    parm [edi] [esi] [ecx] modify exact [edi esi ecx edx];
static void stos(void *d, vu32 n);
#pragma aux stos = "xor eax, eax" "mov edx, ecx" "shr ecx, 2" "rep stosd" "mov ecx, edx" "and ecx, 3" "rep stosb" \
    parm [edi] [ecx] modify exact [edi ecx edx eax];
void copy(void *d, const void *s, vu32 n) { movs(d, s, n); }
void zero(void *d, vu32 n) { stos(d, n); }

vu32 len(const char *s)
{
    vu32 n = 0;
    while (s[n])
        n++;
    return n;
}
char up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
int same(const char *a, const char *b)
{
    while (*a && up(*a) == up(*b))
        a++, b++;
    return up(*a) == up(*b);
}
void copys(char *d, const char *s, vu32 size)
{
    while (--size > 0 && *s)
        *d++ = *s++;
    *d = 0;
}
vu32 r16(const vu8 *p) { return *(const vu16 *)p; }
vu32 r32(const vu8 *p) { return *(const vu32 *)p; }
void w16(vu8 *p, vu32 v) { *(vu16 *)p = (vu16)v; }
void w32(vu8 *p, vu32 v) { *(vu32 *)p = v; }

vu32 now(void)
{
    struct vregs r;
    zero(&r, sizeof r);
    ifs_net_time(&r);
    return r.eax;
}
vu32 ticks(void)
{
    struct vregs r;
    zero(&r, sizeof r);
    vmm_system_time(&r);
    return r.eax;
}

static const vu8 mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

/** @brief Seconds since 1970 as DOS's date (high word) and time. */
vu32 unix_to_dos(vu32 t)
{
    vu32 d = t / 86400, s = t % 86400, y = 1970, m = 0, n;
    if (t < 315532800)                  /* 1980 */
        return 0;
    for (;; y++) {
        n = y % 4 ? 365 : 366;
        if (d < n)
            break;
        d -= n;
    }
    for (;; m++) {
        n = mdays[m] + (m == 1 && y % 4 == 0);
        if (d < n)
            break;
        d -= n;
    }
    return (y - 1980) << 25 | (m + 1) << 21 | (d + 1) << 16 | s / 3600 << 11 | s / 60 % 60 << 5 | s % 60 / 2;
}

/** @brief DOS's date and time as seconds since 1970; 0 for none. */
vu32 dos_to_unix(vu32 v)
{
    vu32 y = (v >> 25) + 1980, m = v >> 21 & 15, d = v >> 16 & 31, i, n = 0;
    if (!m || m > 12 || !d)
        return 0;
    for (i = 1970; i < y; i++)
        n += i % 4 ? 365 : 366;
    for (i = 0; i < m - 1; i++)
        n += mdays[i] + (i == 1 && y % 4 == 0);
    return (n + d - 1) * 86400 + (v >> 11 & 31) * 3600 + (v >> 5 & 63) * 60 + (v & 31) * 2;
}

/* ---- settings ---- */

/** @brief SYSTEM.INI's [network] key, or def. */
const char *setting(const char *key, const char *def)
{
    struct vregs r;
    zero(&r, sizeof r);
    r.edx = (vu32)def;
    r.esi = (vu32)"network";
    r.edi = (vu32)key;
    vmm_profile_string(&r);
    return r.edx ? (const char *)r.edx : def;
}
static vu32 number(const char *s)
{
    vu32 v = 0;
    for (; *s >= '0' && *s <= '9'; s++)
        v = v * 10 + *s - '0';
    return v;
}
static void upper(char *s)
{
    for (; *s; s++)
        *s = up(*s);
}

static void settings(void)
{
    struct vregs r;
    vu32 n;
    zero(&set, sizeof set);
    set.debug = number(setting("RedirDebug", "0"));
    copys(set.computer, setting("ComputerName", ""), 16);
    copys(set.workgroup, setting("Workgroup", "WORKGROUP"), 16);
    copys(set.comment, setting("Comment", ""), 49);
    copys(set.user, setting("UserName", ""), 21);
    upper(set.computer);
    upper(set.workgroup);
    upper(set.user);
    zero(&r, sizeof r);
    vmm_config_dir(&r);                 /* (there only while Windows starts) */
    copys(set.windir, (const char *)r.edx, sizeof set.windir);
    n = len(set.windir);
    if (n > 3 && set.windir[n - 1] == '\\')
        set.windir[n - 1] = 0;
    set.timeout = number(setting("SessTimeout", "45"));
    set.keep = number(setting("KeepConn", "600"));
    set.raw_read = up(*setting("RawRead", "yes")) != 'N';
    set.cache = up(*setting("CacheFiles", "yes")) != 'N';
    set.lm_announce = up(*setting("LMAnnounce", "no")) == 'Y';
    {
        const char *s = setting("PrefTrans", "");
        for (n = 0; n < NNET; n++)
            rank[n] = 0xFF;
        for (n = 1; *s; s++)
            if (*s >= '0' && *s <= '7' && rank[*s - '0'] == 0xFF)
                rank[*s - '0'] = (vu8)n++;
        rank[NIPX] = 0;                 /* (IPX, where a server answers there, before all) */
    }
    set.raw_write = up(*setting("RawWrite", "yes")) != 'N';
}

/* ---- start and end ---- */

static void __cdecl timer(struct event *e, struct ioreq *p)
{
    (void)p;
    if (!started)
        return;
    smb_tick();
    ifs_sched_event(e, 500);
}
static struct event tick_event = { 0, 0, 0, timer, 0, 0 };

/** @brief Windows ends (VNETSUP calls it). */
static void __cdecl shutdown(void)
{
    if (!started)
        return;
    dbg("VR shutdown\r\n");
    mail_stop();
    started = 0;
    ifs_deregister(provider, 4);
    nb_stop();
    nw_stop();
}

/** @brief SYSTEM.INI's drives, [network] X:=\\\\SERVER\\SHARE: IFSMGR has them from
 * now on; each is connected when it is first used. */
static void ini_drives(void)
{
    static char key[3] = { 'A', ':', 0 };
    static char share[80];
    vu8 use[26];                        /* as NetUseAdd's level 1 */
    const char *s;
    vu32 e;
    for (key[0] = 'A'; key[0] <= 'Z'; key[0]++) {
        s = setting(key, "");
        if (s[0] != '\\' || s[1] != '\\')
            continue;
        copys(share, s, sizeof share);
        zero(use, sizeof use);
        use[0] = key[0];
        use[1] = ':';
        *(char **)(use + 0x0A) = share;
        e = ifs_mount_name(use, provider, 1);
        if (set.debug) {
            dbg("VR drive "); dbg(key); dbgx(e); dbg("\r\n");
        }
    }
}

/** @brief Init_Complete: the transports have registered. */
static void start(void)
{
    struct vregs r;
    static vu32 me[3] = { 0, 0x481, 12 };
    net_start();
    mail_start();
    list_start();
    if (vr_dos_redirector()) {          /* (network drives are its affair) */
        dbg("VR a redirector is there\r\n");
        return;
    }
    if (set.computer[0])
        nw_start();
    if (!set.computer[0] || !nb_start())
        return;
    vnetsup_status(0x310, 0x86, (vu32)me);
    provider = ifs_register_net(vr_mount, 0x16);
    vnetsup_shutdown(shutdown);
    ifs_register_mailslot(vr_mailslot, 0x16);
    zero(&r, sizeof r);
    r.eax = 0x04840026;
    r.esi = (vu32)vr_hook26;
    vmm_hook_service(&r);
    vr_hook26_prev = r.esi;
    started = 1;
    net_server();
    ifs_sched_event(&tick_event, 500);
    ini_drives();
    dbg("VR provider "); dbgx(provider); dbg("\r\n");
}

/** @brief The control procedure. */
void __cdecl vr_control(struct vregs *r)
{
    struct vregs q;
    r->eflags &= ~VF_CF;
    switch (r->eax) {
    case SYS_CRITICAL_INIT:
        zero(&q, sizeof q);
        vmm_get_sys_vm(&q);
        sys_vm = q.ebx;
        zero(&q, sizeof q);
        vnetsup_version(&q);
        if (q.eax != 0x86)
            r->eflags |= VF_CF;
        break;
    case DEVICE_INIT:
        settings();
        break;
    case INIT_COMPLETE:
        start();
        if (started) {                  /* (WFWNET.DRV asks for it when a user logs on) */
            static char name[16] = { 1 };
            int i;
            for (i = 0; i < 15; i++)
                name[i] = i < len(set.computer) ? set.computer[i] : ' ';
            name[15] = 0;
            vr_dos_name(name, 2);
        }
        break;
    }
}
