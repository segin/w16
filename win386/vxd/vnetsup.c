/**
 * @file vnetsup.c
 * @brief w16's VNETSUP.386, device 0480h of Windows for Workgroups 3.11
 * (ARCHITECTURE.md 12.50): what its network drivers share: SYSTEM.INI's
 * [Network] section, read and checked once; what became of each driver at the
 * start, which WFWNET.DRV asks for; the procedures to be called when Windows
 * ends; a password's answer to a server's challenge.
 */
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

void __cdecl vmm_test_sys_vm(struct vregs *r);
void __cdecl vmm_map_flat(struct vregs *r);
void __cdecl vmm_config_dir(struct vregs *r);
void __cdecl vmm_profile_string(struct vregs *r);
vu32 __cdecl _HeapAllocate(vu32 n, vu32 flags);
void __cdecl ifs_version(struct vregs *r);
vu32 __cdecl ifs_message(const char *text, vu32 code, vu32 list);

/* what can be wrong with a setting (WFWNET.DRV has the words) */
#define S_MISSING   0x17D5
#define S_SHORT     0x17D6
#define S_LONG      0x17D7
#define S_LOW       0x17D8
#define S_HIGH      0x17D9
#define S_LIST      0x17E9
#define E_NOMEM     8

/** @brief A drive of [Network]'s A: to Z: keys. */
#pragma pack(1)
struct drive {
    vu8 letter;
    const char *value;
    vu32 one;
    struct drive *next;
};

/** @brief The settings, as service 1 hands them out. */
struct settings {
    char *root, *computer, *workgroup, *comment;        /* 00 */
    vu32 ncomment;                      /* 10 with its NUL */
    vu32 dgrambufs, workbufs, workbuf_size;             /* 14 */
    vu32 keepconn, sesstimeout;         /* 20 */
    vu32 charcount, chartime;           /* 28 */
    vu32 exclude;                       /* 30 LANAs, a bit each */
    vu32 rawbuf, priority, autodisconnect, droptime;    /* 34 */
    vu8 directhost, maintain, lmannounce, audit;        /* 44 */
    vu32 auditevents, auditsize;        /* 48 */
    vu32 slow;                          /* 50 LANAs */
    vu8 prefer[8];                      /* 54 LANAs, FFh at the end */
    struct drive *drives;               /* 5C */
};

/** @brief A driver's report: 8 bytes and its record. */
struct report {
    struct report *next;
    vu32 version, build;
    vu32 status, device;
    vu16 len;                           /* of the record, from status on */
    vu8 r, text;                        /* 1: a string follows */
    char s[1];
};
#pragma pack()

struct settings settings = { 0 };
vu8 settings_ok = 0;
static struct report *reports = 0;
static void (__cdecl *ends[4])(void) = { 0 };
static vu32 nends = 0;

/* ---- small things ---- */

static void copy(void *d, const void *s, vu32 n)
{
    vu8 *a = (vu8 *)d;
    const vu8 *b = (const vu8 *)s;
    while (n--)
        *a++ = *b++;
}
static void zero(void *d, vu32 n)
{
    vu8 *a = (vu8 *)d;
    while (n--)
        *a++ = 0;
}
static vu32 len(const char *s)
{
    vu32 n = 0;
    while (s[n])
        n++;
    return n;
}
static char up(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }
static int same(const char *a, const char *b)
{
    while (*a && up(*a) == up(*b))
        a++, b++;
    return up(*a) == up(*b);
}
static void *alloc(vu32 n)
{
    void *p = (void *)_HeapAllocate(n, 1);
    return p;
}

/* ---- what the drivers report ---- */

/** @brief Service 3: a driver tells what became of it. @param version its
 * own two numbers @param rec its record: the error, its device, the record's length, a name */
vu32 __cdecl vnetsup_report(vu32 version, vu32 build, const vu8 *rec)
{
    vu32 n = *(const vu16 *)(rec + 8);
    struct report *p, **pp;
    if (n < 12 || !(p = (struct report *)alloc(sizeof *p + n)))
        return 0;
    p->version = version;
    p->build = build;
    copy(&p->status, rec, n);
    for (pp = &reports; *pp; pp = &(*pp)->next) ;
    *pp = p;
    return 0;
}

/** @brief Service 2: f is called when Windows ends, the last one first. */
vu32 __cdecl vnetsup_shutdown_add(void (__cdecl *f)(void))
{
    if (nends < sizeof ends / sizeof ends[0])
        ends[nends++] = f;
    return 0;
}

/**
 * @brief The API (INT 2Fh AX=1684h, BX=0480h), of V86 and protected-mode
 * programs: AX what, ES:BX a block.
 *
 * 0: the report of the device whose number is at +0Ch goes there. 1, 2:
 * WFWNET.DRV hands over the words for the drivers' errors, and the drivers'
 * names: back is the code whose words are wanted, which the next call
 * brings (the first brings an empty string); 0 after the last. IFSMGR keeps
 * them.
 */
void __cdecl vnetsup_api(struct vregs *r)
{
    static const vu16 errors[] = {
        0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43,
        0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x1806, 0
    };
    static const vu16 devices[] = { 0x480, 0x481, 0x482, 0x32, 0 };
    static vu32 at[2] = { 0, 0 };
    struct client_regs *c = (struct client_regs *)r->ebp;
    const vu16 *t;
    struct vregs q;
    struct report *p;
    vu32 fn = c->eax & 0xFFFF, e = 0, n, *k;
    char *b, *s;
    if (fn > 2) {
        c->eax = c->eax & 0xFFFF0000 | 1;
        c->eflags |= VF_CF;
        return;
    }
    zero(&q, sizeof q);
    q.eax = 0x3810;                     /* ES:BX */
    q.ebp = r->ebp;
    vmm_map_flat(&q);
    b = q.eax == 0xFFFFFFFF ? 0 : (char *)q.eax;
    if (!fn) {
        for (p = b ? reports : 0; p && p->device != *(vu32 *)(b + 12); p = p->next) ;
        if (p)
            copy(b, &p->version, 8 + p->len);
        else
            e = 2;
    } else {
        t = fn == 1 ? errors : devices;
        k = &at[fn - 1];
        n = b ? len(b) : 0;
        if (*k && t[*k - 1] && n && (s = (char *)alloc(n + 1)) != 0) {
            copy(s, b, n + 1);
            ifs_message(s, t[*k - 1], fn - 1);
        }
        e = t[*k];
        if (e)
            ++*k;
    }
    c->eax = c->eax & 0xFFFF0000 | e;
}

/* ---- the settings ---- */

/** @brief One of them. */
struct key {
    const char *name;
    vu8 kind, at;                       /* K_*; where it goes */
    vu32 def, min, max;
};
#define K_NAME  0                       /* must be there */
#define K_ROOT  1
#define K_TEXT  2
#define K_NUM   3
#define K_HEX   4
#define K_AUTO  5                       /* no, yes, auto: 0, 2, 1 */
#define K_BOOL  6
#define K_LANAS 7                       /* a bit each */
#define K_ORDER 8                       /* one after the other */
/* in the order Microsoft's reads them: what comes after a wrong one stays 0 */
static const struct key keys[] = {
    { "COMPUTERNAME", K_NAME, 0x04, 0, 1, 15 },
    { "WORKGROUP", K_NAME, 0x08, 0, 1, 15 },
    { "COMMENT", K_TEXT, 0x0C, 0, 0, 49 },
    { "NUMDGRAMBUF", K_NUM, 0x14, 3, 0, 16 },
    { "NUMWORKBUF", K_NUM, 0x18, 4, 1, 16 },
    { "SIZWORKBUF", K_NUM, 0x1C, 2820, 1024, 16384 },
    { "KEEPCONN", K_NUM, 0x20, 600, 0, 65000 },
    { "SESSTIMEOUT", K_NUM, 0x24, 45, 10, 30000 },
    { "CHARCOUNT", K_NUM, 0x28, 16, 1, 1024 },
    { "CHARTIME", K_NUM, 0x2C, 250, 0, 65000 },
    { "EXCLUDE", K_LANAS, 0x30, 0, 0, 7 },
    { "RAWBUF", K_NUM, 0x34, 64, 0, 1024 },
    { "PRIORITY", K_NUM, 0x38, 80, 10, 9000 },
    { "MAINTAINSERVERLIST", K_AUTO, 0x45, 1, 0, 2 },
    { "LMANNOUNCE", K_BOOL, 0x46, 0, 0, 1 },
    { "AUDITENABLED", K_BOOL, 0x47, 0, 0, 1 },
    { "AUDITEVENTS", K_HEX, 0x48, 0x3FF, 0, 0x3FF },
    { "AUDITLOGSIZE", K_NUM, 0x4C, 50, 1, 999 },
    { "SLOWLANAS", K_LANAS, 0x50, 0, 0, 31 },
    { "PREFTRANS", K_ORDER, 0x54, 0, 0, 31 },
    { "AUTODISCONNECT", K_NUM, 0x3C, 60, 0, 65000 },
    { "DROPTIME", K_NUM, 0x40, 10, 5, 2880 },
    { "DIRECTHOST", K_AUTO, 0x44, 1, 0, 2 },
    { "LANROOT", K_ROOT, 0x00, 0, 0, 78 },
};

/** @brief SYSTEM.INI's [Network] key; 0: not there. */
static const char *ini(const char *key)
{
    struct vregs r;
    zero(&r, sizeof r);
    r.esi = (vu32)"Network";
    r.edi = (vu32)key;
    vmm_profile_string(&r);
    return r.eflags & VF_CF ? 0 : (const char *)r.edx;
}

static int number(const char *s, vu32 base, vu32 *v)
{
    vu32 d, n = 0;
    *v = 0;
    for (;; s++, n++) {
        char c = up(*s);
        d = c >= '0' && c <= '9' ? c - '0' : base == 16 && c >= 'A' && c <= 'F' ? c - 'A' + 10 : 99;
        if (d >= base)
            return n != 0;
        *v = *v * base + d;
    }
}

/** @brief 0 no, 1 yes, 2 auto, 3 neither. */
static vu32 yes_no(const char *s)
{
    static const char *const words[] = { "no", "off", "false", "0", "yes", "on", "true", "1", "auto", "2" };
    int i;
    for (i = 0; i < 10; i++)
        if (same(s, words[i]))
            return i < 4 ? 0 : i < 8 ? 1 : 2;
    return 3;
}

/** @brief A list of LANAs, one digit each, commas between them. @return 0 or an error */
static vu32 lanas(const char *s, vu32 max, vu32 *bits, vu8 *order)
{
    vu32 n = 0;
    for (;;) {
        while (*s == ' ' || *s == '\t')
            s++;
        if (!*s)
            return 0;                   /* (none; a comma at the end) */
        if (*s < '0' || *s > '9' || (vu32)(*s - '0') > max)
            return S_LIST;
        if (bits)
            *bits |= 1u << *s - '0';
        else if (n < 7)
            order[n] = (vu8)(*s - '0');
        n++;
        s++;
        while (*s == ' ' || *s == '\t')
            s++;
        if (!*s)
            return 0;
        if (*s++ != ',')
            return S_LIST;
    }
}

/** @brief Reads and checks one. @return 0 or what is wrong */
static vu32 read_key(const struct key *k)
{
    const char *s = ini(k->name);
    vu8 *d = (vu8 *)&settings + k->at;
    vu32 v, n, i, root_cut = 0;
    char *t;
    switch (k->kind) {
    case K_NAME: case K_ROOT: case K_TEXT:
        if (!s && k->kind == K_NAME)
            return S_MISSING;
        if (k->kind == K_ROOT && (!s || !*s)) {
            struct vregs r;
            zero(&r, sizeof r);
            vmm_config_dir(&r);
            s = (const char *)r.edx;
        }
        if (k->kind == K_ROOT) {        /* (no backslash at its end) */
            settings.ncomment = len(settings.comment) + 1;
            n = len(s);
            if (n > 3 && s[n - 1] == '\\')
                root_cut = 1;
        }
        if (!s)
            s = "";
        n = len(s) - root_cut;
        root_cut = 0;
        if (n < k->min)
            return S_SHORT;
        if (n > k->max || (k->kind == K_TEXT && n == k->max)) {
            if (k->kind != K_TEXT)
                return S_LONG;
            n = k->max - 1;
        }
        t = (char *)alloc(n + 1);
        if (!t)
            return E_NOMEM;
        for (i = 0; i < n; i++)
            t[i] = k->kind == K_TEXT ? s[i] : up(s[i]);
        *(char **)d = t;
        return 0;
    case K_NUM: case K_HEX:
        v = k->def;
        if (s && *s)
            number(s, k->kind == K_HEX ? 16 : 10, &v);
        if (v < k->min)
            return S_LOW;
        if (v > k->max)
            return S_HIGH;
        *(vu32 *)d = v;
        return 0;
    case K_AUTO: case K_BOOL:
        *d = (vu8)k->def;
        if (!s || !*s)
            return 0;
        v = yes_no(s);
        if (v > k->max)
            return 0;                   /* (neither: as if it were not there) */
        *d = (vu8)(k->kind == K_BOOL ? v : v == 1 ? 2 : v == 2 ? 1 : 0);
        return 0;
    case K_LANAS:
        return lanas(s ? s : "", k->max, (vu32 *)d, 0);
    case K_ORDER:
        return lanas(s ? s : "", k->max, 0, d);
    }
    return 0;
}

/** @brief At Sys_Critical_Init: all of them, up to the first that is wrong,
 * which our own report names. */
static void read_settings(void)
{
    static vu8 rec[12 + 24] = { 1 };
    vu32 i, e = 0, n;
    struct vregs r;
    zero(rec, sizeof rec);
    *(vu32 *)(rec + 4) = 0x480;
    *(vu16 *)(rec + 8) = 12;
    settings.root = "";
    for (i = 0; i < 8; i++)
        settings.prefer[i] = 0xFF;
    zero(&r, sizeof r);
    ifs_version(&r);
    if (r.eax == 0x16) {
        for (i = 0; i < sizeof keys / sizeof keys[0] && !e; i++)
            e = read_key(&keys[i]);
        if (e) {
            *(vu32 *)rec = e;
            if (e != E_NOMEM) {
                n = len(keys[i - 1].name) + 1;
                rec[11] = 1;
                copy(rec + 12, keys[i - 1].name, n);
                *(vu16 *)(rec + 8) = (vu16)(12 + n);
            }
        } else
            settings_ok = 1;
    }
    vnetsup_report(0x30A, 0x86, rec);
}

/** @brief At Init_Complete: the drives to be connected. */
static void read_drives(void)
{
    static char name[3] = { 'A', ':', 0 };
    struct drive *d, **pp = &settings.drives;
    const char *s;
    char c, *t;
    for (c = 'A'; c <= 'Z'; c++) {
        name[0] = c;
        if (!(s = ini(name)) || !(d = (struct drive *)alloc(sizeof *d + len(s) + 1)))
            continue;
        t = (char *)(d + 1);
        copy(t, s, len(s) + 1);
        d->letter = (vu8)c;
        d->value = t;
        d->one = 1;
        *pp = d;
        pp = &d->next;
    }
}

/** @brief The control procedure. */
void __cdecl vnetsup_control(struct vregs *r)
{
    struct vregs q;
    r->eflags &= ~VF_CF;
    switch (r->eax) {
    case SYS_CRITICAL_INIT:
        read_settings();
        break;
    case INIT_COMPLETE:
        read_drives();
        break;
    case END_PM_APP:                    /* Windows itself has ended when it is the System VM's */
        zero(&q, sizeof q);
        q.ebx = r->ebx;
        vmm_test_sys_vm(&q);
        if (q.eflags & VF_ZF)
            while (nends)
                ends[--nends]();
        break;
    }
}

/* ---- a password's answer ----
 * LAN Manager's: DES (FIPS 46-3) of fixed text with the password as key,
 * twice; then of the challenge with that as key, three times. */

static const vu8 t_ip[64] = {
    58, 50, 42, 34, 26, 18, 10, 2, 60, 52, 44, 36, 28, 20, 12, 4, 62, 54, 46, 38, 30, 22, 14, 6, 64, 56, 48, 40, 32, 24, 16, 8,
    57, 49, 41, 33, 25, 17, 9, 1, 59, 51, 43, 35, 27, 19, 11, 3, 61, 53, 45, 37, 29, 21, 13, 5, 63, 55, 47, 39, 31, 23, 15, 7
};
static const vu8 t_p[32] = {
    16, 7, 20, 21, 29, 12, 28, 17, 1, 15, 23, 26, 5, 18, 31, 10, 2, 8, 24, 14, 32, 27, 3, 9, 19, 13, 30, 6, 22, 11, 4, 25
};
static const vu8 t_pc1[56] = {
    57, 49, 41, 33, 25, 17, 9, 1, 58, 50, 42, 34, 26, 18, 10, 2, 59, 51, 43, 35, 27, 19, 11, 3, 60, 52, 44, 36,
    63, 55, 47, 39, 31, 23, 15, 7, 62, 54, 46, 38, 30, 22, 14, 6, 61, 53, 45, 37, 29, 21, 13, 5, 28, 20, 12, 4
};
static const vu8 t_pc2[48] = {
    14, 17, 11, 24, 1, 5, 3, 28, 15, 6, 21, 10, 23, 19, 12, 4, 26, 8, 16, 7, 27, 20, 13, 2,
    41, 52, 31, 37, 47, 55, 30, 40, 51, 45, 33, 48, 44, 49, 39, 56, 34, 53, 46, 42, 50, 36, 29, 32
};
/* the S-boxes, two entries a byte, row by row */
static const vu32 t_s[8][8] = {
    { 0xE4D12FB8, 0x3A6C5907, 0x0F74E2D1, 0xA6CB9538, 0x41E8D62B, 0xFC973A50, 0xFC824917, 0x5B3EA06D },
    { 0xF18E6B34, 0x972DC05A, 0x3D47F28E, 0xC01A69B5, 0x0E7BA4D1, 0x58C6932F, 0xD8A13F42, 0xB67C05E9 },
    { 0xA09E63F5, 0x1DC7B428, 0xD709346A, 0x285ECBF1, 0xD6498F30, 0xB12C5AE7, 0x1AD06987, 0x4FE3B52C },
    { 0x7DE3069A, 0x1285BC4F, 0xD8B56F03, 0x472C1AE9, 0xA690CB7D, 0xF13E5284, 0x3F06A1D8, 0x945BC72E },
    { 0x2C417AB6, 0x853FD0E9, 0xEB2C47D1, 0x50FA3986, 0x421BAD78, 0xF9C5630E, 0xB8C71E2D, 0x6F09A453 },
    { 0xC1AF9268, 0x0D34E75B, 0xAF427C95, 0x61DE0B38, 0x9EF528C3, 0x704A1DB6, 0x432C95FA, 0xBE17608D },
    { 0x4B2EF08D, 0x3C975A61, 0xD0B7491A, 0xE35C2F86, 0x14BDC37E, 0xAF680592, 0x6BD814A7, 0x950FE23C },
    { 0xD2846FB1, 0xA93E50C7, 0x1FD8A374, 0xC56B0E92, 0x7B419CE2, 0x06ADF358, 0x21E74A8D, 0xFC90356B }
};

/** @brief A bit of a string of bytes, the first is number 1. */
static vu32 bit(const vu8 *b, vu32 n) { return b[(n - 1) / 8] >> (7 - (n - 1) % 8) & 1; }

/** @brief One block. @param key7 56 bits @param in, out 8 bytes */
static void des(const vu8 *key7, const vu8 *in, vu8 *out)
{
    vu8 cd[56], w[64], k[48];
    vu32 i, r, l = 0, h = 0, f, x, t;
    for (i = 0; i < 56; i++)            /* (the table counts the parity bits, which are not here) */
        cd[i] = (vu8)bit(key7, t_pc1[i] - (t_pc1[i] - 1) / 8);
    for (i = 0; i < 32; i++) {
        l = l << 1 | bit(in, t_ip[i]);
        h = h << 1 | bit(in, t_ip[i + 32]);
    }
    for (r = 0; r < 16; r++) {
        for (t = r < 2 || r == 8 || r == 15 ? 1 : 2; t; t--) {
            vu8 a = cd[0], b = cd[28];
            for (i = 0; i < 27; i++) {
                cd[i] = cd[i + 1];
                cd[i + 28] = cd[i + 29];
            }
            cd[27] = a;
            cd[55] = b;
        }
        for (i = 0; i < 48; i++)
            k[i] = cd[t_pc2[i] - 1];
        f = 0;
        for (i = 0; i < 8; i++) {       /* six bits of h, the neighbours' at both ends */
            for (x = 0, t = 0; t < 6; t++)
                x = x << 1 | (h >> (31 - (i * 4 + t + 31) % 32) & 1) ^ k[i * 6 + t];
            t = (x >> 4 & 2 | x & 1) * 16 + (x >> 1 & 15);
            f = f << 4 | t_s[i][t / 8] >> (28 - t % 8 * 4) & 15;
        }
        for (i = 0, x = 0; i < 32; i++)
            x = x << 1 | f >> (32 - t_p[i]) & 1;
        x ^= l;
        l = h;
        h = x;
    }
    for (i = 0; i < 32; i++) {          /* the first permutation backwards, the halves exchanged */
        w[t_ip[i] - 1] = (vu8)(h >> (31 - i) & 1);
        w[t_ip[i + 32] - 1] = (vu8)(l >> (31 - i) & 1);
    }
    for (i = 0; i < 8; i++)
        for (out[i] = 0, t = 0; t < 8; t++)
            out[i] = (vu8)(out[i] << 1 | w[i * 8 + t]);
    zero(cd, sizeof cd);
    zero(k, sizeof k);
}

/** @brief Service 5. @param challenge 8 bytes @param password 14, in capitals
 * @param answer 24 bytes */
vu32 __cdecl vnetsup_answer(const vu8 *challenge, const vu8 *password, vu8 *answer)
{
    static const vu8 text[9] = "KGS!@#$%";
    vu8 h[21], c[8];
    vu32 i;
    zero(h, sizeof h);
    copy(c, challenge, 8);
    des(password, text, h);
    des(password + 7, text, h + 8);
    for (i = 0; i < 3; i++)
        des(h + 7 * i, c, answer + 8 * i);
    zero(h, sizeof h);
    return 0;
}
