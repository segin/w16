/*
 * intl.c - the International applet: WIN.INI [intl], the language and
 * keyboard layout (SYSTEM.INI), and its four format dialogs.
 *
 * Observed on Windows 3.1 (black box: SNAP window dumps, screenshots and
 * the INI files written, tests/scripts/cpl/in*.txt; ARCHITECTURE.md 14.3):
 * - The lists come from text files in the System directory, line by line:
 *   Country from CONTROL.INF [country] ("Name", "f1!f2!...!f21"), Language
 *   from SETUP.INF [language] (code = disk:file, "Name", id) and Keyboard
 *   Layout from SETUP.INF [keyboard.tables] (key = disk:file, "Name"). The
 *   dialog keeps each section's lines in a hidden list box (IDs E1h-E3h)
 *   beside its combo box, in the files' order. w16 has neither file of its
 *   own: without them the lists are built in, with the values 3.1 shows.
 * - A country's fields, in order: iCountry, iDate, iCurrency, iDigits,
 *   iTime, iLzero, iMeasure, iCurrDigits, iNegCurr, iTLZero, s1159, s2359,
 *   sCurrency, sThousand, sDecimal, sDate, sTime, sList, sShortDate,
 *   sLongDate and a language code that is not used (choosing Austria keeps
 *   the language). Choosing a country sets every format, the measurement
 *   and the list separator; OK writes them all.
 * - A value with a space at either end is written in double quotes
 *   (sThousand=" "), as GetProfileString then gives it back whole.
 * - Choosing a language or a keyboard layout that names a file: on OK, the
 *   Install Driver dialog asks for "Disk #n or a disk with the updated
 *   FILE file in:" (A:\ first); OK copies the file into the System
 *   directory (expanded: a compressed .DL_ in the folder named is found),
 *   asking again while it is not there, and Cancel leaves the dialog open
 *   with nothing written but CONTROL.INI [installed] 3.1=yes (written as
 *   the prompt comes). Then [installed] FILE=yes; for a language SYSTEM.INI [boot] language.dll=file,
 *   [boot.description] language.dll=Name and WIN.INI sLanguage=code; for a
 *   keyboard SYSTEM.INI [keyboard] keyboard.dll=file. No restart prompt.
 * - Samples: the short and long date of today, the time (ticking), the
 *   currency as 1.22 and its negative, the number 1,234.22. The Date Format
 *   dialog's long date sample is Sunday, March 5 of this year.
 * - "Windows" in user-facing text reads "w16" (the disk prompt).
 * UNVERIFIED: the dropped lists' heights; what 3.1 does with a file
 * already installed (w16: no prompt when [installed] names it and the
 * System directory has it); the edits' length limits; the checks of the
 * digit counts (w16 keeps 0-9); whether OK broadcasts WM_WININICHANGE
 * (w16: "intl"); how 3.1 rebuilds a long date format a user changed with
 * other separators than ", " (w16: each separator box's text and a space).
 */
#include "maincpl.h"
#include <commdlg.h>
#include "cplutil.h"
#include <lzexpand.h>

typedef struct {
    int iCountry, iDate, iCurrency, iDigits, iTime, iLzero, iMeasure,
        iCurrDigits, iNegCurr, iTLZero;
    char s1159[24], s2359[24], sCurrency[24], sThousand[8], sDecimal[8],
         sDate[8], sTime[8], sList[8], sShortDate[64], sLongDate[96];
    char sCountry[64];
} INTL;

static INTL cur;                /* the dialog's values */
static HWND intl_dlg;
static char s_intl[] = "intl";
static char s_sysini[] = "SYSTEM.INI";
static char s_ctlini[] = "CONTROL.INI";

static const char *const wday_names[7] = {
    "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"
};
static const char *const month_names[12] = {
    "January", "February", "March", "April", "May", "June", "July",
    "August", "September", "October", "November", "December"
};

/* ---- the built-in lists (3.1's values, as its dialog showed them) ---- */

static const char *const def_country[] = {
    "\"Australia\", \"61!1!0!2!0!0!0!2!0!0!AM!PM!$!,!.!/!:!,!d/MM/yy!dddd, d MMMM yyyy!ENG\"",
    "\"Austria\", \"43!2!2!2!1!1!0!2!9!1!!!S!.!,!-!:!;!yyyy-MM-dddd!dddd, dd. MMMM yyyy!DEU\"",
    "\"Belgium (Dutch)\", \"32!1!3!2!1!1!0!2!8!0!!!BF!.!,!/!:!;!d/MM/yy!dddd d MMMM yyyy!NLD\"",
    "\"Belgium (French)\", \"32!1!3!2!1!0!0!2!8!0!!!FB!.!,!/!:!;!d/MM/yy!dddd d MMMM yyyy!FRA\"",
    "\"Brazil\", \"55!1!2!2!1!1!0!2!0!0!!!Cr$!.!,!/!:!;!d/MM/yy!dddd, d' de 'MMMM' de 'yyyy!PTG\"",
    "\"Canada (English)\", \"2!1!0!2!1!1!0!2!1!1!!!$!,!.!/!:!,!dd/MM/yy!MMMM d, yyyy!ENG\"",
    "\"Canada (French)\", \"2!2!3!2!1!1!0!2!8!1!!!$! !,!/!:!;!yy-MM-dd!d MMMM, yyyy!FRC\"",
    "\"Denmark\", \"45!1!2!2!1!1!0!2!2!1!!!kr!.!,!-!.!;!dd-MM-yy!d. MMMM yyyy!DAN\"",
    "\"Finland\", \"358!1!3!2!1!1!0!2!8!0!!!mk! !,!.!.!;!d.M.yyyy!d. MMMMta yyyy!FIN\"",
    "\"France\", \"33!1!3!2!1!1!0!2!8!1!!!F! !,!/!:!;!dd/MM/yyyy!dddd d MMMM yyyy!FRA\"",
    "\"Germany\", \"49!1!3!2!1!1!0!2!8!1!!!DM!.!,!.!:!;!dd.MM.yyyy!dddd, d. MMMM yyyy!DEU\"",
    "\"Iceland\", \"354!2!3!2!1!0!0!2!8!0!!!kr!.!,!.!:!;!dd.MM.yyyy!d. MMMM, yyyy!ISL\"",
    "\"Ireland\", \"353!1!0!2!1!1!0!2!1!1!!!\xA3!,!.!/!:!,!dd/MM/yy!dd MMMM yyyy!ENG\"",
    "\"Italy\", \"39!1!2!2!1!1!0!0!9!0!!!L.!.!,!/!.!;!dd/MM/yy!dddd dd MMMM yyyy!ITA\"",
    "\"Mexico\", \"52!1!0!2!0!0!0!2!0!0!AM!PM!$!,!.!/!:!,!d/MM/yy!dddd d' de 'MMMM' de 'yyyy!ESP\"",
    "\"Netherlands\", \"31!1!2!2!1!1!0!2!10!0!!!F!.!,!-!:!;!d-MM-yy!dddd d MMMM yyyy!NLD\"",
    "\"New Zealand\", \"64!1!0!2!0!1!0!2!0!1!AM!PM!$!,!.!/!:!,!d/MM/yy!dddd, d MMMM yyyy!ENG\"",
    "\"Norway\", \"47!1!2!2!1!1!0!2!2!1!!!kr!.!,!.!:!;!dd.MM.yy!dd. MMMM yyyy!NOR\"",
    "\"Portugal\", \"351!1!3!2!1!1!0!2!8!0!!!Esc.!.!,!-!:!;!dd-MM-yyyy!dddd, d' de 'MMMM' de 'yyyy!PTG\"",
    "\"South Korea\", \"82!2!0!2!1!0!0!2!1!0!!!W!,!.!.!:!,!yyyy.MM.d!yyyy.MM.dd!KOR\"",
    "\"Spain\", \"34!1!3!2!1!0!0!0!8!0!!!Pts!.!,!/!:!;!d/MM/yy!dddd d' de 'MMMM' de 'yyyy!ESP\"",
    "\"Sweden\", \"46!2!3!2!1!1!0!2!8!1!!!kr! !,!-!.!;!yyyy-MM-dd!' den 'd MMMM yyyy!SVE\"",
    "\"Switzerland (French)\", \"41!1!2!2!1!1!0!2!2!1!!!Fr.!'!.!.!,!;!d.MM.yy!dddd, dd. MMMM yyyy!FRA\"",
    "\"Switzerland (German)\", \"41!1!2!2!1!1!0!2!2!1!!!Fr.!'!.!.!,!;!d.MM.yy!dddd, dd. MMMM yyyy!DEU\"",
    "\"Switzerland (Italian)\", \"41!1!2!2!1!1!0!2!2!1!!!Fr.!'!.!.!,!;!d.MM.yy!dddd, dd. MMMM yyyy!ITA\"",
    "\"Taiwan\", \"886!2!0!2!1!0!1!2!1!0!!!$!,!.!/!:!,!yy/MM/dd!dd' of 'MMMM,yyyy!ENG\"",
    "\"United Kingdom\", \"44!1!0!2!1!1!0!2!1!1!!!\xA3!,!.!/!:!,!dd/MM/yy!dd MMMM yyyy!ENG\"",
    "\"United States\", \"1!0!0!2!0!1!1!2!0!0!AM!PM!$!,!.!/!:!,!M/d/yy!dddd, MMMM dd, yyyy!ENU\"",
    "\"Other Country\", \"1!0!0!2!1!0!1!2!0!0!!!$!,!.!/!:!,!M/d/yy!dddd, MMMM dd, yyyy!ENU\"",
    NULL
};
static const char *const def_language[] = {
    "dan = 2:langsca.dll, \"Danish\", 1030",
    "nld = 2:langdut.dll, \"Dutch\", 1043",
    "enu = , \"English (American)\", 1033",
    "eng = 2:langeng.dll, \"English (International)\", 2057",
    "fin = 2:langsca.dll, \"Finnish\", 1035",
    "fra = 2:langfrn.dll, \"French\", 1036",
    "frc = 2:langeng.dll, \"French Canadian\", 3084",
    "deu = 2:langger.dll, \"German\", 1031",
    "isl = 2:langsca.dll, \"Icelandic\", 1039",
    "ita = 2:langeng.dll, \"Italian\", 1040",
    "nor = 2:langsca.dll, \"Norwegian\", 1044",
    "ptg = 2:langeng.dll, \"Portuguese\", 2070",
    "esp = 2:langspa.dll, \"Spanish\", 1034",
    "esn = 2:langeng.dll, \"Spanish (Modern)\", 3082",
    "sve = 2:langsca.dll, \"Swedish\", 1053",
    NULL
};
static const char *const def_keyboard[] = {
    "beldll = 2:kbdbe.dll, \"Belgian\"",
    "bridll = 2:kbduk.dll, \"British\"",
    "cafdll = 2:kbdfc.dll, \"Canadian Multilingual\"",
    "dandll = 2:kbdda.dll, \"Danish\"",
    "dutdll = 2:kbdne.dll, \"Dutch\"",
    "findll = 2:kbdfi.dll, \"Finnish\"",
    "fredll = 2:kbdfr.dll, \"French\"",
    "candll = 2:kbdca.dll, \"French Canadian\"",
    "gerdll = 2:kbdgr.dll, \"German\"",
    "icedll = 2:kbdic.dll, \"Icelandic\"",
    "itadll = 2:kbdit.dll, \"Italian\"",
    "latdll = 2:kbdla.dll, \"Latin American\"",
    "nordll = 2:kbdno.dll, \"Norwegian\"",
    "pordll = 2:kbdpo.dll, \"Portuguese\"",
    "spadll = 2:kbdsp.dll, \"Spanish\"",
    "swedll = 2:kbdsw.dll, \"Swedish\"",
    "swfdll = 2:kbdsf.dll, \"Swiss French\"",
    "swgdll = 2:kbdsg.dll, \"Swiss German\"",
    "nodll = , \"US\"",
    "usddll = 2:kbddv.dll, \"US-Dvorak\"",
    "usxdll = 2:kbdusx.dll, \"US-International\"",
    NULL
};

/* ---- small string helpers (no C runtime) ---- */

static int ci_eq(const char FAR *a, const char FAR *b)
{
    return lstrcmpi(a, b) == 0;
}

static void copyn(char *d, const char FAR *s, int n, int size)
{
    int i;
    if (n > size - 1)
        n = size - 1;
    for (i = 0; i < n && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
}

static void trim(char *s)
{
    int n = lstrlen(s), i = 0;
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = 0;
    while (s[i] == ' ' || s[i] == '\t')
        i++;
    if (i)
        lstrcpy(s, s + i);
}

static int to_int(const char *s)
{
    int v = 0, neg = 0;
    while (*s == ' ')
        s++;
    if (*s == '-') {
        neg = 1;
        s++;
    }
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}

/* the text of a list box item in a global block (NULL: none) */
static char FAR *lb_text(HWND lb, int i, HGLOBAL *hp)
{
    LONG n = SendMessage(lb, LB_GETTEXTLEN, i, 0);
    HGLOBAL h;
    char FAR *p;
    if (n < 0)
        return NULL;
    h = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, (DWORD)n + 1);
    if (!h)
        return NULL;
    p = GlobalLock(h);
    SendMessage(lb, LB_GETTEXT, i, (LPARAM)p);
    *hp = h;
    return p;
}

static void lb_free(HGLOBAL h)
{
    GlobalUnlock(h);
    GlobalFree(h);
}

/* ---- the INF files ---- */

/* each line of [section] of the System directory's file, added to the
   list box (comments and empty lines left out); FALSE when the file or
   the section is not there */
static BOOL inf_lines(const char *file, const char *section, HWND lb)
{
    char path[160], buf[512], line[256];
    OFSTRUCT of;
    HFILE f;
    UINT got, k;
    long n = 0;
    int in = 0, l = 0, slen = lstrlen(section);
    cpl_sysdir(path, sizeof path);
    lstrcat(path, file);
    f = OpenFile(path, &of, OF_READ);
    if (f == HFILE_ERROR)
        return FALSE;
    /* line by line, a buffer at a time (a line longer than ours is cut) */
    do {
        got = _lread(f, buf, sizeof buf);
        if (got == (UINT)-1)
            got = 0;
        for (k = 0; k <= got; k++) {
            char c = k < got ? buf[k] : '\n';
            if (k == got && got)
                break;          /* the end of a buffer: more to come */
            if (c != '\n' && c != '\r') {
                if (l < (int)sizeof line - 1)
                    line[l++] = c;
                continue;
            }
            line[l] = 0;
            l = 0;
            if (line[0] == '[') {
                int m;
                in = 0;
                for (m = 0; m < slen && line[m + 1]; m++)
                    if ((line[m + 1] | 0x20) != (section[m] | 0x20))
                        break;
                if (m == slen && line[m + 1] == ']')
                    in = 1;
                continue;
            }
            if (in && line[0] && line[0] != ';') {
                char *t = line;
                while (*t == ' ' || *t == '\t')
                    t++;
                if (*t) {
                    SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)(LPSTR)line);
                    n++;
                }
            }
        }
    } while (got);
    _lclose(f);
    return n > 0;
}

static void fill_lb(HWND lb, const char *file, const char *section, const char *const *def)
{
    SendMessage(lb, LB_RESETCONTENT, 0, 0);
    if (!inf_lines(file, section, lb)) {
        SendMessage(lb, LB_RESETCONTENT, 0, 0);
        while (*def)
            SendMessage(lb, LB_ADDSTRING, 0, (LPARAM)(LPSTR)*def++);
    }
}

/* a [language] or [keyboard.tables] line: key = disk:file, "Name"[, id];
   the file as written (with the blanks before the comma: 3.1's prompt
   keeps them) */
typedef struct {
    char key[16], file[24], rawfile[24], name[64];
    int disk;
} INFENT;

static void parse_ent(const char FAR *l, INFENT *e)
{
    const char FAR *p = l, FAR *q;
    int n;
    e->key[0] = e->file[0] = e->rawfile[0] = e->name[0] = 0;
    e->disk = 0;
    while (*p == ' ' || *p == '\t')
        p++;
    for (q = p; *q && *q != '=' && *q != ' ' && *q != '\t'; q++)
        ;
    copyn(e->key, p, (int)(q - p), sizeof e->key);
    while (*q && *q != '=')
        q++;
    if (!*q)
        return;
    q++;
    while (*q == ' ' || *q == '\t')
        q++;
    if (*q >= '0' && *q <= '9') {
        while (*q >= '0' && *q <= '9')
            e->disk = e->disk * 10 + (*q++ - '0');
        if (*q == ':')
            q++;
    }
    for (p = q; *q && *q != ','; q++)
        ;
    copyn(e->rawfile, p, (int)(q - p), sizeof e->rawfile);
    lstrcpy(e->file, e->rawfile);
    trim(e->file);
    while (*q && *q != '"')
        q++;
    if (*q == '"') {
        p = ++q;
        while (*q && *q != '"')
            q++;
        n = (int)(q - p);
        copyn(e->name, p, n, sizeof e->name);
    }
}

/* a [country] line: "Name", "f1!f2!...": the name, and field k (0-based)
   into out */
static void country_name(const char FAR *l, char *out, int size)
{
    const char FAR *p = l, FAR *q;
    out[0] = 0;
    while (*p && *p != '"')
        p++;
    if (!*p)
        return;
    q = ++p;
    while (*q && *q != '"')
        q++;
    copyn(out, p, (int)(q - p), size);
}

static void country_field(const char FAR *l, int k, char *out, int size)
{
    const char FAR *p = l;
    int quotes = 0;
    out[0] = 0;
    /* the second quoted string */
    while (*p && quotes < 3) {
        if (*p == '"')
            quotes++;
        p++;
    }
    if (quotes < 3)
        return;
    while (k > 0 && *p && *p != '"') {
        if (*p == '!')
            k--;
        p++;
    }
    if (k)
        return;
    {
        const char FAR *q = p;
        while (*q && *q != '!' && *q != '"')
            q++;
        copyn(out, p, (int)(q - p), size);
    }
}

static void load_country(const char FAR *l, INTL *t)
{
    char f[96];
    int *ints[10];
    char *strs[10];
    int sizes[10];
    int k;
    ints[0] = &t->iCountry; ints[1] = &t->iDate; ints[2] = &t->iCurrency;
    ints[3] = &t->iDigits; ints[4] = &t->iTime; ints[5] = &t->iLzero;
    ints[6] = &t->iMeasure; ints[7] = &t->iCurrDigits; ints[8] = &t->iNegCurr;
    ints[9] = &t->iTLZero;
    strs[0] = t->s1159; sizes[0] = sizeof t->s1159;
    strs[1] = t->s2359; sizes[1] = sizeof t->s2359;
    strs[2] = t->sCurrency; sizes[2] = sizeof t->sCurrency;
    strs[3] = t->sThousand; sizes[3] = sizeof t->sThousand;
    strs[4] = t->sDecimal; sizes[4] = sizeof t->sDecimal;
    strs[5] = t->sDate; sizes[5] = sizeof t->sDate;
    strs[6] = t->sTime; sizes[6] = sizeof t->sTime;
    strs[7] = t->sList; sizes[7] = sizeof t->sList;
    strs[8] = t->sShortDate; sizes[8] = sizeof t->sShortDate;
    strs[9] = t->sLongDate; sizes[9] = sizeof t->sLongDate;
    for (k = 0; k < 10; k++) {
        country_field(l, k, f, sizeof f);
        *ints[k] = to_int(f);
    }
    for (k = 0; k < 10; k++) {
        country_field(l, 10 + k, f, sizeof f);
        copyn(strs[k], f, lstrlen(f), sizes[k]);
    }
    country_name(l, t->sCountry, sizeof t->sCountry);
}

/* ---- WIN.INI ---- */

static void read_intl(INTL *t)
{
#define GI(k, d) t->k = GetProfileInt(s_intl, #k, d)
#define GS(k, d) GetProfileString(s_intl, #k, d, t->k, sizeof t->k)
    GI(iCountry, 1); GI(iDate, 0); GI(iCurrency, 0); GI(iDigits, 2);
    GI(iTime, 0); GI(iLzero, 0); GI(iMeasure, 1); GI(iCurrDigits, 2);
    GI(iNegCurr, 0); GI(iTLZero, 0);
    GS(s1159, "AM"); GS(s2359, "PM"); GS(sCurrency, "$"); GS(sThousand, ",");
    GS(sDecimal, "."); GS(sDate, "/"); GS(sTime, ":"); GS(sList, ",");
    GS(sShortDate, "M/d/yy"); GS(sLongDate, "dddd, MMMM dd, yyyy");
    GS(sCountry, "United States");
#undef GI
#undef GS
}

/* a value with a blank at either end goes in double quotes (observed:
   sThousand=" ") */
static void put_s(const char *key, const char *v)
{
    int n = lstrlen(v);
    if (n && (v[0] == ' ' || v[n - 1] == ' ')) {
        char q[128];
        wsprintf(q, "\"%s\"", (LPSTR)v);
        WriteProfileString(s_intl, key, q);
    } else
        WriteProfileString(s_intl, key, v);
}

static void put_i(const char *key, int v)
{
    char b[8];
    wsprintf(b, "%d", v);
    WriteProfileString(s_intl, key, b);
}

/* the order the keys have in 3.1's WIN.INI (UNVERIFIED that the applet
   writes missing keys in this order) */
static void write_intl(const INTL *t)
{
    put_s("sCountry", t->sCountry);
    put_i("iCountry", t->iCountry);
    put_i("iDate", t->iDate);
    put_i("iTime", t->iTime);
    put_i("iTLZero", t->iTLZero);
    put_i("iCurrency", t->iCurrency);
    put_i("iCurrDigits", t->iCurrDigits);
    put_i("iNegCurr", t->iNegCurr);
    put_i("iLzero", t->iLzero);
    put_i("iDigits", t->iDigits);
    put_i("iMeasure", t->iMeasure);
    put_s("s1159", t->s1159);
    put_s("s2359", t->s2359);
    put_s("sCurrency", t->sCurrency);
    put_s("sThousand", t->sThousand);
    put_s("sDecimal", t->sDecimal);
    put_s("sDate", t->sDate);
    put_s("sTime", t->sTime);
    put_s("sList", t->sList);
    put_s("sShortDate", t->sShortDate);
    put_s("sLongDate", t->sLongDate);
}

/* ---- formatting ---- */

static void cat_num(char *o, int v, int lz)
{
    char b[8];
    wsprintf(b, lz ? "%02d" : "%d", v);
    lstrcat(o, b);
}

void intl_fmt_time(char *o, const INTL *t, int h, int m, int s)
{
    int hh = t->iTime ? h : (h % 12 ? h % 12 : 12);
    const char *suf = h < 12 ? t->s1159 : t->s2359;
    o[0] = 0;
    cat_num(o, hh, t->iTLZero);
    lstrcat(o, t->sTime);
    cat_num(o, m, 1);
    lstrcat(o, t->sTime);
    cat_num(o, s, 1);
    if (suf[0]) {
        lstrcat(o, " ");
        lstrcat(o, suf);
    }
}

/* whole and the fraction's digits ("22"), as the dialog's samples have
   them: digits wanted, padded with 0 (UNVERIFIED beyond 2) */
static void fmt_number(char *o, unsigned long whole, const char *frac, int digits,
                       const char *thou, const char *dec, int lz)
{
    char g[24];
    int k = 0, i, n = 0;
    do {
        g[k++] = (char)('0' + whole % 10);
        whole /= 10;
    } while (whole);
    o[0] = 0;
    if (!(k == 1 && g[0] == '0' && !lz && digits)) {
        for (i = k - 1; i >= 0; i--) {
            char b[2];
            b[0] = g[i];
            b[1] = 0;
            lstrcat(o, b);
            if (i && i % 3 == 0)
                lstrcat(o, thou);
        }
    }
    if (digits > 0) {
        lstrcat(o, dec);
        n = lstrlen(o);
        for (i = 0; i < digits; i++)
            o[n++] = *frac ? *frac++ : '0';
        o[n] = 0;
    }
}

static void fmt_curr(char *o, const char *num, const char *sym, int pos)
{
    switch (pos) {
    case 0: wsprintf(o, "%s%s", (LPSTR)sym, (LPSTR)num); break;
    case 1: wsprintf(o, "%s%s", (LPSTR)num, (LPSTR)sym); break;
    case 2: wsprintf(o, "%s %s", (LPSTR)sym, (LPSTR)num); break;
    default: wsprintf(o, "%s %s", (LPSTR)num, (LPSTR)sym); break;
    }
}

/* the eleven negative forms, iNegCurr 0-10 (as the Negative list shows
   them) */
static void fmt_neg(char *o, const char *num, const char *sym, int neg)
{
    LPSTR n = (LPSTR)num, s = (LPSTR)sym;
    switch (neg) {
    case 0: wsprintf(o, "(%s%s)", s, n); break;
    case 1: wsprintf(o, "-%s%s", s, n); break;
    case 2: wsprintf(o, "%s-%s", s, n); break;
    case 3: wsprintf(o, "%s%s-", s, n); break;
    case 4: wsprintf(o, "(%s%s)", n, s); break;
    case 5: wsprintf(o, "-%s%s", n, s); break;
    case 6: wsprintf(o, "%s-%s", n, s); break;
    case 7: wsprintf(o, "%s%s-", n, s); break;
    case 8: wsprintf(o, "-%s %s", n, s); break;
    case 9: wsprintf(o, "-%s %s", s, n); break;
    default: wsprintf(o, "%s %s-", n, s); break;
    }
}

/* today, from DOS */
static DWORD dos_date(void);
#pragma aux dos_date = "mov ah, 2Ah" "int 21h" "mov ah, 0" value [cx dx] modify [ax];
static DWORD dos_time(void);
#pragma aux dos_time = "mov ah, 2Ch" "int 21h" value [cx dx] modify [ax];

static int weekday(int y, int m, int d)
{
    /* Sakamoto's: 0 = Sunday */
    static const int t[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3)
        y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

static void today(int *y, int *m, int *d)
{
    DWORD v = dos_date();
    *y = HIWORD(v);
    *m = HIBYTE(LOWORD(v));
    *d = LOBYTE(LOWORD(v));
}

/* ---- date formats as 3.1 shows them ----
   Observed (the samples of Brazil, Canada (French), Finland, South Korea,
   Sweden, Taiwan and the United States): a pattern is a weekday (ddd,
   dddd), then up to three parts (d, M, y runs) with text between them, in
   quotes or not. The short date is the parts in their order joined with
   sDate (Canada (French)'s yy-MM-dd shows 26/12/10). The long date is the
   weekday, then each piece of text without its quotes and one blank at its
   end, a blank, and the next part: " 10 December, 2026" for d MMMM, yyyy,
   " den 10 December 2026" for ' den 'd MMMM yyyy, " 2026. 12. 10" for
   yyyy.MM.dd. */
typedef struct {
    int wday;                   /* 0 none, 1 ddd, 2 dddd */
    int nparts;
    char kind[3];               /* 'd', 'M', 'y' */
    int count[3];               /* the run's length */
    char sep[3][24];            /* before the first part (after the weekday), between parts */
} LDATE;

static void add_text(char *d, const char *s, int n)
{
    int l = lstrlen(d);
    while (n-- > 0 && *s && l < 23) {
        if (*s != '\'')
            d[l++] = *s;
        s++;
    }
    d[l] = 0;
}

static void drop_blank(char *d)
{
    int n = lstrlen(d);
    if (n && d[n - 1] == ' ')
        d[n - 1] = 0;
}

static void parse_pat(const char *pat, LDATE *L)
{
    const char *p = pat, *lit = pat;
    int i;
    L->wday = 0;
    L->nparts = 0;
    for (i = 0; i < 3; i++) {
        L->sep[i][0] = 0;
        L->kind[i] = 0;
        L->count[i] = 0;
    }
    while (*p) {
        char c = *p;
        int n = 0;
        if (c == '\'') {
            p++;
            while (*p && *p != '\'')
                p++;
            if (*p)
                p++;
            continue;
        }
        if (c != 'd' && c != 'M' && c != 'y') {
            p++;
            continue;
        }
        while (p[n] == c)
            n++;
        if (c == 'd' && n >= 3 && !L->nparts && !L->wday) {
            L->wday = n >= 4 ? 2 : 1;
            p += n;
            lit = p;
            continue;
        }
        if (L->nparts < 3) {
            add_text(L->sep[L->nparts], lit, (int)(p - lit));
            drop_blank(L->sep[L->nparts]);
            L->kind[L->nparts] = c;
            L->count[L->nparts] = n;
            L->nparts++;
        }
        p += n;
        lit = p;
    }
}

static void part_text(char *o, char kind, int n, int y, int m, int d, BOOL shortd)
{
    if (kind == 'd')
        cat_num(o, d, n >= 2);
    else if (kind == 'M') {
        if (!shortd && n >= 4)
            lstrcat(o, month_names[m - 1]);
        else if (!shortd && n == 3) {
            char b[4];
            copyn(b, month_names[m - 1], 3, sizeof b);
            lstrcat(o, b);
        } else
            cat_num(o, m, n >= 2);
    } else
        cat_num(o, n >= 3 ? y : y % 100, n < 3);
}

static void render_long(char *o, const LDATE *L, int y, int m, int d, int wd)
{
    int i;
    o[0] = 0;
    if (L->wday == 2)
        lstrcat(o, wday_names[wd]);
    else if (L->wday == 1) {
        char b[4];
        copyn(b, wday_names[wd], 3, sizeof b);
        lstrcat(o, b);
    }
    for (i = 0; i < L->nparts; i++) {
        lstrcat(o, L->sep[i]);
        lstrcat(o, " ");
        part_text(o + lstrlen(o), L->kind[i], L->count[i], y, m, d, FALSE);
    }
}

static void render_short(char *o, const char *pat, const char *sdate, int y, int m, int d)
{
    LDATE L;
    int i;
    parse_pat(pat, &L);
    o[0] = 0;
    for (i = 0; i < L.nparts; i++) {
        if (i)
            lstrcat(o, sdate);
        part_text(o + lstrlen(o), L.kind[i], L.count[i], y, m, d, TRUE);
    }
}

static void fmt_long(char *o, const char *pat, int y, int m, int d, int wd)
{
    LDATE L;
    parse_pat(pat, &L);
    render_long(o, &L, y, m, d, wd);
}

/* ---- the main dialog ---- */

static void show_time(HWND dlg)
{
    char b[64];
    DWORD t = dos_time();
    intl_fmt_time(b, &cur, HIBYTE(HIWORD(t)), LOBYTE(HIWORD(t)), HIBYTE(LOWORD(t)));
    SetDlgItemText(dlg, IDC_IN_TIME, b);
}

static void show_samples(HWND dlg)
{
    char b[128], n[48];
    int y, m, d;
    today(&y, &m, &d);
    render_short(b, cur.sShortDate, cur.sDate, y, m, d);
    SetDlgItemText(dlg, IDC_IN_SDATE, b);
    fmt_long(b, cur.sLongDate, y, m, d, weekday(y, m, d));
    SetDlgItemText(dlg, IDC_IN_LDATE, b);
    show_time(dlg);
    fmt_number(n, 1, "22", cur.iCurrDigits, cur.sThousand, cur.sDecimal, 1);
    fmt_curr(b, n, cur.sCurrency, cur.iCurrency);
    SetDlgItemText(dlg, IDC_IN_CURRPOS, b);
    fmt_neg(b, n, cur.sCurrency, cur.iNegCurr);
    SetDlgItemText(dlg, IDC_IN_CURRNEG, b);
    fmt_number(b, 1234, "22", cur.iDigits, cur.sThousand, cur.sDecimal, cur.iLzero);
    SetDlgItemText(dlg, IDC_IN_NUM, b);
}

/* fill a combo box with the names of its hidden list box's lines; the
   index of the line whose key (or name, by) matches want, else -1 */
static void fill_combo(HWND dlg, int cb, int lb, int kind)
{
    HWND l = GetDlgItem(dlg, lb), c = GetDlgItem(dlg, cb);
    int i, n = (int)SendMessage(l, LB_GETCOUNT, 0, 0);
    SendMessage(c, CB_RESETCONTENT, 0, 0);
    for (i = 0; i < n; i++) {
        HGLOBAL h;
        char FAR *p = lb_text(l, i, &h);
        char name[64];
        if (!p)
            continue;
        if (kind == 0)
            country_name(p, name, sizeof name);
        else {
            INFENT e;
            parse_ent(p, &e);
            lstrcpy(name, e.name);
        }
        lb_free(h);
        SendMessage(c, CB_ADDSTRING, 0, (LPARAM)(LPSTR)name);
    }
}

static int find_ent(HWND dlg, int lb, const char *want, BOOL byfile)
{
    HWND l = GetDlgItem(dlg, lb);
    int i, n = (int)SendMessage(l, LB_GETCOUNT, 0, 0);
    for (i = 0; i < n; i++) {
        HGLOBAL h;
        char FAR *p = lb_text(l, i, &h);
        INFENT e;
        if (!p)
            continue;
        parse_ent(p, &e);
        lb_free(h);
        if (ci_eq(byfile ? e.file : e.key, want))
            return i;
    }
    return -1;
}

static BOOL get_ent(HWND dlg, int lb, int i, INFENT *e)
{
    HGLOBAL h;
    char FAR *p = lb_text(GetDlgItem(dlg, lb), i, &h);
    if (!p)
        return FALSE;
    parse_ent(p, e);
    lb_free(h);
    return TRUE;
}

static int lang0, kbd0;         /* the selections at the start */

static void init_main(HWND dlg)
{
    char b[64];
    int i, n;
    HWND lb;
    read_intl(&cur);
    fill_lb(GetDlgItem(dlg, IDC_IN_COUNTRYLB), "CONTROL.INF", "country", def_country);
    fill_lb(GetDlgItem(dlg, IDC_IN_LANGUAGELB), "SETUP.INF", "language", def_language);
    fill_lb(GetDlgItem(dlg, IDC_IN_KEYBOARDLB), "SETUP.INF", "keyboard.tables", def_keyboard);
    fill_combo(dlg, IDC_IN_COUNTRY, IDC_IN_COUNTRYLB, 0);
    fill_combo(dlg, IDC_IN_LANGUAGE, IDC_IN_LANGUAGELB, 1);
    fill_combo(dlg, IDC_IN_KEYBOARD, IDC_IN_KEYBOARDLB, 1);
    /* the country by its name */
    lb = GetDlgItem(dlg, IDC_IN_COUNTRYLB);
    n = (int)SendMessage(lb, LB_GETCOUNT, 0, 0);
    for (i = 0; i < n; i++) {
        HGLOBAL h;
        char FAR *p = lb_text(lb, i, &h);
        if (!p)
            continue;
        country_name(p, b, sizeof b);
        lb_free(h);
        if (ci_eq(b, cur.sCountry)) {
            SendDlgItemMessage(dlg, IDC_IN_COUNTRY, CB_SETCURSEL, i, 0);
            break;
        }
    }
    GetProfileString(s_intl, "sLanguage", "enu", b, sizeof b);
    lang0 = find_ent(dlg, IDC_IN_LANGUAGELB, b, FALSE);
    SendDlgItemMessage(dlg, IDC_IN_LANGUAGE, CB_SETCURSEL, lang0, 0);
    GetPrivateProfileString("keyboard", "keyboard.dll", "", b, sizeof b, s_sysini);
    kbd0 = find_ent(dlg, IDC_IN_KEYBOARDLB, b, TRUE);
    SendDlgItemMessage(dlg, IDC_IN_KEYBOARD, CB_SETCURSEL, kbd0, 0);
    SendDlgItemMessage(dlg, IDC_IN_MEASURE, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"Metric");
    SendDlgItemMessage(dlg, IDC_IN_MEASURE, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"English");
    SendDlgItemMessage(dlg, IDC_IN_MEASURE, CB_SETCURSEL, cur.iMeasure ? 1 : 0, 0);
    SetDlgItemText(dlg, IDC_IN_LIST, cur.sList);
    show_samples(dlg);
}

static void country_chosen(HWND dlg)
{
    int i = (int)SendDlgItemMessage(dlg, IDC_IN_COUNTRY, CB_GETCURSEL, 0, 0);
    HGLOBAL h;
    char FAR *p;
    if (i < 0)
        return;
    p = lb_text(GetDlgItem(dlg, IDC_IN_COUNTRYLB), i, &h);
    if (!p)
        return;
    load_country(p, &cur);
    lb_free(h);
    SendDlgItemMessage(dlg, IDC_IN_MEASURE, CB_SETCURSEL, cur.iMeasure ? 1 : 0, 0);
    SetDlgItemText(dlg, IDC_IN_LIST, cur.sList);
    show_samples(dlg);
}

/* ---- Install Driver ---- */

static char drv_prompt[160], drv_path[144];

BOOL FAR PASCAL __loadds InstallDrvProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    F1_HELP(dlg, msg);
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemText(dlg, IDC_DR_TEXT, drv_prompt);
        SetDlgItemText(dlg, IDC_DR_PATH, drv_path);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDOK:
            GetDlgItemText(dlg, IDC_DR_PATH, drv_path, sizeof drv_path);
            EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_DR_BROWSE: {
            /* UNVERIFIED: 3.1's Browse dialog (w16: COMMDLG's, its folder
               taken) */
            OPENFILENAME o;
            char file[144];
            int k;
            file[0] = 0;
            {
                char *z = (char *)&o;
                for (k = 0; k < (int)sizeof o; k++)
                    z[k] = 0;
            }
            o.lStructSize = sizeof o;
            o.hwndOwner = dlg;
            o.lpstrFile = file;
            o.nMaxFile = sizeof file;
            o.lpstrFilter = "All Files (*.*)\0*.*\0";
            o.lpstrTitle = "Browse";
            o.Flags = OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
            if (GetOpenFileName(&o)) {
                for (k = lstrlen(file); k > 0 && file[k - 1] != '\\'; k--)
                    ;
                file[k] = 0;
                SetDlgItemText(dlg, IDC_DR_PATH, file);
            }
            return TRUE;
        }
        case IDC_HELP:
            cpl_help(dlg, HC_INSTALLDRV);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* the file from dir (a compressed copy, its last letter "_", found too)
   into the System directory, expanded */
static BOOL lz_install(const char *dir, const char *file)
{
    char src[160], dst[160];
    OFSTRUCT os, od;
    HFILE hs, hd;
    LONG r;
    cpl_join(src, sizeof src, dir, file);
    cpl_sysdir(dst, sizeof dst);
    lstrcat(dst, file);
    hs = LZOpenFile(src, &os, OF_READ);
    if (hs < 0)
        return FALSE;
    hd = LZOpenFile(dst, &od, OF_CREATE);
    if (hd < 0) {
        LZClose(hs);
        return FALSE;
    }
    r = LZCopy(hs, hd);
    LZClose(hs);
    LZClose(hd);
    if (r < 0) {
        cpl_delete(dst);
        return FALSE;
    }
    return TRUE;
}

/* the file an entry names: copied in (asking for its disk) unless already
   there; FALSE when the user gave up */
static BOOL install_file(HWND dlg, const INFENT *e)
{
    char up[24], v[8], path[160];
    if (!e->file[0])
        return TRUE;
    lstrcpy(up, e->file);
    AnsiUpper(up);
    cpl_sysdir(path, sizeof path);
    lstrcat(path, e->file);
    GetPrivateProfileString("installed", up, "", v, sizeof v, s_ctlini);
    if (ci_eq(v, "yes") && cpl_file_size(path) >= 0)
        return TRUE;
    {
        char raw[24];
        lstrcpy(raw, e->rawfile);
        AnsiUpper(raw);
        wsprintf(drv_prompt, "Insert w16 Disk #%d or a disk with the updated %s file in:",
                 e->disk, (LPSTR)raw);
    }
    /* observed: 3.1=yes is there even when the disk prompt is cancelled */
    WritePrivateProfileString("installed", "3.1", "yes", s_ctlini);
    lstrcpy(drv_path, "A:\\");
    for (;;) {
        if (cpl_dialog(dlg, DLG_INSTALLDRV, InstallDrvProc) != IDOK)
            return FALSE;
        if (lz_install(drv_path, e->file))
            break;
    }
    WritePrivateProfileString("installed", up, "yes", s_ctlini);
    return TRUE;
}

/* OK: the language and the keyboard layout first (each may be given up,
   the dialog then stays), then [intl] */
static BOOL apply(HWND dlg)
{
    int lang = (int)SendDlgItemMessage(dlg, IDC_IN_LANGUAGE, CB_GETCURSEL, 0, 0);
    int kbd = (int)SendDlgItemMessage(dlg, IDC_IN_KEYBOARD, CB_GETCURSEL, 0, 0);
    INFENT le, ke;
    BOOL dolang = lang >= 0 && lang != lang0 && get_ent(dlg, IDC_IN_LANGUAGELB, lang, &le);
    BOOL dokbd = kbd >= 0 && kbd != kbd0 && get_ent(dlg, IDC_IN_KEYBOARDLB, kbd, &ke);
    if (dolang && !install_file(dlg, &le))
        return FALSE;
    if (dokbd && !install_file(dlg, &ke))
        return FALSE;
    GetDlgItemText(dlg, IDC_IN_LIST, cur.sList, sizeof cur.sList);
    cur.iMeasure = SendDlgItemMessage(dlg, IDC_IN_MEASURE, CB_GETCURSEL, 0, 0) == 1;
    if (dolang) {
        WriteProfileString(s_intl, "sLanguage", le.key);
        WritePrivateProfileString("boot", "language.dll", le.file, s_sysini);
        WritePrivateProfileString("boot.description", "language.dll", le.name, s_sysini);
    }
    if (dokbd)
        WritePrivateProfileString("keyboard", "keyboard.dll", ke.file, s_sysini);
    write_intl(&cur);
    SendMessage(HWND_BROADCAST, WM_WININICHANGE, 0, (LPARAM)(LPSTR)s_intl);
    return TRUE;
}

/* ---- Date Format ---- */

static INTL work;               /* a format dialog's copy */
static BOOL long_dirty, short_dirty;

/* a separator for a pattern: in quotes when it has letters */
static void put_sep(char *o, const char *sep)
{
    const char *q;
    BOOL letters = FALSE;
    for (q = sep; *q; q++)
        if ((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z'))
            letters = TRUE;
    if (letters)
        lstrcat(o, "'");
    lstrcat(o, sep);
    if (letters)
        lstrcat(o, "'");
}

/* the pattern of a long date chosen in the dialog (UNVERIFIED: 3.1's way
   of writing one: w16 puts each separator and a blank before each part) */
static void build_long(char *o, const LDATE *L)
{
    int i, k;
    o[0] = 0;
    if (L->wday)
        lstrcat(o, L->wday == 2 ? "dddd" : "ddd");
    for (i = 0; i < L->nparts; i++) {
        if (i || L->wday || L->sep[0][0]) {
            put_sep(o, L->sep[i]);
            if (i || L->wday)
                lstrcat(o, " ");
        }
        for (k = 0; k < L->count[i]; k++) {
            char b[2];
            b[0] = L->kind[i];
            b[1] = 0;
            lstrcat(o, b);
        }
    }
}

static int ld_order(const LDATE *L)
{
    return L->kind[0] == 'd' ? 1 : L->kind[0] == 'y' ? 2 : 0;
}

static int ld_count(const LDATE *L, char k, int def)
{
    int i;
    for (i = 0; i < L->nparts; i++)
        if (L->kind[i] == k)
            return L->count[i];
    return def;
}

static LDATE ld;
static int ld_ord;              /* the order the radio buttons show */

static int radio_of(HWND dlg, int first, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if (IsDlgButtonChecked(dlg, first + i))
            return i;
    return 0;
}

/* the long date's three boxes in order, with the separators between,
   3 pixels apart (3.1's MDY row: month 132-216, separator 219-254, day
   257-292, separator 295-330, year 333-386) */
static void place_long(HWND dlg)
{
    int ids[3], i, x;
    RECT r;
    if (ld_ord == 0) {
        ids[0] = IDC_ID_MONTH; ids[1] = IDC_ID_DAY; ids[2] = IDC_ID_YEAR;
    } else if (ld_ord == 1) {
        ids[0] = IDC_ID_DAY; ids[1] = IDC_ID_MONTH; ids[2] = IDC_ID_YEAR;
    } else {
        ids[0] = IDC_ID_YEAR; ids[1] = IDC_ID_MONTH; ids[2] = IDC_ID_DAY;
    }
    SetRect(&r, 68, 120, 0, 0);
    MapDialogRect(dlg, &r);
    x = r.left;
    for (i = 0; i < 3; i++) {
        HWND c = GetDlgItem(dlg, ids[i]);
        RECT w;
        POINT pt;
        GetWindowRect(c, &w);
        pt.x = w.left;
        pt.y = w.top;
        ScreenToClient(dlg, &pt);
        SetWindowPos(c, NULL, x, pt.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        x += w.right - w.left;
        if (i < 2) {
            HWND s = GetDlgItem(dlg, i ? IDC_ID_SEP3 : IDC_ID_SEP2);
            GetWindowRect(s, &w);
            pt.x = w.left;
            pt.y = w.top;
            ScreenToClient(dlg, &pt);
            x += 3;
            SetWindowPos(s, NULL, x, pt.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
            x += w.right - w.left + 3;
        }
    }
}

static void read_long(HWND dlg)
{
    static const char ords[3][4] = { "MdY", "dMY", "YMd" };
    int i, mf, df, yf;
    ld_ord = radio_of(dlg, IDC_ID_LMDY, 3);
    i = (int)SendDlgItemMessage(dlg, IDC_ID_WDAY, CB_GETCURSEL, 0, 0);
    ld.wday = i < 0 ? 0 : i;
    i = (int)SendDlgItemMessage(dlg, IDC_ID_MONTH, CB_GETCURSEL, 0, 0);
    mf = i < 0 ? 4 : i + 1;
    df = SendDlgItemMessage(dlg, IDC_ID_DAY, CB_GETCURSEL, 0, 0) == 1 ? 2 : 1;
    yf = SendDlgItemMessage(dlg, IDC_ID_YEAR, CB_GETCURSEL, 0, 0) == 1 ? 4 : 2;
    ld.nparts = 3;
    for (i = 0; i < 3; i++) {
        char k = ords[ld_ord][i];
        ld.kind[i] = (char)(k == 'Y' ? 'y' : k);
        ld.count[i] = k == 'M' ? mf : k == 'd' ? df : yf;
    }
    GetDlgItemText(dlg, IDC_ID_SEP1, ld.sep[0], sizeof ld.sep[0]);
    GetDlgItemText(dlg, IDC_ID_SEP2, ld.sep[1], sizeof ld.sep[1]);
    GetDlgItemText(dlg, IDC_ID_SEP3, ld.sep[2], sizeof ld.sep[2]);
}

/* the sample: Sunday, March 5 of this year (as 3.1 shows it) */
static void long_sample(HWND dlg)
{
    char pat[96], b[128];
    int y, m, d;
    today(&y, &m, &d);
    if (long_dirty) {
        read_long(dlg);
        build_long(pat, &ld);
    } else
        lstrcpy(pat, work.sLongDate);
    fmt_long(b, pat, y, 3, 5, 0);
    SetDlgItemText(dlg, IDC_ID_SAMPLE, b);
}

static int count_of(const char *s, char c)
{
    int n = 0, best = 0;
    for (; *s; s++) {
        if (*s == c) {
            if (++n > best)
                best = n;
        } else
            n = 0;
    }
    return best;
}

BOOL FAR PASCAL __loadds IntlDateProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    F1_HELP(dlg, msg);
    switch (msg) {
    case WM_INITDIALOG: {
        int y, m, d;
        char b[8];
        today(&y, &m, &d);
        short_dirty = long_dirty = FALSE;
        CheckRadioButton(dlg, IDC_ID_SMDY, IDC_ID_SYMD, IDC_ID_SMDY + (work.iDate % 3));
        SetDlgItemText(dlg, IDC_ID_SSEP, work.sDate);
        CheckDlgButton(dlg, IDC_ID_DAYLZ, count_of(work.sShortDate, 'd') >= 2);
        CheckDlgButton(dlg, IDC_ID_MONLZ, count_of(work.sShortDate, 'M') >= 2);
        CheckDlgButton(dlg, IDC_ID_CENTURY, count_of(work.sShortDate, 'y') >= 3);
        parse_pat(work.sLongDate, &ld);
        ld_ord = ld_order(&ld);
        CheckRadioButton(dlg, IDC_ID_LMDY, IDC_ID_LYMD, IDC_ID_LMDY + ld_ord);
        SendDlgItemMessage(dlg, IDC_ID_WDAY, CB_ADDSTRING, 0, (LPARAM)(LPSTR)" ");
        SendDlgItemMessage(dlg, IDC_ID_WDAY, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"Sun");
        SendDlgItemMessage(dlg, IDC_ID_WDAY, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"Sunday");
        SendDlgItemMessage(dlg, IDC_ID_WDAY, CB_SETCURSEL, ld.wday, 0);
        SendDlgItemMessage(dlg, IDC_ID_MONTH, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"3");
        SendDlgItemMessage(dlg, IDC_ID_MONTH, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"03");
        SendDlgItemMessage(dlg, IDC_ID_MONTH, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"Mar");
        SendDlgItemMessage(dlg, IDC_ID_MONTH, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"March");
        SendDlgItemMessage(dlg, IDC_ID_MONTH, CB_SETCURSEL, ld_count(&ld, 'M', 4) - 1, 0);
        SendDlgItemMessage(dlg, IDC_ID_DAY, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"5");
        SendDlgItemMessage(dlg, IDC_ID_DAY, CB_ADDSTRING, 0, (LPARAM)(LPSTR)"05");
        SendDlgItemMessage(dlg, IDC_ID_DAY, CB_SETCURSEL, ld_count(&ld, 'd', 2) >= 2, 0);
        wsprintf(b, "%02d", y % 100);
        SendDlgItemMessage(dlg, IDC_ID_YEAR, CB_ADDSTRING, 0, (LPARAM)(LPSTR)b);
        wsprintf(b, "%d", y);
        SendDlgItemMessage(dlg, IDC_ID_YEAR, CB_ADDSTRING, 0, (LPARAM)(LPSTR)b);
        SendDlgItemMessage(dlg, IDC_ID_YEAR, CB_SETCURSEL, ld_count(&ld, 'y', 4) >= 3, 0);
        SetDlgItemText(dlg, IDC_ID_SEP1, ld.sep[0]);
        SetDlgItemText(dlg, IDC_ID_SEP2, ld.sep[1]);
        SetDlgItemText(dlg, IDC_ID_SEP3, ld.sep[2]);
        place_long(dlg);
        long_dirty = FALSE;
        long_sample(dlg);
        return TRUE;
    }
    case WM_COMMAND:
        switch (wp) {
        case IDC_ID_SMDY: case IDC_ID_SDMY: case IDC_ID_SYMD:
            CheckRadioButton(dlg, IDC_ID_SMDY, IDC_ID_SYMD, wp);
            short_dirty = TRUE;
            return TRUE;
        case IDC_ID_DAYLZ: case IDC_ID_MONLZ: case IDC_ID_CENTURY:
            short_dirty = TRUE;
            return TRUE;
        case IDC_ID_SSEP:
            if (HIWORD(lp) == EN_CHANGE)
                short_dirty = TRUE;
            return TRUE;
        case IDC_ID_LMDY: case IDC_ID_LDMY: case IDC_ID_LYMD:
            CheckRadioButton(dlg, IDC_ID_LMDY, IDC_ID_LYMD, wp);
            long_dirty = TRUE;
            ld_ord = (int)(wp - IDC_ID_LMDY);
            place_long(dlg);
            long_sample(dlg);
            return TRUE;
        case IDC_ID_WDAY: case IDC_ID_MONTH: case IDC_ID_DAY: case IDC_ID_YEAR:
            if (HIWORD(lp) == CBN_SELCHANGE) {
                long_dirty = TRUE;
                long_sample(dlg);
            }
            return TRUE;
        case IDC_ID_SEP1: case IDC_ID_SEP2: case IDC_ID_SEP3:
            if (HIWORD(lp) == EN_CHANGE && GetFocus() == (HWND)LOWORD(lp)) {
                long_dirty = TRUE;
                long_sample(dlg);
            }
            return TRUE;
        case IDOK: {
            if (short_dirty) {
                static const char *const ord[3] = { "MDY", "DMY", "YMD" };
                const char *o;
                char sep[8], *q = work.sShortDate;
                int i;
                work.iDate = radio_of(dlg, IDC_ID_SMDY, 3);
                GetDlgItemText(dlg, IDC_ID_SSEP, sep, sizeof sep);
                lstrcpy(work.sDate, sep);
                o = ord[work.iDate];
                for (i = 0; i < 3; i++) {
                    if (o[i] == 'M')
                        lstrcpy(q, IsDlgButtonChecked(dlg, IDC_ID_MONLZ) ? "MM" : "M");
                    else if (o[i] == 'D')
                        lstrcpy(q, IsDlgButtonChecked(dlg, IDC_ID_DAYLZ) ? "dd" : "d");
                    else
                        lstrcpy(q, IsDlgButtonChecked(dlg, IDC_ID_CENTURY) ? "yyyy" : "yy");
                    q += lstrlen(q);
                    if (i < 2) {
                        lstrcpy(q, sep);
                        q += lstrlen(q);
                    }
                }
            }
            if (long_dirty) {
                read_long(dlg);
                build_long(work.sLongDate, &ld);
            }
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_HELP:
            cpl_help(dlg, HC_INTLDATE);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* ---- Time Format ---- */

BOOL FAR PASCAL __loadds IntlTimeProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    F1_HELP(dlg, msg);
    switch (msg) {
    case WM_INITDIALOG:
        CheckRadioButton(dlg, IDC_IT_12, IDC_IT_24, work.iTime ? IDC_IT_24 : IDC_IT_12);
        SetDlgItemText(dlg, IDC_IT_AM, work.s1159);
        SetDlgItemText(dlg, IDC_IT_PM, work.s2359);
        SetDlgItemText(dlg, IDC_IT_SEP, work.sTime);
        CheckRadioButton(dlg, IDC_IT_NOLZ, IDC_IT_LZ, work.iTLZero ? IDC_IT_LZ : IDC_IT_NOLZ);
        return TRUE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_IT_12: case IDC_IT_24:
            CheckRadioButton(dlg, IDC_IT_12, IDC_IT_24, wp);
            return TRUE;
        case IDC_IT_NOLZ: case IDC_IT_LZ:
            CheckRadioButton(dlg, IDC_IT_NOLZ, IDC_IT_LZ, wp);
            return TRUE;
        case IDOK:
            work.iTime = IsDlgButtonChecked(dlg, IDC_IT_24) != 0;
            work.iTLZero = IsDlgButtonChecked(dlg, IDC_IT_LZ) != 0;
            GetDlgItemText(dlg, IDC_IT_AM, work.s1159, sizeof work.s1159);
            GetDlgItemText(dlg, IDC_IT_PM, work.s2359, sizeof work.s2359);
            GetDlgItemText(dlg, IDC_IT_SEP, work.sTime, sizeof work.sTime);
            EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_HELP:
            cpl_help(dlg, HC_INTLTIME);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* ---- Currency Format ---- */

static void curr_lists(HWND dlg)
{
    char sym[24], b[64], n[24];
    int i, pos, neg;
    GetDlgItemText(dlg, IDC_IC_SYMBOL, sym, sizeof sym);
    pos = (int)SendDlgItemMessage(dlg, IDC_IC_POS, CB_GETCURSEL, 0, 0);
    neg = (int)SendDlgItemMessage(dlg, IDC_IC_NEG, CB_GETCURSEL, 0, 0);
    if (pos < 0)
        pos = work.iCurrency;
    if (neg < 0)
        neg = work.iNegCurr;
    SendDlgItemMessage(dlg, IDC_IC_POS, CB_RESETCONTENT, 0, 0);
    SendDlgItemMessage(dlg, IDC_IC_NEG, CB_RESETCONTENT, 0, 0);
    for (i = 0; i < 4; i++) {
        fmt_curr(b, "1", sym, i);
        SendDlgItemMessage(dlg, IDC_IC_POS, CB_ADDSTRING, 0, (LPARAM)(LPSTR)b);
    }
    wsprintf(n, "123%s22", (LPSTR)work.sDecimal);
    for (i = 0; i < 11; i++) {
        fmt_neg(b, n, sym, i);
        SendDlgItemMessage(dlg, IDC_IC_NEG, CB_ADDSTRING, 0, (LPARAM)(LPSTR)b);
    }
    SendDlgItemMessage(dlg, IDC_IC_POS, CB_SETCURSEL, pos, 0);
    SendDlgItemMessage(dlg, IDC_IC_NEG, CB_SETCURSEL, neg, 0);
}

static int digits_of(HWND dlg, int id, int old)
{
    char b[8];
    long v;
    GetDlgItemText(dlg, id, b, sizeof b);
    if (!cpl_atol(b, &v) || v < 0 || v > 9)
        return old;
    return (int)v;
}

BOOL FAR PASCAL __loadds IntlCurrProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    F1_HELP(dlg, msg);
    switch (msg) {
    case WM_INITDIALOG: {
        char b[8];
        SetDlgItemText(dlg, IDC_IC_SYMBOL, work.sCurrency);
        wsprintf(b, "%d", work.iCurrDigits);
        SetDlgItemText(dlg, IDC_IC_DIGITS, b);
        curr_lists(dlg);
        return TRUE;
    }
    case WM_COMMAND:
        switch (wp) {
        case IDC_IC_SYMBOL:
            if (HIWORD(lp) == EN_CHANGE)
                curr_lists(dlg);
            return TRUE;
        case IDOK: {
            int i;
            GetDlgItemText(dlg, IDC_IC_SYMBOL, work.sCurrency, sizeof work.sCurrency);
            i = (int)SendDlgItemMessage(dlg, IDC_IC_POS, CB_GETCURSEL, 0, 0);
            if (i >= 0)
                work.iCurrency = i;
            i = (int)SendDlgItemMessage(dlg, IDC_IC_NEG, CB_GETCURSEL, 0, 0);
            if (i >= 0)
                work.iNegCurr = i;
            work.iCurrDigits = digits_of(dlg, IDC_IC_DIGITS, work.iCurrDigits);
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_HELP:
            cpl_help(dlg, HC_INTLCURR);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* ---- Number Format ---- */

BOOL FAR PASCAL __loadds IntlNumProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)lp;
    F1_HELP(dlg, msg);
    switch (msg) {
    case WM_INITDIALOG: {
        char b[8];
        SetDlgItemText(dlg, IDC_IN_THOUSAND, work.sThousand);
        SetDlgItemText(dlg, IDC_IN_DECIMAL, work.sDecimal);
        wsprintf(b, "%d", work.iDigits);
        SetDlgItemText(dlg, IDC_IN_DIGITS, b);
        CheckRadioButton(dlg, IDC_IN_NOLZ, IDC_IN_LZ, work.iLzero ? IDC_IN_LZ : IDC_IN_NOLZ);
        return TRUE;
    }
    case WM_COMMAND:
        switch (wp) {
        case IDC_IN_NOLZ: case IDC_IN_LZ:
            CheckRadioButton(dlg, IDC_IN_NOLZ, IDC_IN_LZ, wp);
            return TRUE;
        case IDOK:
            GetDlgItemText(dlg, IDC_IN_THOUSAND, work.sThousand, sizeof work.sThousand);
            GetDlgItemText(dlg, IDC_IN_DECIMAL, work.sDecimal, sizeof work.sDecimal);
            work.iDigits = digits_of(dlg, IDC_IN_DIGITS, work.iDigits);
            work.iLzero = IsDlgButtonChecked(dlg, IDC_IN_LZ) != 0;
            EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_HELP:
            cpl_help(dlg, HC_INTLNUM);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

static void sub_dialog(HWND dlg, int id, DLGPROC proc)
{
    work = cur;
    if (cpl_dialog(dlg, id, proc) == IDOK) {
        cur = work;
        show_samples(dlg);
    }
}

BOOL FAR PASCAL __loadds IntlProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
    F1_HELP(dlg, msg);
    switch (msg) {
    case WM_INITDIALOG:
        intl_dlg = dlg;
        init_main(dlg);
        SetTimer(dlg, 1, 1000, NULL);
        return TRUE;
    case WM_TIMER:
        show_time(dlg);
        return TRUE;
    case WM_DESTROY:
        KillTimer(dlg, 1);
        return FALSE;
    case WM_COMMAND:
        switch (wp) {
        case IDC_IN_COUNTRY:
            if (HIWORD(lp) == CBN_SELCHANGE)
                country_chosen(dlg);
            return TRUE;
        case IDC_IN_MEASURE:
            if (HIWORD(lp) == CBN_SELCHANGE)
                cur.iMeasure = SendDlgItemMessage(dlg, IDC_IN_MEASURE, CB_GETCURSEL, 0, 0) == 1;
            return TRUE;
        case IDC_IN_DATECHG: case IDC_IN_DATEKEY:
            sub_dialog(dlg, DLG_INTLDATE, IntlDateProc);
            return TRUE;
        case IDC_IN_TIMECHG: case IDC_IN_TIMEKEY:
            sub_dialog(dlg, DLG_INTLTIME, IntlTimeProc);
            return TRUE;
        case IDC_IN_CURRCHG: case IDC_IN_CURRKEY:
            sub_dialog(dlg, DLG_INTLCURR, IntlCurrProc);
            return TRUE;
        case IDC_IN_NUMCHG: case IDC_IN_NUMKEY:
            sub_dialog(dlg, DLG_INTLNUM, IntlNumProc);
            return TRUE;
        case IDOK:
            if (apply(dlg))
                EndDialog(dlg, IDOK);
            return TRUE;
        case IDCANCEL:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case IDC_HELP:
            cpl_help(dlg, HC_INTL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

void intl_applet(HWND parent)
{
    cpl_dialog(parent, DLG_INTL, IntlProc);
}

/* the dialogs of Date & Time format their fields as [intl] says */
void intl_read(INTL_SHORT *t)
{
    INTL i;
    read_intl(&i);
    t->iDate = i.iDate;
    t->iTime = i.iTime;
    t->iTLZero = i.iTLZero;
    lstrcpy(t->sDate, i.sDate);
    lstrcpy(t->sTime, i.sTime);
    lstrcpy(t->s1159, i.s1159);
    lstrcpy(t->s2359, i.s2359);
    t->day_lz = count_of(i.sShortDate, 'd') >= 2;
    t->month_lz = count_of(i.sShortDate, 'M') >= 2;
    t->century = count_of(i.sShortDate, 'y') >= 3;
}
