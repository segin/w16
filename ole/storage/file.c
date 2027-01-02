/**
 * @file file.c
 * @brief What a compound file is on: a file of DOS's, somebody's ILockBytes, or
 *        memory that becomes a temporary file when it grows too large. And who
 *        has it open how, in locks at the end of 2 GB, where all programs with
 *        this library, Microsoft's too, look for them.
 *
 * A file handle is good in one task only. So each task that has a part of the
 * file gets its own, and every access takes the running task's.
 */
#include "stg.h"

#define MEMORY_MOST 0xF000uL            /* more of it goes to the disk */

/* the locks (section 4.2 of the specification) */
#define L_COMMIT    0x7FFFFF80uL        /* a byte, 16 for those who hold commits up */
#define L_PRIORITY  0x7FFFFF81uL
#define L_OPENING   0x7FFFFF92uL
#define L_SLOTS     0x7FFFFF93uL        /* four rows of 20: reads, writes, denies either */
#define ROW         20

/**
 * @brief Changes one of DOS's errors into a result.
 * @param e the error
 * @return STG_E_ with the error's number; E_ACCESS for 0 and -1
 */
HR dos_error(WORD e)
{
    if (!e || e == (WORD)-1)
        return E_ACCESS;
    return 0x80030000uL | e;
}

/**
 * @brief Finds the running task's way to the file. A task that has none gets a
 * file handle of its own, as handles are good in one task only.
 * @param f the file, not one in memory
 * @param out receives the way
 * @return OK, E_HANDLE when the task has not been given the ILockBytes,
 *         E_MEMORY, or DOS's error
 */
static HR use_get(struct file FAR *f, struct use FAR * FAR *out)
{
    struct use FAR *u;
    HTASK me = GetCurrentTask();
    OFSTRUCT of;
    for (u = f->uses; u; u = u->next)
        if (u->task == me) {
            *out = u;
            return OK;
        }
    if (f->kind != F_PATH)                  /* (an ILockBytes comes through file_here) */
        return E_HANDLE;
    u = (struct use FAR *)mem_get(sizeof *u);
    if (!u)
        return E_MEMORY;
    u->task = me;
    u->h = OpenFile(f->path, &of, f->how);
    if (u->h == HFILE_ERROR) {
        mem_free(u);
        return dos_error(of.nErrCode);
    }
    u->next = f->uses;
    f->uses = u;
    *out = u;
    return OK;
}

/**
 * @brief Forgets the ways of tasks that have ended. Their handles went with
 * them.
 * @param f the file
 */
static void prune(struct file FAR *f)
{
    struct use FAR * FAR *p, FAR *u;
    for (p = &f->uses; (u = *p) != 0; )
        if (!IsTask(u->task)) {
            *p = u->next;
            mem_free(u);
        } else
            p = &u->next;
}

/**
 * @brief Lets the running task use the file, too. Called when it gets an object
 * from another task.
 * @param f the file
 * @param lb the task's own pointer to the ILockBytes the file is on, counted
 *         here; not looked at for other files
 * @return OK, E_MEMORY, or DOS's error
 */
HR file_here(struct file FAR *f, LB FAR *lb)
{
    struct use FAR *u;
    HTASK me = GetCurrentTask();
    prune(f);
    if (f->kind != F_LB)
        return f->kind == F_PATH ? use_get(f, &u) : OK;
    for (u = f->uses; u; u = u->next)
        if (u->task == me)
            return OK;
    u = (struct use FAR *)mem_get(sizeof *u);
    if (!u)
        return E_MEMORY;
    u->task = me;
    u->h = HFILE_ERROR;
    u->lb = lb;
    lb->v->AddRef(lb);
    u->next = f->uses;
    f->uses = u;
    return OK;
}

/**
 * @brief The running task's pointer to the ILockBytes a file is on.
 * @param f the file
 * @return the ILockBytes, not counted for the caller, or 0 when it is on none
 */
LB FAR *file_lock_bytes(struct file FAR *f)
{
    struct use FAR *u;
    return f->kind == F_LB && !BAD(use_get(f, &u)) ? u->lb : (LB FAR *)0;
}

/* ---- as cfb.c wants it ---- */

/**
 * @brief Gives a file in memory more room. When it grows too large for memory,
 * it becomes a temporary file on the disk.
 * @param f the file
 * @param n the bytes it must have room for
 * @return OK, E_FULL, E_MEMORY, or DOS's error
 */
static HR memory_size(struct file FAR *f, u32 n)
{
    u8 FAR *p;
    struct use FAR *u;
    OFSTRUCT of;
    char path[144];
    HFILE h;
    if (n <= f->max)
        return OK;
    if (n <= MEMORY_MOST) {
        u32 max = f->max * 2 > n ? f->max * 2 : n;
        if (max > MEMORY_MOST)
            max = MEMORY_MOST;
        p = (u8 FAR *)mem_get(max);
        if (p) {
            fcopy(p, f->mem, (unsigned)f->len);
            mem_free(f->mem);
            f->mem = p;
            f->max = max;
            return OK;
        }
    }
    if (!GetTempFileName(0, "DFT", 0, path))
        return E_FULL;
    h = OpenFile(path, &of, OF_READWRITE | OF_SHARE_DENY_NONE);
    if (h == HFILE_ERROR)
        return dos_error(of.nErrCode);
    u = (struct use FAR *)mem_get(sizeof *u);
    if (!u || (f->len && _lwrite(h, (LPCSTR)f->mem, (UINT)f->len) != (UINT)f->len)) {
        mem_free(u);
        _lclose(h);
        OpenFile(path, &of, OF_DELETE);
        return u ? E_FULL : E_MEMORY;
    }
    mem_free(f->mem);
    f->mem = 0;
    f->kind = F_PATH;
    f->io.grows = 1;
    f->temp = 1;
    f->how = OF_READWRITE | OF_SHARE_DENY_NONE;
    lstrcpy(f->path, path);
    u->task = GetCurrentTask();
    u->h = h;
    f->uses = u;
    return OK;
}

/**
 * @brief The io's read, for all three kinds of files.
 * @param o the file
 * @param at the place in it
 * @param buf receives the bytes
 * @param n how many are wanted
 * @param got receives how many there were
 * @return OK, also at the end, or an error
 */
static HR f_read(struct io FAR *o, u32 at, void FAR *buf, u32 n, u32 FAR *got)
{
    struct file FAR *f = (struct file FAR *)o;
    struct use FAR *u;
    UINT k;
    HR h;
    *got = 0;
    if (f->kind == F_MEMORY) {
        if (at < f->len) {
            if (n > f->len - at)
                n = f->len - at;
            fcopy(buf, f->mem + (unsigned)at, (unsigned)n);
            *got = n;
        }
        return OK;
    }
    h = use_get(f, &u);
    if (BAD(h))
        return h;
    if (f->kind == F_LB)
        return u->lb->v->ReadAt(u->lb, at, 0, buf, n, got);
    if (_llseek(u->h, (LONG)at, 0) != (LONG)at)
        return E_READFAULT;
    k = _lread(u->h, buf, (UINT)n);
    if (k == (UINT)HFILE_ERROR)
        return E_READFAULT;
    *got = k;
    return OK;
}

/**
 * @brief The io's write, for all three kinds of files. In memory there must be
 * room already.
 * @param o the file
 * @param at the place in it
 * @param buf the bytes
 * @param n how many
 * @return OK, E_FULL, E_WRITEFAULT, or another error
 */
static HR f_write(struct io FAR *o, u32 at, const void FAR *buf, u32 n)
{
    struct file FAR *f = (struct file FAR *)o;
    struct use FAR *u;
    UINT k;
    u32 got = 0;
    HR h;
    if (f->kind == F_MEMORY) {
        fcopy(f->mem + (unsigned)at, buf, (unsigned)n);
        return OK;
    }
    h = use_get(f, &u);
    if (BAD(h))
        return h;
    if (f->kind == F_LB) {
        h = u->lb->v->WriteAt(u->lb, at, 0, buf, n, &got);
        return BAD(h) ? h : got == n ? OK : E_FULL;
    }
    if (_llseek(u->h, (LONG)at, 0) != (LONG)at)
        return E_WRITEFAULT;
    k = _lwrite(u->h, (LPCSTR)buf, (UINT)n);
    return k == (UINT)n ? OK : k == (UINT)HFILE_ERROR ? E_WRITEFAULT : E_FULL;
}

/**
 * @brief The io's size. For an ILockBytes it is found out here as well whether
 * it can be locked.
 * @param o the file
 * @param size receives its length
 * @return OK or an error
 */
static HR f_size(struct io FAR *o, u32 FAR *size)
{
    struct file FAR *f = (struct file FAR *)o;
    struct use FAR *u;
    STAT st;
    HR h;
    *size = f->len;
    if (f->kind == F_MEMORY)
        return OK;
    h = use_get(f, &u);
    if (BAD(h))
        return h;
    if (f->kind == F_LB) {
        h = u->lb->v->Stat(u->lb, &st, 1);
        if (!BAD(h)) {
            *size = st.size;
            f->locks = (st.locks & 4) != 0;
        }
        return h;
    }
    *size = (u32)_llseek(u->h, 0, 2);
    return *size == 0xFFFFFFFFuL ? E_READFAULT : OK;
}

/**
 * @brief The io's resize: makes the file longer or shorter.
 * @param o the file
 * @param n the length it is to have
 * @return OK, E_FULL when the disk is, or another error
 */
static HR f_resize(struct io FAR *o, u32 n)
{
    struct file FAR *f = (struct file FAR *)o;
    struct use FAR *u;
    u32 now;
    HR h;
    if (f->kind == F_MEMORY) {
        h = memory_size(f, n);
        if (BAD(h))
            return h;
        if (f->kind == F_MEMORY) {
            f->len = n;
            return OK;
        }
    }
    h = use_get(f, &u);
    if (BAD(h))
        return h;
    if (f->kind == F_LB)
        return u->lb->v->SetSize(u->lb, n, 0);
    if (_llseek(u->h, (LONG)n, 0) != (LONG)n || _lwrite(u->h, "", 0) == (UINT)HFILE_ERROR)
        return E_WRITEFAULT;
    /* (a full disk: DOS makes it as long as it can, and says nothing) */
    now = (u32)_llseek(u->h, 0, 2);
    return now == n ? OK : E_FULL;
}

/**
 * @brief The io's flush: has what DOS or the ILockBytes keeps in memory
 * written. Temporary files need none.
 * @param o the file
 * @return OK or an error
 */
static HR f_flush(struct io FAR *o)
{
    struct file FAR *f = (struct file FAR *)o;
    struct use FAR *u;
    HR h;
    if (f->kind == F_MEMORY || f->temp)
        return OK;
    h = use_get(f, &u);
    if (BAD(h))
        return h;
    if (f->kind == F_LB)
        return u->lb->v->Flush(u->lb);
    dos_commit((WORD)u->h);                 /* (a DOS without it: nothing to be done) */
    return OK;
}

/**
 * @brief Makes a file's structure, with nothing opened yet.
 * @param kind F_MEMORY, F_PATH or F_LB
 * @return the structure, or 0 when there is no memory
 */
static struct file FAR *file_new(int kind)
{
    struct file FAR *f = (struct file FAR *)mem_get(sizeof *f);
    if (f) {
        f->io.read = f_read;
        f->io.write = f_write;
        f->io.resize = f_resize;
        f->io.size = f_size;
        f->io.flush = f_flush;
        f->kind = (u8)kind;
        f->io.grows = kind == F_PATH;
        f->slot = f->prio = -1;
    }
    return f;
}

/**
 * @brief Makes an empty file in memory.
 * @param out receives the file, or 0
 * @return OK or E_MEMORY
 */
HR file_memory(struct file FAR * FAR *out)
{
    struct file FAR *f = file_new(F_MEMORY);
    if (f) {
        f->max = 4096;
        f->mem = (u8 FAR *)mem_get(f->max);
        if (!f->mem) {
            mem_free(f);
            f = 0;
        }
    }
    *out = f;
    return f ? OK : E_MEMORY;
}

/**
 * @brief Makes a file of somebody's ILockBytes.
 * @param lb the ILockBytes, counted here
 * @param out receives the file
 * @return OK, E_MEMORY, or the ILockBytes' error
 */
HR file_lb(LB FAR *lb, struct file FAR * FAR *out)
{
    struct file FAR *f = file_new(F_LB);
    u32 n;
    HR h;
    if (!f)
        return E_MEMORY;
    h = file_here(f, lb);
    if (!BAD(h)) {
        f->uses->first = 1;
        h = f_size(&f->io, &n);
    }
    if (BAD(h)) {
        file_close(f);
        return h;
    }
    *out = f;
    return OK;
}

/**
 * @brief Tells how DOS is to open a file. What others may do is left to the
 * library's locks, but for a reader who wants no writers.
 * @param mode how the compound file is opened, STGM_
 * @return OpenFile's flags
 */
static WORD open_flags(u32 mode)
{
    WORD how = mode & M_ACCESS ? OF_READWRITE : OF_READ;
    return how | (how == OF_READ && (mode & M_SHARE) == M_DENYWRITE ? OF_SHARE_DENY_WRITE : OF_SHARE_DENY_NONE);
}

/**
 * @brief Opens a file of DOS's for a compound file.
 * @param name its name; without a path it is looked for as OpenFile does, but
 *         when it is to be made in the current directory only
 * @param mode how the compound file is opened, STGM_
 * @param create 1 to make the file when it is not there, else 0
 * @param out receives the file
 * @return OK, E_EXISTS with the file open when create was 1 and it was there
 *         already, E_NAME for a device, E_MEMORY, or DOS's error
 */
HR file_open(const char FAR *name, u32 mode, int create, struct file FAR * FAR *out)
{
    struct file FAR *f = file_new(F_PATH);
    struct use FAR *u;
    const char FAR *s;
    OFSTRUCT of;
    char here[148];
    HFILE h;
    int path = 0;
    if (!f)
        return E_MEMORY;
    f->locks = 1;
    f->how = open_flags(mode);
    /* a name alone is looked for along the PATH, but not when it is to be made */
    for (s = name; *s; s = AnsiNext(s))
        path |= *s == '\\' || *s == '/' || *s == ':';
    if (create && !path && lstrlen(name) < 140) {
        lstrcpy(here, ".\\");
        lstrcat(here, name);
        name = here;
    }
    if (!create && !(mode & (M_ACCESS | M_PRIORITY)) && (mode & M_SHARE) == M_EXCLUSIVE) {
        h = OpenFile(name, &of, OF_READ | OF_SHARE_EXCLUSIVE);      /* nobody else has it? */
        if (h == HFILE_ERROR) {
            mem_free(f);
            return of.nErrCode ? dos_error(of.nErrCode) : E_SHARE;
        }
        _lclose(h);
    }
    h = OpenFile(name, &of, f->how);
    if (h == HFILE_ERROR && create && of.nErrCode == 2) {
        h = OpenFile(name, &of, OF_CREATE | OF_READWRITE);
        if (h != HFILE_ERROR) {
            _lclose(h);
            OemToAnsi((LPCSTR)of.szPathName, f->path);
            h = OpenFile(f->path, &of, f->how);
            create = 2;
        }
    }
    if (h == HFILE_ERROR) {
        mem_free(f);
        return dos_error(of.nErrCode);
    }
    OemToAnsi((LPCSTR)of.szPathName, f->path);
    u = (struct use FAR *)mem_get(sizeof *u);
    if (!u || dos_isdevice((WORD)h)) {
        mem_free(f);
        mem_free(u);
        _lclose(h);
        return u ? E_NAME : E_MEMORY;
    }
    u->task = GetCurrentTask();
    u->h = h;
    u->first = 1;
    f->uses = u;
    *out = f;
    return create == 1 ? E_EXISTS : OK;
}

/**
 * @brief Makes a file with a temporary name.
 * @param mode how the compound file is opened, STGM_
 * @param out receives the file
 * @return OK, E_ACCESS when there is no name to be had, or file_open's error
 */
HR file_temp(u32 mode, struct file FAR * FAR *out)
{
    char path[144];
    HR h;
    if (!GetTempFileName(0, "DFT", 0, path))
        return E_ACCESS;
    h = file_open(path, mode, 1, out);
    return h == E_EXISTS ? OK : h;
}

/**
 * @brief The running task does not use the file any more: its handle is closed,
 * or its ILockBytes released.
 * @param f the file
 */
void file_gone(struct file FAR *f)
{
    struct use FAR * FAR *p, FAR *u;
    HTASK me = GetCurrentTask();
    for (p = &f->uses; (u = *p) != 0; p = &u->next)
        if (u->task == me) {
            *p = u->next;
            if (f->kind == F_LB)
                u->lb->v->Release(u->lb);
            else
                _lclose(u->h);
            mem_free(u);
            return;
        }
}

/**
 * @brief Counts the references the running task has to objects in the file.
 * Without any it does not use the file any more, and its way to it is given up
 * at once: a task that ends says nothing, and the next one can have the same
 * task handle, but not the file handle. The way of the one who opened the file
 * stays, as the locks are on it.
 * @param f the file
 * @param n how many references more, or less when negative; 0 only looks
 *         whether there are any
 */
void file_ref(struct file FAR *f, int n)
{
    struct use FAR *u;
    HTASK me = GetCurrentTask();
    for (u = f->uses; u; u = u->next)
        if (u->task == me) {
            u->refs += n;
            if (u->refs <= 0 && !u->first)
                file_gone(f);
            return;
        }
}

/**
 * @brief Locks bytes of the file, or unlocks them.
 * @param f the file
 * @param at the place of the first
 * @param n how many
 * @param on 1 to lock, 0 to unlock
 * @return OK, E_NOSHARE when there is no SHARE, E_LOCKED or another error when
 *         somebody else has them
 */
static HR lock(struct file FAR *f, u32 at, u32 n, int on)
{
    struct use FAR *u;
    WORD e;
    HR h = use_get(f, &u);
    if (BAD(h))
        return h;
    if (f->kind == F_LB)
        return on ? u->lb->v->LockRegion(u->lb, at, 0, n, 0, 4) : u->lb->v->UnlockRegion(u->lb, at, 0, n, 0, 4);
    e = dos_lock((WORD)!on, (WORD)u->h, at, n);
    return !e ? OK : e == 1 ? E_NOSHARE : dos_error(e);
}

/**
 * @brief Finds an opener its place among the others who have the file open:
 * nobody may have what it denies, nor deny what it wants. Its place is noted in
 * locks until file_close.
 * @param f the file
 * @param mode how the compound file is opened, STGM_
 * @return OK, E_LOCKED when it cannot be, E_TOOMANY when there are 20 already,
 *         or another error
 */
HR file_access(struct file FAR *f, u32 mode)
{
    u32 share = mode & M_SHARE, a = mode & M_ACCESS;
    int i, k, need = 0, test = 0;
    HR h;
    if (!f->locks)
        return OK;
    if (mode & M_PRIORITY) {
        h = lock(f, L_COMMIT, 1, 1);
        if (BAD(h))
            return h;
        for (i = 0; i < 16; i++) {
            h = lock(f, L_PRIORITY + i, 1, 1);
            if (!BAD(h)) {
                f->prio = i;
                break;
            }
        }
        lock(f, L_COMMIT, 1, 0);
        return f->prio >= 0 ? OK : E_TOOMANY;
    }
    if (a != M_WRITE) need |= 1;
    if (a) need |= 2;
    if (share == M_EXCLUSIVE || share == M_DENYREAD) need |= 4;
    if (share == M_EXCLUSIVE || share == M_DENYWRITE) need |= 8;
    if (f->kind == F_PATH && need == (1 | 8))
        return OK;                          /* (DOS sees to it) */
    test = (need & 4 ? 1 : 0) | (need & 8 ? 2 : 0) | (need & 1 ? 4 : 0) | (need & 2 ? 8 : 0);
    h = lock(f, L_OPENING, 1, 1);
    if (BAD(h))
        return h;
    for (k = 0; k < 4 && !BAD(h); k++)
        if (test >> k & 1) {
            h = lock(f, L_SLOTS + k * ROW, ROW, 1);
            if (!BAD(h))
                lock(f, L_SLOTS + k * ROW, ROW, 0);
        }
    if (!BAD(h)) {
        h = E_TOOMANY;
        for (i = 0; i < ROW; i++) {
            for (k = 0; k < 4; k++)
                if (BAD(lock(f, L_SLOTS + k * ROW + i, 1, 1)))
                    break;
            if (k == 4) {
                for (k = 0; k < 4; k++)
                    if (!(need >> k & 1))
                        lock(f, L_SLOTS + k * ROW + i, 1, 0);
                f->slot = i;
                f->held = (u8)need;
                h = OK;
                break;
            }
            while (k--)
                lock(f, L_SLOTS + k * ROW + i, 1, 0);
        }
    }
    lock(f, L_OPENING, 1, 0);
    return h;
}

/**
 * @brief Keeps others from beginning to read with priority while a commit
 * writes. It cannot be had while somebody does.
 * @param f the file
 * @param on 1 before the commit, 0 after it
 * @return OK or the error of locking
 */
HR file_commit_lock(struct file FAR *f, int on)
{
    return f->locks ? lock(f, L_COMMIT, 17, on) : OK;
}

/**
 * @brief Closes a file for all tasks, gives its locks back, and deletes it when
 * it is a temporary one.
 * @param f the file, not usable afterwards, or 0
 */
void file_close(struct file FAR *f)
{
    struct use FAR *u;
    OFSTRUCT of;
    int k;
    if (!f)
        return;
    if (f->prio >= 0)
        lock(f, L_PRIORITY + f->prio, 1, 0);
    if (f->slot >= 0)
        for (k = 0; k < 4; k++)
            if (f->held >> k & 1)
                lock(f, L_SLOTS + k * ROW + f->slot, 1, 0);
    file_gone(f);
    while ((u = f->uses) != 0) {            /* (others' handles go with them) */
        f->uses = u->next;
        mem_free(u);
    }
    if (f->kind == F_PATH && f->temp)
        OpenFile(f->path, &of, OF_DELETE);
    mem_free(f->mem);
    mem_free(f);
}

/**
 * @brief Copies a whole file into another, which has the same length
 * afterwards.
 * @param from the one
 * @param to the other
 * @return OK, E_MEMORY, or the error of reading or writing
 */
HR file_copy(struct file FAR *from, struct file FAR *to)
{
    u32 n, at, k, got;
    void FAR *b;
    HR h = from->io.size(&from->io, &n);
    if (BAD(h))
        return h;
    b = mem_get(0x4000);
    if (!b)
        return E_MEMORY;
    h = to->io.resize(&to->io, n);
    for (at = 0; at < n && !BAD(h); at += k) {
        k = n - at < 0x4000 ? n - at : 0x4000;
        h = from->io.read(&from->io, at, b, k, &got);
        if (!BAD(h) && got != k)
            h = E_READFAULT;
        if (!BAD(h))
            h = to->io.write(&to->io, at, b, k);
    }
    mem_free(b);
    return h;
}
