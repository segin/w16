/*
 * w32ns.c - W32NS.EXE, a Win32 probe of Win32s's sorting (KERNEL32's
 * LCMapStringA LCMAP_SORTKEY, CompareStringA; ARCHITECTURE.md 12.23a): in
 * 0409h every character's sort key, word sort and string sort; in each
 * other locale of Win32s's 45 the characters whose keys differ from
 * 0409h's; and in every locale the letter pairs (and a few triples) whose
 * key is not their letters' keys run together: the locale's contractions.
 * C:\W32NS.LOG: "ch LCID CC w:KEY s:KEY", "ct LCID TEXT w:KEY s:KEY".
 */
#include <windows.h>

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

int memcmp(const void *a, const void *b, unsigned n)
{
    const unsigned char *p = a, *q = b;
    for (; n; n--, p++, q++)
        if (*p != *q)
            return *p - *q;
    return 0;
}

static HANDLE out;
static char ob[16384];
static int on;

static void flush(void)
{
    DWORD n;
    WriteFile(out, ob, on, &n, NULL);
    on = 0;
}

static void put(const char *s)
{
    int n = lstrlenA(s);
    if (on + n > (int)sizeof ob)
        flush();
    CopyMemory(ob + on, s, n);
    on += n;
}

typedef struct {
    unsigned char k[64];
    int n;
} KEY;

static void key(DWORD lcid, const char *s, int len, DWORD f, KEY *k)
{
    k->n = LCMapStringA(lcid, LCMAP_SORTKEY | f, s, len, (char *)k->k, sizeof k->k);
    if (k->n < 0)
        k->n = 0;
}

static int same(const KEY *a, const KEY *b)
{
    int i;
    if (a->n != b->n)
        return 0;
    for (i = 0; i < a->n; i++)
        if (a->k[i] != b->k[i])
            return 0;
    return 1;
}

static int hex(char *o, const KEY *k)
{
    int i, n = 0;
    for (i = 0; i < k->n; i++)
        n += wsprintfA(o + n, "%02X", k->k[i]);
    return n;
}

/* the main weights only (up to the first 01) */
static int main_len(const KEY *k)
{
    int i;
    for (i = 0; i < k->n && k->k[i] != 1; i++)
        ;
    return i;
}

static void line(const char *what, DWORD lcid, const char *txt, const KEY *w, const KEY *s)
{
    char b[400];
    int o = wsprintfA(b, "%s %04lX %s w:", what, lcid, txt);
    o += hex(b + o, w);
    o += wsprintfA(b + o, " s:");
    o += hex(b + o, s);
    lstrcpyA(b + o, "\r\n");
    put(b);
}

static KEY base_w[256], base_s[256];

void w32nsmain(void)
{
    DWORD lcid;
    static DWORD valid[64];
    int nv = 0, i, c;
    static const char *const extra[] = { "dzs", "Dzs", "DZS", "ccs", "ddz", "ggy", "lly", "nny", "ssz", "tty",
                                         "zzs", "dz", "Dz", "DZ", "lj", "Lj", "LJ", "nj", "Nj", "NJ", "aa", "Aa",
                                         "AA", "ch", "Ch", "CH", "cH", "ll", "Ll", "LL", "rr", 0 };
    out = CreateFileA("C:\\W32NS.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    for (lcid = 0x400; lcid < 0x3000 && nv < 64; lcid++)
        if (IsValidLocale(lcid, LCID_SUPPORTED))
            valid[nv++] = lcid;
    for (c = 1; c < 256; c++) {
        char s[2], t[4];
        s[0] = (char)c;
        s[1] = 0;
        key(0x409, s, 1, 0, &base_w[c]);
        key(0x409, s, 1, SORT_STRINGSORT, &base_s[c]);
        wsprintfA(t, "%02X", c);
        line("ch", 0x409, t, &base_w[c], &base_s[c]);
    }
    flush();
    for (i = 0; i < nv; i++) {
        int a, b;
        lcid = valid[i];
        if (lcid != 0x409)
            for (c = 1; c < 256; c++) {
                char s[2], t[4];
                KEY w, k;
                s[0] = (char)c;
                s[1] = 0;
                key(lcid, s, 1, 0, &w);
                key(lcid, s, 1, SORT_STRINGSORT, &k);
                if (!same(&w, &base_w[c]) || !same(&k, &base_s[c])) {
                    wsprintfA(t, "%02X", c);
                    line("ch", lcid, t, &w, &k);
                }
            }
        /* contractions: a pair whose main weights are not its letters' */
        for (a = 'a'; a <= 'z'; a++)
            for (b = 'a'; b <= 'z'; b++) {
                char s[3];
                KEY p, x, y, k;
                s[0] = (char)a;
                s[1] = (char)b;
                s[2] = 0;
                key(lcid, s, 2, 0, &p);
                key(lcid, s, 1, 0, &x);
                key(lcid, s + 1, 1, 0, &y);
                if (main_len(&p) != main_len(&x) + main_len(&y) ||
                    memcmp(p.k, x.k, main_len(&x)) || memcmp(p.k + main_len(&x), y.k, main_len(&y))) {
                    key(lcid, s, 2, SORT_STRINGSORT, &k);
                    line("ct", lcid, s, &p, &k);
                }
            }
        for (a = 0; extra[a]; a++) {
            KEY p, k;
            key(lcid, extra[a], -1, 0, &p);
            key(lcid, extra[a], -1, SORT_STRINGSORT, &k);
            line("cx", lcid, extra[a], &p, &k);
        }
        flush();
    }
    {
        /* Japanese strings of several characters: half-width katakana, the
           voiced marks, the long vowel, with Latin letters */
        static const char *const js[] = { "\xB1\xB2", "\xB1\xB1", "\xB6\xDE", "\xB6\xDF", "\xB1\xB0", "a\xB1",
                                          "\xB1a", "\xB1\xB2\xB3", "\xCA\xDF\xB0\xC4", "\xB1-\xB2", 0 };
        int k;
        for (k = 0; js[k]; k++) {
            KEY w, t;
            char x[40];
            int i, o = 0;
            key(0x411, js[k], -1, 0, &w);
            key(0x411, js[k], -1, SORT_STRINGSORT, &t);
            for (i = 0; js[k][i]; i++)
                o += wsprintfA(x + o, "%02X", (unsigned char)js[k][i]);
            line("cy", 0x411, x, &w, &t);
        }
    }
    put("W32NS end\r\n");
    flush();
    CloseHandle(out);
    ExitProcess(0);
}

