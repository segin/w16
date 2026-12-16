/**
 * @file cal.c
 * @brief w16 Calendar: dates, the .CAL file and the day records.
 *
 * The file (the specification's section 4): block 0 a header (the magic
 * B5 A2 B0 B3 B3 B0 A2 B5, the count of date descriptors, early ring,
 * sound, interval mode and minutes, hour format, starting time), from 40h
 * the descriptors (12 bytes each, by date), then each day record in whole
 * 64-byte blocks: a 10-byte header (0, its date, 0, the notes' and the
 * appointments' sizes), the notes with their NUL, the appointments (size,
 * flags, time, text and NUL), by time. A descriptor's idr is FFFFh in the
 * file and dl a block number or FFFFh. Opening checks only the magic's
 * last two bytes, as Windows 3.1's does.
 */
#include "calendar.h"

DD vrgdd[CDDMAX];
WORD vcdd;
CALHDR vhdr;
BOOL vfDirty, vfReadOnly;
char vszFile[144];

/** Each descriptor's day record (a CBDR global block), or 0. */
static HGLOBAL vrghDr[CDDMAX];

static const BYTE rgbMagic[8] = { 0xB5, 0xA2, 0xB0, 0xB3, 0xB3, 0xB0, 0xA2, 0xB5 };
static const WORD mpmondays[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
static const BYTE rgbDaysInMonth[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

void MemSet(void FAR *p, BYTE b, WORD n)
{
    BYTE FAR *q = (BYTE FAR *)p;
    while (n--)
        *q++ = b;
}

void MemCopy(void FAR *d, const void FAR *s, WORD n)
{
    BYTE FAR *a = (BYTE FAR *)d;
    const BYTE FAR *b = (const BYTE FAR *)s;
    if (a < b)
        while (n--)
            *a++ = *b++;
    else {
        a += n;
        b += n;
        while (n--)
            *--a = *--b;
    }
}

/* ---- dates ---- */

/**
 * @brief A date's code: days since January 1, 1980 (every fourth year a
 *        leap year in 1980-2099).
 */
WORD DtFromD3(const D3 *d)
{
    WORD dt = d->wYear * 365;
    if (d->wYear)
        dt += ((d->wYear - 1) >> 2) + 1;
    dt += mpmondays[d->wMonth];
    if (!(d->wYear & 3) && d->wMonth > 1)
        dt++;
    return dt + d->wDay;
}

/**
 * @brief A date code taken apart.
 */
void D3FromDt(WORD dt, D3 *d)
{
    WORD rem = dt % 1461, m;
    d->wYear = (dt / 1461) * 4;
    if (rem >= 366) {
        rem -= 366;
        d->wYear++;
        while (rem >= 365) {
            rem -= 365;
            d->wYear++;
        }
    }
    for (m = 0; m < 12; m++) {
        WORD n = rgbDaysInMonth[m] + (m == 1 && !(d->wYear & 3));
        if (rem < n)
            break;
        rem -= n;
    }
    d->wMonth = m;
    d->wDay = rem;
}

WORD DaysInMonth(WORD wMonth, WORD wYear)
{
    return rgbDaysInMonth[wMonth] + (wMonth == 1 && !(wYear & 3));
}

/** @brief 0 Sunday ... 6 Saturday (January 1, 1980 a Tuesday). */
WORD DayOfWeek(WORD dt)
{
    return (WORD)(((DWORD)dt + 2) % 7);
}

int FtCmp(const FT *a, const FT *b)
{
    if (a->dt != b->dt)
        return a->dt < b->dt ? -1 : 1;
    if (a->tm != b->tm)
        return a->tm < b->tm ? -1 : 1;
    return 0;
}

void FtAddMin(FT *f, WORD cMin)
{
    f->tm += cMin;
    if (f->tm > 1439) {
        f->tm -= 1440;
        f->dt++;
    }
}

/**
 * @brief The date and time now, from DOS (the date again when the time is
 *        midnight, so a rollover between the two calls pairs right).
 */
void GetNow(FT *f)
{
    WORD y = 0, m = 0, d, h = 0, mi;
    D3 d3;
    _asm {
        mov ah, 2Ah
        int 21h
        mov y, cx
        mov m, dx
    }
    _asm {
        mov ah, 2Ch
        int 21h
        mov h, cx
    }
    if (!(h & 0xFFFF)) {
        _asm {
            mov ah, 2Ah
            int 21h
            mov y, cx
            mov m, dx
        }
    }
    d = m & 0xFF;
    m >>= 8;
    mi = h & 0xFF;
    h >>= 8;
    if (y < 1980)
        y = 1980;
    if (y > 2099)
        y = 2099;
    d3.wYear = y - 1980;
    d3.wMonth = m - 1;
    d3.wDay = d - 1;
    f->dt = DtFromD3(&d3);
    f->tm = h * 60 + mi;
}

/* ---- the descriptors ---- */

/**
 * @brief Where dt is in the table, or where it would go.
 */
int FindDd(WORD dt, BOOL *found)
{
    int lo = 0, hi = (int)vcdd;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (vrgdd[mid].dt < dt)
            lo = mid + 1;
        else
            hi = mid;
    }
    *found = lo < (int)vcdd && vrgdd[lo].dt == dt;
    return lo;
}

DD *GetDd(WORD dt)
{
    BOOL f;
    int i = FindDd(dt, &f);
    return f ? &vrgdd[i] : NULL;
}

/**
 * @brief dt's descriptor, made if there is none (NULL: the table is full).
 */
DD *MakeDd(WORD dt)
{
    BOOL f;
    int i = FindDd(dt, &f), k;
    if (f)
        return &vrgdd[i];
    if (vcdd >= CDDMAX)
        return NULL;
    for (k = (int)vcdd; k > i; k--) {
        vrgdd[k] = vrgdd[k - 1];
        vrghDr[k] = vrghDr[k - 1];
    }
    vcdd++;
    MemSet(&vrgdd[i], 0, sizeof(DD));
    vrgdd[i].dt = dt;
    vrgdd[i].dl = DLNIL;
    vrgdd[i].idr = IDRNIL;
    vrgdd[i].dlSave = 0xFFFE;
    vrghDr[i] = 0;
    return &vrgdd[i];
}

static void DeleteDdAt(int i)
{
    int k;
    if (vrghDr[i])
        GlobalFree(vrghDr[i]);
    for (k = i; k + 1 < (int)vcdd; k++) {
        vrgdd[k] = vrgdd[k + 1];
        vrghDr[k] = vrghDr[k + 1];
    }
    vcdd--;
}

/**
 * @brief A descriptor with nothing left (no markings, notes or
 *        appointments) taken out, as Windows 3.1's does.
 */
void PruneDd(WORD dt)
{
    BOOL f;
    int i = FindDd(dt, &f);
    if (!f || vrgdd[i].tdd)
        return;
    if (vrghDr[i]) {
        DRH FAR *h = (DRH FAR *)GlobalLock(vrghDr[i]);
        BOOL empty = !h->cbNotes && !h->cbTqr;
        GlobalUnlock(vrghDr[i]);
        if (!empty)
            return;
    }
    DeleteDdAt(i);
}

/**
 * @brief dt's day record (locked: DrChanged or the caller unlocks it by
 *        leaving it locked; the blocks are fixed), made when asked.
 */
BYTE FAR *GetDr(WORD dt, BOOL create)
{
    BOOL f;
    int i = FindDd(dt, &f);
    DRH FAR *h;
    if (!f) {
        if (!create || !MakeDd(dt))
            return NULL;
        i = FindDd(dt, &f);
    }
    if (!vrghDr[i]) {
        if (!create)
            return NULL;
        vrghDr[i] = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, CBDR);
        if (!vrghDr[i])
            return NULL;
        h = (DRH FAR *)GlobalLock(vrghDr[i]);
        h->dt = dt;
        GlobalUnlock(vrghDr[i]);
    }
    return (BYTE FAR *)GlobalLock(vrghDr[i]);
}

/**
 * @brief The file is changed (a day's record): its record's dirty word 1,
 *        which the file then has (Windows 3.1's writes a changed record
 *        with it set and copies an unchanged one's blocks as they were).
 */
void DrChanged(WORD dt)
{
    BOOL f;
    int i = FindDd(dt, &f);
    if (f && vrghDr[i]) {
        DRH FAR *h = (DRH FAR *)GlobalLock(vrghDr[i]);
        h->fDirty = 1;
        GlobalUnlock(vrghDr[i]);
    }
    vfDirty = TRUE;
}

void CalFreeAll(void)
{
    WORD i;
    for (i = 0; i < vcdd; i++)
        if (vrghDr[i]) {
            GlobalFree(vrghDr[i]);
            vrghDr[i] = 0;
        }
    vcdd = 0;
}

/* ---- appointments ---- */

#define TQR(dr) ((dr) + sizeof(DRH) + ((DRH FAR *)(dr))->cbNotes)
#define CBTQR(dr) (((DRH FAR *)(dr))->cbTqr)

BYTE FAR *QrFind(BYTE FAR *dr, WORD tm)
{
    BYTE FAR *q = TQR(dr), FAR *e = q + CBTQR(dr);
    for (; q < e && q[0] >= 5; q += q[0])
        if (*(WORD FAR *)(q + 2) == tm)
            return q;
    return NULL;
}

/** @brief The first appointment after tm, or NULL. */
BYTE FAR *QrNextAfter(BYTE FAR *dr, WORD tm)
{
    BYTE FAR *q = TQR(dr), FAR *e = q + CBTQR(dr);
    for (; q < e && q[0] >= 5; q += q[0])
        if (*(WORD FAR *)(q + 2) > tm)
            return q;
    return NULL;
}

/**
 * @brief The number of alarms on dt counted again into its descriptor.
 */
void RecountAlarms(WORD dt)
{
    DD *d = GetDd(dt);
    BYTE FAR *dr;
    WORD n = 0;
    if (!d)
        return;
    dr = GetDr(dt, FALSE);
    if (dr) {
        BYTE FAR *q = TQR(dr), FAR *e = q + CBTQR(dr);
        for (; q < e && q[0] >= 5; q += q[0])
            if (q[1] & QR_ALARM)
                n++;
    }
    d->cAlarms = n;
}

/**
 * @brief An appointment set: kept only with text, an alarm or as a special
 *        time (the sparse rule); FALSE when the day has no more room.
 */
BOOL QrSet(WORD dt, WORD tm, LPCSTR text, BYTE flags)
{
    BYTE FAR *dr = GetDr(dt, TRUE), FAR *q, FAR *at;
    WORD len = text ? lstrlen(text) : 0, cb;
    DRH FAR *h;
    if (!dr)
        return FALSE;
    h = (DRH FAR *)dr;
    if (len > 80)
        len = 80;
    flags &= QR_ALARM | QR_SPECIAL;
    q = QrFind(dr, tm);
    if (q) {
        WORD n = q[0];
        MemCopy(q, q + n, (WORD)(TQR(dr) + h->cbTqr - (q + n)));
        h->cbTqr -= n;
    }
    if (len || flags) {
        cb = 5 + len;
        if (h->cbTqr + cb > CBTQRMAX)
            return FALSE;
        at = QrNextAfter(dr, tm);
        if (!at)
            at = TQR(dr) + h->cbTqr;
        MemCopy(at + cb, at, (WORD)(TQR(dr) + h->cbTqr - at));
        at[0] = (BYTE)cb;
        at[1] = flags;
        *(WORD FAR *)(at + 2) = tm;
        MemCopy(at + 4, text, len);
        at[4 + len] = 0;
        h->cbTqr += cb;
    }
    DrChanged(dt);
    RecountAlarms(dt);
    PruneDd(dt);
    return TRUE;
}

BYTE QrFlags(WORD dt, WORD tm)
{
    BYTE FAR *dr = GetDr(dt, FALSE), FAR *q;
    if (!dr)
        return 0;
    q = QrFind(dr, tm);
    return q ? q[1] : 0;
}

void QrText(WORD dt, WORD tm, LPSTR out, int cb)
{
    BYTE FAR *dr = GetDr(dt, FALSE), FAR *q;
    *out = 0;
    if (!dr || !(q = QrFind(dr, tm)))
        return;
    lstrcpyn(out, (LPCSTR)(q + 4), cb);
}

BOOL QrDelete(WORD dt, WORD tm)
{
    BYTE FAR *dr = GetDr(dt, FALSE);
    if (!dr || !QrFind(dr, tm))
        return FALSE;
    return QrSet(dt, tm, "", 0);
}

void NotesGet(WORD dt, LPSTR out, int cb)
{
    BYTE FAR *dr = GetDr(dt, FALSE);
    *out = 0;
    if (dr && ((DRH FAR *)dr)->cbNotes)
        lstrcpyn(out, (LPCSTR)(dr + sizeof(DRH)), cb);
}

/**
 * @brief A day's scratchpad text replaced (393 characters at most).
 */
void NotesSet(WORD dt, LPCSTR text)
{
    BYTE FAR *dr;
    DRH FAR *h;
    WORD len = lstrlen(text), cb;
    char old[CBNOTESMAX];
    NotesGet(dt, old, sizeof old);
    if (!lstrcmp(old, text))
        return;
    dr = GetDr(dt, len != 0);
    if (!dr)
        return;
    h = (DRH FAR *)dr;
    if (len > CBNOTESMAX - 1)
        len = CBNOTESMAX - 1;
    cb = len ? len + 1 : 0;
    MemCopy(dr + sizeof(DRH) + cb, dr + sizeof(DRH) + h->cbNotes, h->cbTqr);
    MemCopy(dr + sizeof(DRH), text, len);
    if (cb)
        dr[sizeof(DRH) + len] = 0;
    h->cbNotes = cb;
    DrChanged(dt);
    PruneDd(dt);
}

/* ---- the file ---- */

static void Defaults(void)
{
    vhdr.cMinEarlyRing = 0;
    vhdr.fSound = 1;
    vhdr.mdInterval = 2;
    vhdr.cMinInterval = 60;
    vhdr.fHour24 = vintl.iTime ? 1 : 0;
    vhdr.tmStart = 420;
}

void CalNew(void)
{
    CalFreeAll();
    Defaults();
    vfHour24 = vhdr.fHour24;
    vszFile[0] = 0;
    vfDirty = FALSE;
    vfReadOnly = FALSE;
}

/**
 * @brief A .CAL file read in whole (FALSE: not one, or unreadable).
 */
BOOL CalOpen(LPCSTR path)
{
    OFSTRUCT of;
    HFILE f = OpenFile(path, &of, OF_READ | OF_SHARE_DENY_WRITE);
    BYTE hdr[64];
    WORD i, cdd;
    if (f == HFILE_ERROR)
        f = OpenFile(path, &of, OF_READ);
    if (f == HFILE_ERROR)
        return FALSE;
    if (_lread(f, hdr, 64) != 64 || hdr[6] != 0xA2 || hdr[7] != 0xB5 || *(WORD *)(hdr + 8) > CDDMAX) {
        _lclose(f);
        return FALSE;
    }
    CalFreeAll();
    cdd = *(WORD *)(hdr + 8);
    vhdr.cMinEarlyRing = *(WORD *)(hdr + 0x0A);
    vhdr.fSound = *(WORD *)(hdr + 0x0C);
    vhdr.mdInterval = *(WORD *)(hdr + 0x0E);
    vhdr.cMinInterval = *(WORD *)(hdr + 0x10);
    vhdr.fHour24 = *(WORD *)(hdr + 0x12);
    vhdr.tmStart = *(WORD *)(hdr + 0x14);
    if (vhdr.cMinInterval != 15 && vhdr.cMinInterval != 30 && vhdr.cMinInterval != 60)
        vhdr.cMinInterval = 60;
    if (vhdr.tmStart > 1439)
        vhdr.tmStart = 420;
    if (cdd && _lread(f, vrgdd, cdd * sizeof(DD)) != cdd * sizeof(DD)) {
        _lclose(f);
        return FALSE;
    }
    vcdd = cdd;
    for (i = 0; i < vcdd; i++) {
        DD *d = &vrgdd[i];
        d->idr = IDRNIL;
        d->dlSave = 0xFFFE;
        vrghDr[i] = 0;
        if (d->dl != DLNIL) {
            DRH dh;
            BYTE FAR *dr;
            _llseek(f, (LONG)(d->dl & 0x7FFF) * CBK, 0);
            if (_lread(f, &dh, sizeof dh) != sizeof dh || dh.cbNotes > CBNOTESMAX || dh.cbTqr > CBTQRMAX)
                continue;
            vrghDr[i] = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT, CBDR);
            if (!vrghDr[i])
                continue;
            dr = (BYTE FAR *)GlobalLock(vrghDr[i]);
            dh.dt = d->dt;          /* (fDirty as the file has it) */
            MemCopy(dr, &dh, sizeof dh);
            _lread(f, dr + sizeof(DRH), dh.cbNotes + dh.cbTqr);
            GlobalUnlock(vrghDr[i]);
        }
    }
    _lclose(f);
    vfHour24 = vhdr.fHour24;
    lstrcpyn(vszFile, path, sizeof vszFile);
    vfDirty = FALSE;
    vfReadOnly = (of.nErrCode == 0 && OpenFile(path, &of, OF_READWRITE | OF_SHARE_DENY_WRITE) == HFILE_ERROR);
    return TRUE;
}

/** DOS's rename (INT 21h AH=56h): from and to as OEM names; 0 when done. */
static int DosRename(LPCSTR from, LPCSTR to)
{
    int r = 0;
    _asm {
        push ds
        push es
        push di
        lds dx, from
        les di, to
        mov ah, 56h
        int 21h
        jnc ok
        mov r, ax
    ok:
        pop di
        pop es
        pop ds
    }
    return r;
}

/**
 * @brief The file written: to a temporary file on the target's drive, then
 *        renamed over the target (the descriptors with their records' new
 *        blocks, idr FFFFh; days with nothing left dropped).
 */
BOOL CalSave(LPCSTR path)
{
    char tmp[144], oemTmp[144], oemPath[144];
    BYTE hdr[64];
    HFILE f;
    WORD i, obk;
    OFSTRUCT of;
    BYTE drive = (path[0] && path[1] == ':') ? (BYTE)((path[0] | 0x20)) : 0;
    /* (days with nothing left out first) */
    for (i = 0; i < vcdd;) {
        WORD dt = vrgdd[i].dt, n = vcdd;
        PruneDd(dt);
        if (vcdd == n)
            i++;
    }
    GetTempFileName((BYTE)(drive ? (drive | TF_FORCEDRIVE) : 0), "CAL", 0, tmp);
    f = _lcreat(tmp, 0);
    if (f == HFILE_ERROR)
        return FALSE;
    obk = 1 + (vcdd * 12 + 63) / 64;
    for (i = 0; i < vcdd; i++) {
        DRH FAR *h = vrghDr[i] ? (DRH FAR *)GlobalLock(vrghDr[i]) : NULL;
        vrgdd[i].idr = IDRNIL;
        vrgdd[i].dlSave = vrgdd[i].dl;  /* (the day's block before: Windows 3.1's) */
        if (h && (h->cbNotes || h->cbTqr)) {
            vrgdd[i].dl = obk;
            obk += (10 + h->cbNotes + h->cbTqr + 63) >> 6;
        } else
            vrgdd[i].dl = DLNIL;
        if (h)
            GlobalUnlock(vrghDr[i]);
    }
    MemSet(hdr, 0, 64);
    MemCopy(hdr, rgbMagic, 8);
    *(WORD *)(hdr + 0x08) = vcdd;
    *(WORD *)(hdr + 0x0A) = vhdr.cMinEarlyRing;
    *(WORD *)(hdr + 0x0C) = vhdr.fSound;
    *(WORD *)(hdr + 0x0E) = vhdr.mdInterval;
    *(WORD *)(hdr + 0x10) = vhdr.cMinInterval;
    *(WORD *)(hdr + 0x12) = vhdr.fHour24;
    *(WORD *)(hdr + 0x14) = vhdr.tmStart;
    if (_lwrite(f, (LPCSTR)hdr, 64) != 64)
        goto bad;
    if (vcdd && _lwrite(f, (LPCSTR)vrgdd, vcdd * sizeof(DD)) != vcdd * sizeof(DD))
        goto bad;
    for (i = 0; i < vcdd; i++) {
        BYTE FAR *dr;
        WORD cb, cbk;
        if (vrgdd[i].dl == DLNIL)
            continue;
        dr = (BYTE FAR *)GlobalLock(vrghDr[i]);
        ((DRH FAR *)dr)->wReserved = 0;
        cb = 10 + ((DRH FAR *)dr)->cbNotes + ((DRH FAR *)dr)->cbTqr;
        cbk = (cb + 63) & ~63u;
        /* (the record's block, the rest of the 2 KB buffer zero) */
        MemSet(dr + cb, 0, cbk - cb);
        _llseek(f, (LONG)vrgdd[i].dl * CBK, 0);
        if (_lwrite(f, (LPCSTR)dr, cbk) != cbk) {
            GlobalUnlock(vrghDr[i]);
            goto bad;
        }
        GlobalUnlock(vrghDr[i]);
    }
    _lclose(f);
    /* the new file in the target's place */
    AnsiToOem(tmp, oemTmp);
    AnsiToOem(path, oemPath);
    OpenFile(path, &of, OF_DELETE);
    if (DosRename(oemTmp, oemPath)) {
        char msg[300];
        lstrcpy(vszFile, tmp);
        (void)msg;
        MsgBox(vhwndMain, IDS_SAVENAME, MB_OK | MB_ICONEXCLAMATION, tmp);
    } else
        lstrcpyn(vszFile, path, sizeof vszFile);
    vfDirty = FALSE;
    vfReadOnly = FALSE;
    return TRUE;
bad:
    _lclose(f);
    OpenFile(tmp, &of, OF_DELETE);
    return FALSE;
}

/**
 * @brief Every date in dtFrom..dtTo taken out.
 */
void CalRemove(WORD dtFrom, WORD dtTo)
{
    BOOL f;
    int i = FindDd(dtFrom, &f);
    while (i < (int)vcdd && vrgdd[i].dt <= dtTo)
        DeleteDdAt(i);
    vfDirty = TRUE;
}
