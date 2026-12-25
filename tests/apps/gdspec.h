/**
 * @file gdspec.h
 * @brief What the probes GD18, GD19 and GD20 share (included once):
 *        observations named by their own expression and numbered within a
 *        section, GDI functions by ordinal, and a memory bitmap to draw on,
 *        hashed and printed row by row.
 *
 * O(expr) and L(expr) log a WORD's and a DWORD's value as "OBS SECTION.NN
 * expr=VVVV"; the number keeps equal expressions apart. A log is compared
 * with Windows 3.1's (tests/gdi/gd18ref.txt and so on) by tools/gdspec.py:
 * a table in the program, as tklog.h's, would not fit its data segment.
 */
extern WORD __cdecl init_regs[7];       /* ax bx cx dx si di es */
extern void __cdecl log_write(const char FAR *buf, WORD len);
extern WORD FAR PASCAL WaitEvent(HTASK);
extern BOOL FAR PASCAL InitApp(HINSTANCE);

static const char *sec_name = "";
static WORD sec_no;
static HINSTANCE hinst;
static HDC hscr;

#define O(e) o_word(#e, (WORD)(e))
#define L(e) o_dword(#e, (DWORD)(e))
#define ORD(n) GetProcAddress(GetModuleHandle("GDI"), MAKEINTRESOURCE(n))

/** @brief Writes a string to the log. */
static void out(const char FAR *s)
{
    WORD n = 0;
    while (s[n])
        n++;
    log_write(s, n);
}

/** @brief Writes a WORD in hex. */
static void outhex(WORD v)
{
    char b[5];
    int i;
    for (i = 3; i >= 0; i--, v >>= 4)
        b[i] = "0123456789ABCDEF"[v & 15];
    b[4] = 0;
    out(b);
}

/** @brief Logs one observation. */
static void obs(const char *name, WORD v)
{
    out("OBS ");
    out(name);
    out("=");
    outhex(v);
    out("\r\n");
}

/**
 * @brief Starts a section of observations.
 * @param name its name, the prefix of its observations'
 */
static void sec(const char *name)
{
    out("SEC ");
    out(name);
    out("\r\n");
    sec_name = name;
    sec_no = 0;
}

/**
 * @brief Builds "SECTION.NN expr" with a suffix.
 * @param to  at least 120 characters
 * @param e   the expression
 * @param suf the suffix, or ""
 */
static void o_name(char *to, const char *e, const char *suf)
{
    int i = 0;
    const char *s = sec_name;
    while (*s)
        to[i++] = *s++;
    to[i++] = '.';
    to[i++] = (char)('0' + sec_no / 100);
    to[i++] = (char)('0' + sec_no / 10 % 10);
    to[i++] = (char)('0' + sec_no % 10);
    to[i++] = ' ';
    for (; *e && i < 100; e++)
        to[i++] = *e == '"' ? '\'' : *e == '\\' ? '/' : *e == '@' || *e == '=' ? '#' : *e;
    while (*suf)
        to[i++] = *suf++;
    to[i] = 0;
}

/** @brief Logs a WORD under the expression e. */
static void o_word(const char *e, WORD v)
{
    char n[120];
    sec_no++;
    o_name(n, e, "");
    obs(n, v);
}

/** @brief Logs a DWORD's two halves. */
static void o_dword(const char *e, DWORD v)
{
    char n[120];
    sec_no++;
    o_name(n, e, " lo");
    obs(n, LOWORD(v));
    o_name(n, e, " hi");
    obs(n, HIWORD(v));
}

/** @brief Logs a rectangle's four values. */
static void o_rect(const char *e, const RECT FAR *r)
{
    char n[120];
    sec_no++;
    o_name(n, e, " l");
    obs(n, r->left);
    o_name(n, e, " t");
    obs(n, r->top);
    o_name(n, e, " r");
    obs(n, r->right);
    o_name(n, e, " b");
    obs(n, r->bottom);
}

/** @brief Fills n bytes with v. */
static void fill(void FAR *p, BYTE v, WORD n)
{
    while (n--)
        ((BYTE FAR *)p)[n] = v;
}

/** @brief A hash of n bytes. */
static WORD hash(const void FAR *p, WORD n)
{
    WORD h = 0, i;
    for (i = 0; i < n; i++)
        h = h * 31 + ((const BYTE FAR *)p)[i];
    return h;
}

/** @brief A string's hash. */
static WORD shash(const char FAR *s)
{
    return hash(s, lstrlen(s));
}

#ifndef GDSPEC_NOPICS
/* ---- a monochrome memory bitmap, at most 128 x 128 ---- */

static HDC mdc;
static HBITMAP mbm, mold;
static int mw, mh;
static BYTE mbits[16 * 128];

/** @brief Makes the bitmap (white) and its DC, mdc. */
static void mono(int w, int h)
{
    mw = w;
    mh = h;
    mdc = CreateCompatibleDC(NULL);
    mbm = CreateBitmap(w, h, 1, 1, NULL);
    mold = SelectObject(mdc, mbm);
    PatBlt(mdc, 0, 0, w, h, WHITENESS);
}

/** @brief Deletes them. */
static void mono_free(void)
{
    SelectObject(mdc, mold);
    DeleteDC(mdc);
    DeleteObject(mbm);
}

/** @brief Makes it white, whatever the DC's mapping. */
static void white(void)
{
    fill(mbits, 0xFF, sizeof mbits);
    SetBitmapBits(mbm, (DWORD)((mw + 15) / 16) * 2 * mh, mbits);
}

/**
 * @brief Prints a row of pixels ("ROW y ###..", not compared: for a
 *        reader), unless it is empty.
 */
static void row(int y, char *line, int n, int any)
{
    line[n] = 0;
    if (any) {
        out("ROW ");
        outhex(y);
        out(" ");
        out(line);
        out("\r\n");
    }
}

/** @brief Logs the bitmap's hash alone. */
static void pichash(const char *e)
{
    WORD wb = (mw + 15) / 16 * 2;
    fill(mbits, 0, sizeof mbits);
    GetBitmapBits(mbm, (LONG)wb * mh, mbits);
    o_word(e, hash(mbits, wb * mh));
}

/** @brief Logs the bitmap: its hash, and its rows as text. */
static void pic(const char *e)
{
    WORD wb = (mw + 15) / 16 * 2;
    int x, y;
    char line[132];
    fill(mbits, 0, sizeof mbits);
    GetBitmapBits(mbm, (LONG)wb * mh, mbits);
    for (y = 0; y < mh; y++) {
        int any = 0;
        for (x = 0; x < mw; x++) {
            int b = !(mbits[y * wb + x / 8] & (0x80 >> (x & 7)));
            line[x] = b ? '#' : '.';
            any |= b;
        }
        row(y, line, mw, any);
    }
    o_word(e, hash(mbits, wb * mh));
}

#ifdef GDSPEC_REGIONS
/**
 * @brief Logs a region: its box and complexity, and the hash of its pixels
 *        by PtInRegion within [0, n) x [0, n), printed as rows.
 */
static void rgnpic(const char *e, HRGN r, int n)
{
    RECT rc;
    WORD h = 0;
    int x, y;
    char line[132];
    SetRect(&rc, 0x5555, 0x5555, 0x5555, 0x5555);
    o_word(e, GetRgnBox(r, &rc));
    o_rect(e, &rc);
    for (y = 0; y < n; y++) {
        int any = 0;
        for (x = 0; x < n; x++) {
            int b = PtInRegion(r, x, y) != 0;
            line[x] = b ? '#' : '.';
            any |= b;
            h = h * 31 + b;
        }
        row(y, line, n, any);
    }
    o_word(e, h);
}

#endif
#endif

/** One part of a probe: its name and what runs it. */
typedef struct {
    const char *name;
    void (*run)(void);
} PART;

/**
 * @brief Runs a probe's parts, in order; with a file C:\\GDPART.TXT, only
 *        those it names (separated by blanks), so that a part Windows does
 *        not survive can be run alone.
 * @param p the parts, up to one with no name
 */
static void parts(const PART *p)
{
    static char only[256];
    OFSTRUCT of;
    HFILE f = OpenFile("C:\\GDPART.TXT", &of, OF_READ);
    if (f != HFILE_ERROR) {
        int n = _lread(f, only, sizeof only - 1);
        only[n > 0 ? n : 0] = 0;
        _lclose(f);
    }
    for (; p->name; p++) {
        if (only[0]) {
            const char *a = only;
            int n = lstrlen(p->name), found = 0;
            while (*a && !found) {
                int i;
                while (*a && *a <= ' ')
                    a++;
                for (i = 0; a[i] > ' '; i++)
                    ;
                if (i == n) {
                    int k;
                    for (k = 0; k < n && a[k] == p->name[k]; k++)
                        ;
                    found = k == n;
                }
                a += i;
            }
            if (!found)
                continue;
        }
        p->run();
    }
}
