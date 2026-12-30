/**
 * @file ini.c
 * @brief PROTMAN.DOS: PROTOCOL.INI is read into the image the drivers go through: sections (next, previous, name),
 * right after each its keywords (next, previous, name, how many values), after each of those its values (0 a
 * number or 1 a text, the length, itself); addresses are far ones, 0 ends a list. After it a byte that makes the sum 0.
 * It begins at offset 0 of a segment, as Microsoft's does.
 */
#include "protman.h"

#define MOST 8192

u8 dynamic, bind_status;
char priority[PRIORITIES][16];
u8 far *image;
u16 image_length;

struct section { struct section far *next, far *before; char name[16]; };
struct keyword { struct keyword far *next, far *before; char name[16]; u16 count; };

static u8 *base, *at;                   /* the image, and its end */
static u16 file;
static u8 buffer[128];
static u16 have, used;
static u8 broken;
static char line[256];
static struct section *section;
static struct keyword *keyword;

extern int dos_open_file(const char *path);
#pragma aux dos_open_file = "mov ax, 3D00h" "int 21h" "jnc ok" "mov ax, -1" "ok:" parm [dx] value [ax];
extern int dos_read(int f, void *to, int n);
#pragma aux dos_read = "mov ah, 3Fh" "int 21h" "jnc ok" "mov ax, -1" "ok:" parm [bx] [dx] [cx] value [ax];
extern void dos_close(int f);
#pragma aux dos_close = "mov ah, 3Eh" "int 21h" parm [bx] modify [ax];

/** @brief An address in the image as others see it */
static void far *place(void *p) { return ADDRESS(SEGMENT(base) + ((u16)base >> 4), (u8 *)p - base); }

/** @brief The next character, a line's end as 10, 0 at the end */
static u8 next_char(void)
{
    int n;
    if (used == have) {
        n = dos_read(file, buffer, sizeof buffer);
        if (n < 0) { broken = 1; n = 0; }
        have = n;
        used = 0;
        if (!n) return 0;
    }
    if (buffer[used] == 0x1A || !buffer[used]) { return 0; }
    return buffer[used++];
}

/** @brief A line without its comment. @return is there one? */
static int next_line(void)
{
    int n = 0, any = 0, quoted = 0, comment = 0;
    u8 c;
    while ((c = next_char()) != 0) {
        any = 1;
        if (c == 10) break;
        if (c == 13) continue;
        if (c == '"') quoted = !quoted;
        if (c == ';' && !quoted) comment = 1;
        if (!comment && n < 255) line[n++] = c;
    }
    line[n] = 0;
    return any;
}

static int blank(char c) { return c == ' ' || c == 9 || c == 11 || c == 12; }

/** @brief Room in the image, cleared */
static void *room(u16 n)
{
    u8 *p = at;
    if (at - base + n > MOST) return 0;
    clear(p, n);
    at += n;
    return p;
}

static struct keyword *new_keyword(void)
{
    struct keyword *k = room(sizeof *k);
    if (k && keyword) { k->before = place(keyword); keyword->next = place(k); }
    if (k) keyword = k;
    return k;
}

/** @brief One value. @param s,n its letters @param quoted it is a text whatever is in it @return what is wrong */
static const char *value(const char *s, int n, int quoted)
{
    const char *d = s;
    u8 *p;
    u32 v = 0, digit;
    int minus = 0, i, hex;
    if (n && (*d == '-' || *d == '+')) { minus = *d == '-'; d++; }
    if (!quoted && d < s + n && *d >= '0' && *d <= '9') {
        hex = s + n - d > 2 && *d == '0' && (d[1] | 32) == 'x';
        if (hex) d += 2;
        for (; d < s + n; d++) {
            digit = upper_case(*d);
            digit = digit >= '0' && digit <= '9' ? digit - '0' : digit >= 'A' && digit <= 'F' ? digit - 'A' + 10 : 99;
            if (digit >= (hex ? 16 : 10)) return hex ? "a hexadecimal number has a wrong digit" : "a number has a wrong digit";
            if (hex ? v >> 28 : v > 429496729 || v == 429496729 && digit > 5) return "a number is too large";
            v = (hex ? v << 4 : (v << 3) + (v << 1)) + digit;
        }
        if (!hex && v > (minus ? 0x80000000 : 0x7FFFFFFF)) return "a number is too large";
        if (minus) v = 0 - v;
        if (!(p = room(8))) return "it is too long";
        W(p + 2) = 4;
        D(p + 4) = v;
    } else {
        if (!(p = room(5 + n))) return "it is too long";
        W(p) = 1;
        W(p + 2) = n + 1;
        for (i = 0; i < n; i++) p[4 + i] = s[i];
    }
    keyword->count++;
    return 0;
}

static const char *one_line(void)
{
    const char *p = line, *q, *e;
    int n;
    while (blank(*p)) p++;
    if (!*p) return 0;
    if (*p == '[') {
        struct section *s;
        if (section && !keyword && !new_keyword()) return "it is too long";     /* (one without any has an empty one) */
        if (!(s = room(sizeof *s))) return "it is too long";
        if (section) { s->before = place(section); section->next = place(s); }
        section = s;
        keyword = 0;
        for (p++; blank(*p); p++) ;
        for (n = 0; *p && *p != ']' && !blank(*p); p++) if (n < 15) s->name[n++] = upper_case(*p);
        return 0;
    }
    if (!section) return "a setting comes before the first section";
    if (!new_keyword()) return "it is too long";
    for (n = 0; *p && *p != '=' && !blank(*p); p++) if (n < 15) keyword->name[n++] = upper_case(*p);
    while (blank(*p)) p++;
    if (!*p) return 0;
    if (*p != '=') return "a setting has no =";
    for (p++; ; ) {
        while (blank(*p) || *p == ',') p++;
        if (!*p) return 0;
        if (*p == '"') {
            for (q = ++p; *q && *q != '"'; q++) ;
            if (!*q) return "a text has no \" at its end";
            e = value(p, q - p, 1);
            p = q + 1;
        } else {
            for (q = p; *q && *q != ',' && !blank(*q); q++) ;
            e = value(p, q - p, 0);
            p = q;
        }
        if (e) return e;
    }
}

/** @brief A value of a keyword, by its number; 0: there are not so many */
static u8 far *nth(struct keyword far *k, int n)
{
    u8 far *p = (u8 far *)(k + 1);
    if (n >= k->count) return 0;
    while (n--) p += 4 + W(p + 2);
    return p;
}

static int yes_or_no(struct keyword far *k, u8 *to)
{
    u8 far *p = nth(k, 0);
    if (k->count != 1 || W(p) != 1) return 0;
    if (same_name((char far *)p + 4, "YES")) *to = 1;
    else if (same_name((char far *)p + 4, "NO")) *to = 0;
    else return 0;
    return 1;
}

/** @brief The section with DRIVERNAME=PROTMAN$ is ours. */
static const char *our_own(void)
{
    struct section far *s;
    struct keyword far *k;
    u8 far *p;
    int i;
    for (s = (struct section far *)image; s; s = s->next) {
        for (k = (struct keyword far *)(s + 1); k; k = k->next)
            if (same_name(k->name, "DRIVERNAME") && (p = nth(k, 0)) != 0 && W(p) == 1 && same_name((char far *)p + 4, "PROTMAN$")) break;
        if (!k) continue;
        for (k = (struct keyword far *)(s + 1); k; k = k->next) {
            if (same_name(k->name, "DYNAMIC")) { if (!yes_or_no(k, &dynamic)) return "DYNAMIC= is neither YES nor NO"; }
            else if (same_name(k->name, "BINDSTATUS")) { if (!yes_or_no(k, &bind_status)) return "BINDSTATUS= is neither YES nor NO"; }
            else if (same_name(k->name, "PRIORITY")) {
                if (!k->count || k->count > PRIORITIES) return "PRIORITY= has none or too many names";
                for (i = 0; i < k->count; i++) {
                    p = nth(k, i);
                    if (W(p) != 1 || W(p + 2) > 16) return "PRIORITY= has something that is no name";
                    copy(priority[i], p + 4, W(p + 2));
                }
            } else if (!same_name(k->name, "DRIVERNAME")) return "PROTMAN$'s section has an unknown setting";
        }
    }
    return 0;
}

const char *read_ini(const char *path, u8 *to)
{
    const char *e = 0;
    int f = dos_open_file(path);
    if (f == -1) return "it cannot be opened";
    file = f;
    base = at = to;                     /* (at a paragraph) */
    while (!e && next_line()) e = one_line();
    dos_close(f);
    if (broken) return "it cannot be read";
    if (e) return e;
    if (!section) return "it is empty";
    if (!keyword && !new_keyword()) return "it is too long";
    image = place(base);
    image_length = at - base;
    sum_image();
    return our_own();
}

void sum_image(void)
{
    u16 i;
    u8 n = 0;
    for (i = 0; i < image_length; i++) n += image[i];
    image[image_length] = 0 - n;
}

int image_good(void)
{
    u16 i;
    u8 n = 0;
    if (!image) return 0;
    for (i = 0; i <= image_length; i++) n += image[i];
    return !n;
}
