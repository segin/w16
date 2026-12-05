/*
 * hfstest.c - host test of w16 WINHELP's help file system writer
 * (shell/winhelp/hfs.c): replays what 3.1's WINHELP was seen to do and
 * writes the files, to compare with the ones 3.1 left (tests/whobs.sh
 * WH3 and WH4 bring them back; they are not kept in the repository):
 *   hfstest ann0 OUT    Annotate opened on a file without annotations:
 *                       @LINK (no annotations) and @VERSION
 *   hfstest ann1 OUT    then "A note." saved for TOPICPOS 4Eh
 *   hfstest bmk1 OUT    WINHELP.BMK with NOTEPAD.HLP's bookmark "Mark one"
 *   hfstest bmk2 OUT    then a second bookmark "Third" (TOPICPOS 2D0h)
 *   hfstest many N      self-check (make test): N annotations written,
 *                       some deleted, some written again; the directory,
 *                       of as many pages and levels as that takes, read
 *                       back by hfs_load and by the .HLP reader (hlp.c)
 * Build: cc -DHLP_HOST -Ishell/winhelp -o build/hfstest tests/winhelp/hfstest.c
 *        shell/winhelp/hfs.c shell/winhelp/hlp.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hfs.h"

/* the .HLP reader's file: the file system being checked, in memory */
static const BYTE *mem;
static DWORD memsize;
LONG hio_open(const char *path) { (void)path; return mem ? 0 : -1; }
void hio_close(LONG fh) { (void)fh; }
BOOL hio_read(LONG fh, DWORD off, void *buf, WORD n)
{
    (void)fh;
    if (!mem || off > memsize || n > memsize - off)
        return FALSE;
    memcpy(buf, mem + off, n);
    return TRUE;
}
void *hio_alloc(DWORD n) { return calloc(1, n ? n : 1); }
void hio_free(void *p) { free(p); }

static const BYTE version[6] = { 0x08, 0x62, 0x6D, 0x66, 0x01, 0x00 };

static int bookmarks(HFS *f, int n)
{
    /* minor, date, count, size; then per bookmark TOPICPOS, 0, name */
    static const struct { DWORD pos; const char *name; } bm[] = { { 0x4E, "Mark one" }, { 0x2D0, "Third" } };
    BYTE b[256];
    int i, k = 10;
    for (i = 0; i < n; i++) {
        memset(b + k, 0, 8);
        b[k] = (BYTE)bm[i].pos;
        b[k + 1] = (BYTE)(bm[i].pos >> 8);
        strcpy((char *)b + k + 8, bm[i].name);
        k += 8 + strlen(bm[i].name) + 1;
    }
    b[0] = 0x15; b[1] = 0;
    b[2] = 0x84; b[3] = 0x02; b[4] = 0xB2; b[5] = 0x29;
    b[6] = (BYTE)n; b[7] = 0;
    b[8] = (BYTE)k; b[9] = 0;
    return hfs_put(f, "NOTEPAD29b20284", b, k);
}

/* annotation i's name and text */
static void note(int i, char *name, char *text)
{
    sprintf(name, "%d!0", 1000 + i * 7);
    sprintf(text, "note %d", i);
}

/* every annotation i that is kept[i] found with its text (the others
   not found), by hfs_get, by hfs_load of the bytes, and by the .HLP
   reader's directory lookup */
static int check(HFS *f, int n, const char *kept)
{
    HFS g;
    HLP h;
    int i, bad = 0;
    memset(&h, 0, sizeof h);
    if (!hfs_load(&g, f->buf, f->size)) {
        printf("hfstest: hfs_load fails\n");
        return 1;
    }
    mem = f->buf;
    memsize = f->size;
    h.fh = 0;
    h.dirstart = f->dirstart;
    h.page = calloc(1, 4096);
    for (i = 0; i < n; i++) {
        char name[16], text[32];
        DWORD len = 0, len2 = 0, at;
        BYTE *d, *d2;
        note(i, name, text);
        d = hfs_get(f, name, &len);
        d2 = hfs_get(&g, name, &len2);
        at = hlp_file(&h, name);
        if (!kept[i]) {
            if (d || d2 || at) {
                printf("hfstest: %s still there\n", name);
                bad = 1;
            }
            continue;
        }
        if (!d || len != strlen(text) || memcmp(d, text, len) ||
            !d2 || len2 != len || memcmp(d2, text, len) ||
            at != (DWORD)(d - f->buf) - 9) {
            printf("hfstest: %s lost\n", name);
            bad = 1;
        }
    }
    free(h.page);
    hfs_free(&g);
    mem = NULL;
    return bad;
}

static int many(int n)
{
    HFS *f = calloc(1, sizeof *f);
    char *kept = calloc(n + 1, 1);
    BYTE link0[2] = { 0, 0 };
    char name[16], text[32];
    int i, bad;
    hfs_new(f, 128);
    hfs_put(f, "@LINK", link0, 2);
    hfs_put(f, "@VERSION", version, 6);
    for (i = 0; i < n; i++) {
        note(i, name, text);
        if (!hfs_put(f, name, (const BYTE *)text, strlen(text))) {
            printf("hfstest: cannot put %s\n", name);
            return 1;
        }
        kept[i] = 1;
    }
    bad = check(f, n, kept);
    /* every third deleted, then every fifth written again */
    for (i = 0; i < n; i += 3) {
        note(i, name, text);
        hfs_del(f, name);
        kept[i] = 0;
    }
    bad |= check(f, n, kept);
    for (i = 0; i < n; i += 5) {
        note(i, name, text);
        hfs_put(f, name, (const BYTE *)text, strlen(text));
        kept[i] = 1;
    }
    bad |= check(f, n, kept);
    printf("hfstest many %d: %s (%lu bytes, a directory of %u levels)\n", n, bad ? "FAIL" : "ok",
           (unsigned long)f->size, f->buf[f->dirstart + 9 + 32]);
    hfs_free(f);
    free(f);
    free(kept);
    return bad;
}

int main(int argc, char **argv)
{
    HFS *f = calloc(1, sizeof *f);
    FILE *o;
    if (argc == 3 && !strcmp(argv[1], "many"))
        return many(atoi(argv[2]));
    if (argc != 3)
        return 2;
    if (!strncmp(argv[1], "ann", 3)) {
        BYTE link0[2] = { 0, 0 };
        hfs_new(f, 128);
        hfs_put(f, "@LINK", link0, 2);
        hfs_put(f, "@VERSION", version, 6);
        if (argv[1][3] == '1') {
            BYTE link1[14] = { 1, 0, 0x4E, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
            hfs_put(f, "78!0", (const BYTE *)"A note.", 7);
            hfs_put(f, "@LINK", link1, 14);
        }
    } else {
        hfs_new(f, 1024);
        bookmarks(f, 1);
        if (argv[1][3] == '2')
            bookmarks(f, 2);
    }
    o = fopen(argv[2], "wb");
    if (!o)
        return 1;
    fwrite(f->buf, 1, f->size, o);
    fclose(o);
    return 0;
}
