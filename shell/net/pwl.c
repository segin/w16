/**
 * @file pwl.c
 * @brief NET.EXE: lists of passwords (ARCHITECTURE.md 15.27). Not a safe place:
 * the key has 32 bits, is made of the password in capitals and is the same for
 * each part of the file. The format is Windows for Workgroups 3.11's, whose
 * programs read and write the same files.
 *
 * The file: B0h 4Dh 46h 4Eh, how often it was changed (4 bytes), how many
 * entries (2), their numbers in order (255), each number's part (255, FFh:
 * none); then with RC4, its key anew for each: 20 bytes of the owner's name and 17
 * places in the file; 16 parts, the entries whose name's first byte has that
 * number in its low four bits, each with its length (2, 0 ends the part; it may be
 * more than what is in it), its name's
 * and value's (2, 2), number, kind, name, value.
 */
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pwl.h"

#define PARTS 16
#define MOST 255
#define HEAD 0x208
#define FIRST 0x23E                     /* the first part's place */

struct entry { unsigned char number, kind, name_length, value_length; char text[1]; };   /* the name, then the value */

static struct entry *entries[MOST];     /* in the file's order */
static int count, is_open, changed;
static unsigned long changes, key;
static char file_name[80], owner_name[20];

/* ---- RC4 ---- */

static unsigned char state[256], at_i, at_j;

static void start(void)
{
    const unsigned char *k = (unsigned char *)&key;
    unsigned i;
    unsigned char j = 0, t;
    for (i = 0; i < 256; i++) state[i] = i;
    for (i = 0; i < 256; i++) {
        j += state[i] + k[i & 3];
        t = state[i]; state[i] = state[j]; state[j] = t;
    }
    at_i = at_j = 0;
}

static void crypt(void *data, unsigned n)
{
    unsigned char *p = data, t;
    while (n--) {
        at_j += state[++at_i];
        t = state[at_i]; state[at_i] = state[at_j]; state[at_j] = t;
        *p++ ^= state[(unsigned char)(state[at_i] + state[at_j])];
    }
}

void pwl_password(const char *password)
{
    int i;
    unsigned long a = 0;
    for (i = 0; i < 14 && password[i]; i++) {
        a += (unsigned char)password[i];
        a = a << 7 | a >> 25;
    }
    key = a << 7 | a >> 25;             /* (the 0 at its end counts) */
    changed = 1;
}

/* ---- the list ---- */

void pwl_close(void)
{
    while (count) free(entries[--count]);
    is_open = changed = 0;
    key = 0;
}

int pwl_is_open(void) { return is_open; }

static void begin(const char *file, const char *owner, const char *password)
{
    pwl_close();
    strncpy(file_name, file, sizeof file_name - 1);
    memset(owner_name, 0, sizeof owner_name);
    strncpy(owner_name, owner, sizeof owner_name);
    pwl_password(password);
}

int pwl_make(const char *file, const char *owner, const char *password)
{
    begin(file, owner, password);
    changes = (unsigned long)-1;        /* (0 in the file) */
    is_open = 1;
    return 0;
}

/** @brief Reads the parts' entries; their order comes from the file's table. */
static int read_parts(FILE *f, const unsigned *place, const unsigned char *order, int n)
{
    static char data[252];
    int i, k;
    unsigned left, one[3];
    for (i = 0; i < PARTS; i++) {
        if (place[i + 1] < place[i] + 2) return PWL_CORRUPT;
        left = place[i + 1] - place[i];
        fseek(f, place[i], SEEK_SET);
        start();
        for (;;) {
            struct entry *e;
            if (left < 2 || fread(one, 2, 1, f) != 1) return PWL_CORRUPT;
            crypt(one, 2);
            if (!one[0]) break;
            if (one[0] < 8 || one[0] > 250 || one[0] > left || fread(data, one[0] - 2, 1, f) != 1) return PWL_CORRUPT;
            crypt(data, one[0] - 2);
            left -= one[0];
            memcpy(one + 1, data, 4);
            if (one[1] > 241 || one[2] > 241 || one[1] + one[2] + 8 > one[0] || count == MOST) return PWL_CORRUPT;
            if (!(e = malloc(sizeof *e + one[1] + one[2]))) return 8;
            e->number = data[4];
            e->kind = data[5];
            e->name_length = one[1];
            e->value_length = one[2];
            memcpy(e->text, data + 6, one[1] + one[2]);
            entries[count++] = e;
        }
    }
    if (count != n) return PWL_CORRUPT;
    for (i = 0; i < n; i++)
        for (k = i; k < n; k++)
            if (entries[k]->number == order[i]) {
                struct entry *e = entries[i];
                entries[i] = entries[k];
                entries[k] = e;
                break;
            }
    return 0;
}

int pwl_open(const char *file, const char *owner, const char *password)
{
    static unsigned char head[FIRST];
    unsigned place[PARTS + 1];
    FILE *f;
    int e;
    begin(file, owner, password);
    if (!(f = fopen(file, "rb"))) return PWL_NO_FILE;
    if (fread(head, sizeof head, 1, f) != 1 || *(unsigned long *)head != 0x4E464DB0 || *(unsigned *)(head + 8) > MOST)
        e = PWL_BAD_FILE;
    else {
        start();
        crypt(head + HEAD, FIRST - HEAD);
        memcpy(place, head + HEAD + 20, sizeof place);
        changes = *(unsigned long *)(head + 4);
        if (memicmp(head + HEAD, owner_name, sizeof owner_name)) e = PWL_WRONG;
        else if (place[0] != FIRST || place[PARTS] > filelength(fileno(f))) e = PWL_CORRUPT;
        else e = read_parts(f, place, head + 10, *(unsigned *)(head + 8));
    }
    fclose(f);
    if (e) { pwl_close(); return e; }
    changed = 0;
    is_open = 1;
    return 0;
}

int pwl_save(void)
{
    static unsigned char head[FIRST];
    static char new_name[80], data[252];
    unsigned *place = (unsigned *)(head + HEAD + 20), length;
    unsigned long at = FIRST;
    char *p;
    FILE *f;
    int i, k;
    if (!is_open || !changed) return 0;
    strcpy(new_name, file_name);
    if ((p = strrchr(new_name, '.')) != NULL) strcpy(p, ".PW$");
    memset(head, 0, sizeof head);
    memset(head + 0x109, 0xFF, 255);
    *(unsigned long *)head = 0x4E464DB0;
    *(unsigned long *)(head + 4) = changes + 1;
    *(unsigned *)(head + 8) = count;
    for (i = 0; i < count; i++) {
        head[10 + i] = entries[i]->number;
        head[0x109 + entries[i]->number] = entries[i]->text[0] & 15;
    }
    memcpy(head + HEAD, owner_name, sizeof owner_name);
    if (!(f = fopen(new_name, "wb"))) return 5;
    fwrite(head, sizeof head, 1, f);    /* (again with the places) */
    for (i = 0; i < PARTS; i++) {
        place[i] = at;
        start();
        for (k = 0; k < count; k++) {
            struct entry *e = entries[k];
            if ((e->text[0] & 15) != i) continue;
            /* (as Microsoft's: a byte more after a password, which is in no length but the entry's) */
            length = 8 + e->name_length + e->value_length;
            ((unsigned *)data)[0] = length;
            ((unsigned *)data)[1] = e->name_length;
            ((unsigned *)data)[2] = e->value_length;
            data[6] = e->number;
            data[7] = e->kind;
            memcpy(data + 8, e->text, length - 8);
            data[length] = 0;
            if (e->kind != PWL_SETTING) ++*(unsigned *)data, length++;
            crypt(data, length);
            fwrite(data, length, 1, f);
            at += length;
        }
        memset(data, 0, 2);
        crypt(data, 2);
        fwrite(data, 2, 1, f);
        at += 2;
    }
    place[PARTS] = at;
    start();
    crypt(head + HEAD, FIRST - HEAD);
    rewind(f);
    fwrite(head, sizeof head, 1, f);
    i = ferror(f);
    if (fclose(f) || i || at > 0xFFFF) { remove(new_name); return 5; }  /* (the old list stays) */
    remove(file_name);
    if (rename(new_name, file_name)) return 5;
    changes++;
    changed = 0;
    return 0;
}

static int find(int kind, const char *name, int n)
{
    int i;
    for (i = 0; i < count; i++)
        if (entries[i]->kind == kind && entries[i]->name_length == n && !memicmp(entries[i]->text, name, n)) return i;
    return -1;
}

int pwl_get(int kind, const char *name, char *to, int size) { return pwl_get_long(kind, name, strlen(name), to, size); }

int pwl_get_long(int kind, const char *name, int length, char *to, int size)
{
    int i = find(kind, name, length), n;
    if (i < 0) return -1;
    n = entries[i]->value_length;
    if (n >= size) n = size - 1;
    memcpy(to, entries[i]->text + entries[i]->name_length, n);
    to[n] = 0;
    return n;
}

int pwl_put(int kind, const char *name, const char *value, int length)
{
    int n = strlen(name), i = find(kind, name, n), k, number;
    struct entry *e;
    if (!n || n + length > 241) return 87;
    if (i >= 0 && entries[i]->value_length == length && !memcmp(entries[i]->text + n, value, length)) return 0;
    if (i >= 0) number = entries[i]->number;
    else {
        if (!length) return 0;
        for (number = 0; number < MOST; number++) {
            for (k = 0; k < count && entries[k]->number != number; k++) ;
            if (k == count) break;
        }
        if (number == MOST) return PWL_FULL;
    }
    if (length) {
        if (!(e = malloc(sizeof *e + n + length))) return 8;
        e->number = number;
        e->kind = kind;
        e->name_length = n;
        e->value_length = length;
        memcpy(e->text, name, n);
        memcpy(e->text + n, value, length);
        if (i < 0) {                    /* (the newest first) */
            memmove(entries + 1, entries, count++ * sizeof *entries);
            i = 0;
        } else
            free(entries[i]);
        entries[i] = e;
    } else {
        free(entries[i]);
        memmove(entries + i, entries + i + 1, (--count - i) * sizeof *entries);
    }
    changed = 1;
    return 0;
}
