/*
 * thunk.c - 16-bit <-> 32-bit transition support for w16's WIN32S16.DLL:
 *   1. Dynamic 16-bit stack-alias management so 32-bit -> 16-bit calls run
 *      on a 16-bit alias of the Win32 stack (observed in ARCHITECTURE.md
 *      12.20: GDI/USER/KERNEL ran on a 16-bit alias of the Win32 stack).
 *   2. 32-bit -> W32S.386 PM API dispatch (forwarding all 32-bit registers
 *      and EFLAGS between flat Win32 code and W32S.386's 16-bit PM API).
 *   3. 32-bit -> 16-bit Windows API dispatch (reading W32S_CALL16 from flat
 *      memory, invoking the 16-bit target on the Win32 stack alias, and
 *      returning DX:AX and ES).
 *   4. 16-bit -> 32-bit calls and dynamic 16-bit callback thunks (WndProc,
 *      DlgProc, EnumProc, etc.), allocated in dynamically linked chunks with
 *      no fixed cap.
 *
 * UNVERIFIED: Microsoft's internal thunk-table layout and binary calling
 * convention between W32SKRNL / USER32 / GDI32 and WIN32S16.DLL have not
 * been observed; a trace of W32SKRNL's calls into WIN32S16 would settle it.
 * The mechanism below implements the observed stack-alias and VxD-forwarding
 * behaviour with a clean, self-contained descriptor interface for w16's own
 * Win32s components.
 */
#include "win32s16.h"

/* ---- 16-bit alias of the Win32 stack (zero-one-infinity linked list) ---- */

typedef struct STK16_NODE {
    struct STK16_NODE FAR *next;
    HGLOBAL self_hnd;
    WORD    sel;                        /* 16-bit RW data selector */
    DWORD   base;                       /* linear base of 64 KB alias window */
    WORD    ref;                        /* active nesting count on this window */
    WORD    owner;                      /* the task that made it */
} STK16_NODE;

static STK16_NODE FAR *stk16_top;

/* Each Win32 task's own state for 16->32 calls made when SS is not already
 * a Win32 stack alias: the Win32 stack to start on and the TIB's selector
 * (FS). They were one for all tasks: a second Win32 program started on the
 * first's stack (where the first's W32S_RunProcess frame lives) and the
 * first faulted when it went on (W32UT's [W32UT] two=1; Photoshop 4.0.1
 * started twice). Each task has its own 64 KB entry stack, from tt_pool
 * when an ended task left one. */
#define TT_MAX 32
static struct { WORD task; WORD fs; DWORD esp32; DWORD stk_top; } tt[TT_MAX];
static DWORD tt_pool[TT_MAX];
static WORD tt_npool;

/** @brief The task's slot (make: one made for it). @param task the task
 *  @param make make one if none @return its index (-1: none) */
static int tt_find(WORD task, BOOL make)
{
    int i, free_i = -1;
    for (i = 0; i < TT_MAX; i++) {
        if (tt[i].task == task)
            return i;
        if (!tt[i].task && free_i < 0)
            free_i = i;
    }
    if (make && free_i >= 0) {
        tt[free_i].task = task;
        tt[free_i].fs = 0;
        tt[free_i].esp32 = 0;
        tt[free_i].stk_top = 0;
    }
    return make ? free_i : -1;
}

/** @brief The Win32 stack a 16->32 call of the current task starts on.
 *  @return its top (the session's boot stack outside a Win32 task) */
static DWORD thread_esp(void)
{
    int i = tt_find(GetCurrentTask(), FALSE);
    return i >= 0 && tt[i].esp32 ? tt[i].esp32 : g_info.boot_stk_w32;
}

/** @brief The current task's TIB selector (FS). @return it (0: none) */
static WORD thread_fs(void)
{
    int i = tt_find(GetCurrentTask(), FALSE);
    return i >= 0 ? tt[i].fs : 0;
}

/**
 * @brief A Win32 task's start: its own entry stack (W32S_Init and
 *        W32S_RunProcess run on it).
 * @return TRUE if it has one
 */
BOOL thunk_task_start(void)
{
    int i = tt_find(GetCurrentTask(), TRUE);
    DWORD lin;
    if (i < 0)
        return FALSE;
    if (!tt[i].stk_top) {
        if (tt_npool)
            tt[i].stk_top = tt_pool[--tt_npool];
        else {
            lin = vxd_alloc16(0, 0x10000UL, W32S_MEM_RESERVE | W32S_MEM_COMMIT, W32S_PAGE_READWRITE);
            if (!lin)
                return FALSE;
            tt[i].stk_top = W32S_LIN_TO_W32(lin + 0x10000UL);
        }
    }
    tt[i].esp32 = tt[i].stk_top;
    return TRUE;
}

/**
 * @brief A Win32 task's end: its slot freed, its entry stack kept for the
 *        next task.
 * @param task the task
 */
void thunk_task_end(WORD task)
{
    int i = tt_find(task, FALSE);
    if (i < 0)
        return;
    if (tt[i].stk_top && tt_npool < TT_MAX)
        tt_pool[tt_npool++] = tt[i].stk_top;
    tt[i].task = 0;
}

static void make_data16_desc(BYTE FAR *d, DWORD base, WORD limit)
{
    BYTE dpl = (BYTE)((w32s_cur_cs() & 3u) << 5);
    d[0] = (BYTE)(limit & 0xFFu);
    d[1] = (BYTE)((limit >> 8) & 0xFFu);
    d[2] = (BYTE)(base & 0xFFu);
    d[3] = (BYTE)((base >> 8) & 0xFFu);
    d[4] = (BYTE)((base >> 16) & 0xFFu);
    d[5] = (BYTE)(0x80u | dpl | 0x12u); /* P=1, DPL=cpl, S=1, RW data */
    d[6] = 0x00;                        /* G=0, B=0 (16-bit), limit[19:16]=0 */
    d[7] = (BYTE)((base >> 24) & 0xFFu);
}

/*
 * Acquire or reuse a 16-bit data selector aliasing the Win32 stack at
 * `win32_esp` (which points to the 36-byte W32S_REGS frame pushed by
 * thunk32_vxd / thunk32_api16). Sets `*out_sp` to the 16-bit offset of
 * `win32_esp` within the alias selector.
 *
 * Called by entry.asm on boot_stk16 (non-reentrant brief critical section).
 */
WORD __cdecl __far w32s_stk16_enter(DWORD win32_esp, WORD FAR *out_sp)
{
    DWORD lin = W32S_W32_TO_LIN(win32_esp);
    STK16_NODE FAR *n;
    HGLOBAL nh;
    WORD sel;
    DWORD base;
    BYTE desc[8];

    /* Reuse the active alias if it provides at least 8 KB of downward 16-bit
     * stack headroom below `lin` and covers the 36-byte register frame above it. */
    for (n = stk16_top; n; n = n->next) {
        /* (the task's own only: another's, over a stack next to this one,
           went with that task, and this one had no stack any more) */
        if (n->owner == GetCurrentTask() && lin >= n->base + 0x2000UL && lin <= n->base + 0xFFD0UL) {
            n->ref++;
            *out_sp = (WORD)(lin - n->base);
            return n->sel;
        }
    }

    /* GMEM_SHARE: WIN32S16's, not the current task's. A task's memory is
       freed when it ends; an ExitProcess (which does not come back through
       w32s_stk16_leave) left its nodes in the list, and the next Win32
       task to walk it faulted (Photoshop 4.0.1 started twice: the second,
       which ends at once, took the first's stack alias with it) */
    nh = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT | GMEM_SHARE, sizeof(STK16_NODE));
    if (!nh)
        return 0;
    n = (STK16_NODE FAR *)GlobalLock(nh);
    if (!n) {
        GlobalFree(nh);
        return 0;
    }

    sel = AllocSelector(w32s_cur_ds());
    if (!sel) {
        GlobalUnlock(nh);
        GlobalFree(nh);
        return 0;
    }

    /* Place `lin` near 0xE000 inside the 64 KB alias: 56 KB downward room
     * for 16-bit calls and 8 KB upward visibility for the saved frame. */
    base = (lin > 0xE000UL) ? ((lin - 0xE000UL) & ~0x0FUL) : 0UL;
    make_data16_desc(desc, base, 0xFFFFu);
    if (!w32s_dpmi_set_desc(sel, desc)) {
        SetSelectorBase(sel, base);
        SetSelectorLimit(sel, 0xFFFFUL);
        K_SELECTORACCESSRIGHTS(sel, 1, 0x0012u);
    }

    n->self_hnd = nh;
    n->sel      = sel;
    n->base     = base;
    n->ref      = 1u;
    n->owner    = GetCurrentTask();
    n->next     = stk16_top;
    stk16_top   = n;

    *out_sp = (WORD)(lin - base);
    return sel;
}

/* Release one reference to a 16-bit Win32-stack alias; free when unused. */
void __cdecl __far w32s_stk16_leave(WORD sel)
{
    STK16_NODE FAR *n, FAR *prev = NULL;
    for (n = stk16_top; n; prev = n, n = n->next) {
        if ((n->sel | 3u) == (sel | 3u)) {
            if (n->ref > 1u) {
                n->ref--;
                return;
            }
            if (prev)
                prev->next = n->next;
            else
                stk16_top = n->next;
            FreeSelector(n->sel);
            {
                HGLOBAL nh = n->self_hnd;
                GlobalUnlock(nh);
                GlobalFree(nh);
            }
            return;
        }
    }
}

/**
 * @brief A task's stack aliases dropped: it ended inside a call (KERNEL
 *        closed it after a fault), its leaves never to come. Without this
 *        the next Win32 program faulted at its first callback (W32UT's
 *        [W32UT] gp=1). The alias the task runs on now is left alone.
 * @param task the task
 */
void __far w32s_stk16_purge(WORD task)
{
    STK16_NODE FAR *n = stk16_top, FAR *prev = NULL, FAR *next;
    WORD ss = w32s_cur_ss();
    while (n) {
        next = n->next;
        if (n->owner == task) {
            if (prev)
                prev->next = next;
            else
                stk16_top = next;
            if ((n->sel | 3u) != (ss | 3u)) {
                HGLOBAL nh = n->self_hnd;
                FreeSelector(n->sel);
                GlobalUnlock(nh);
                GlobalFree(nh);
            }
        } else {
            prev = n;
        }
        n = next;
    }
    thunk_task_end(task);
}

/* ---- 32-bit -> 16-bit dispatchers (called on the Win32 stack alias) ---- */

/* Forward a 32-bit caller's W32S.386 PM API request (all 32-bit registers
 * and EFLAGS in `*frame`) directly to W32S.386's 16-bit PM API entry. */
void __cdecl __far w32s_vxd_dispatch(W32S_REGS FAR *frame)
{
    if (!frame)
        return;
    w32s_call_vxd(frame);
}

/*
 * Generic 32-bit -> 16-bit Windows API thunk dispatcher.
 * `frame->edx` holds the Win32 flat address of a W32S_CALL16 descriptor.
 */
void __cdecl __far w32s_api16_dispatch(W32S_REGS FAR *frame)
{
    DWORD req_addr;
    W32S_CALL16 hdr;
    WORD sargs[32];
    HGLOBAL hargs = 0;
    WORD FAR *args = sargs;
    WORD out_es = 0;
    DWORD res;

    if (!frame || !w32s_flat_ds) {
        if (frame) {
            frame->eax = 0;
            frame->eflags |= 1UL;
        }
        return;
    }

    req_addr = frame->edx;
    w32s_flat_read(w32s_flat_ds, req_addr, &hdr, 16u);
    if (!hdr.target16) {
        frame->eax = 0;
        frame->eflags |= 1UL;
        return;
    }

    if (hdr.nwords > 0x4000u) {
        frame->eax = 0;
        frame->eflags |= 1UL;
        return;
    }

    if (hdr.nwords > 0u) {
        DWORD abytes = (DWORD)hdr.nwords << 1;
        if (hdr.nwords > 32u) {
            hargs = GlobalAlloc(GMEM_MOVEABLE, abytes);
            if (!hargs) {
                frame->eax = 0;
                frame->eflags |= 1UL;
                return;
            }
            args = (WORD FAR *)GlobalLock(hargs);
            if (!args) {
                GlobalFree(hargs);
                frame->eax = 0;
                frame->eflags |= 1UL;
                return;
            }
        }
        w32s_flat_read(w32s_flat_ds, req_addr + 16UL, args, (WORD)abytes);
    }

    res = w32s_invoke16_asm(hdr.target16, args, hdr.nwords, hdr.flags, &out_es);

    if (hargs) {
        GlobalUnlock(hargs);
        GlobalFree(hargs);
    }

    hdr.result = res;
    hdr.out_es = out_es;
    w32s_flat_write(w32s_flat_ds, req_addr + 8UL, &hdr.result, 6u);
    frame->eax = res;
    frame->eflags &= ~1UL;
}

/* ---- 16-bit -> 32-bit dynamic callback thunks (linked chunks, no cap) ---- */

#define CB16_STUB_SIZE  16u
#define CB16_PER_CHUNK  32u

typedef struct CB16_SLOT {
    BYTE  in_use;
    BYTE  pad;
    WORD  nwords16;                     /* 16-bit argument words (Pascal unwind) */
    WORD  mode;                         /* W32S_CB_WNDPROC or W32S_CB_WORDS */
    WORD  teb_fs;                       /* optional FS selector (0 = current) */
    DWORD target32;                     /* Win32 target procedure address */
    DWORD data32;                       /* W32S_CB_*_DATA: the first argument */
} CB16_SLOT;

/* the data of the next stub thunk_cb16_alloc makes (op_cb16) */
DWORD cb16_next_data;

typedef struct CB16_CHUNK {
    BYTE stubs[CB16_PER_CHUNK * CB16_STUB_SIZE]; /* executable code at offset 0 */
    struct CB16_CHUNK FAR *next;
    HGLOBAL self_hnd;
    WORD    code_sel;                   /* AllocDStoCSAlias of this chunk */
    WORD    used;
    CB16_SLOT slots[CB16_PER_CHUNK];
} CB16_CHUNK;

static CB16_CHUNK FAR *cb16_head;

/*
 * Allocate a 16-bit FARPROC thunk that forwards calls to the 32-bit Win32
 * procedure `target32`. `nwords16` is the number of 16-bit argument words
 * popped on Pascal return; `mode` selects argument marshalling.
 */
FARPROC thunk_cb16_alloc(DWORD target32, WORD nwords16, WORD mode, WORD teb_fs)
{
    CB16_CHUNK FAR *ch;
    WORD i;
    BYTE FAR *code;
    void FAR *common_fn = (void FAR *)w32s_cb16_common;
    void FAR *slot_ptr;
    WORD common_off = OFFSETOF(common_fn);
    WORD common_cs  = SELECTOROF(common_fn);
    WORD slot_seg, slot_off;

    if (!target32)
        return NULL;

    for (ch = cb16_head; ch; ch = ch->next) {
        if (ch->used < CB16_PER_CHUNK)
            break;
    }
    if (!ch) {
        /* fixed: the code alias below is made once, and a moveable block
           can move under it (in 386 Enhanced mode a locked one too: its own
           selector follows, an alias does not) */
        /* GMEM_SHARE: WIN32S16's, as the stubs are every process's: a
           chunk made while another Win32 program was current was that
           task's memory, freed at its end with the stubs other programs
           had in it (Photoshop 4.0.1's document window's procedure: it
           faulted when W32UT ended) */
        HGLOBAL hh = GlobalAlloc(GMEM_FIXED | GMEM_ZEROINIT | GMEM_SHARE, sizeof(CB16_CHUNK));
        WORD csel;
        if (!hh)
            return NULL;
        ch = (CB16_CHUNK FAR *)GlobalLock(hh);
        if (!ch) {
            GlobalFree(hh);
            return NULL;
        }
        csel = K_ALLOCDSTOCSALIAS(SELECTOROF(ch));
        if (!csel) {
            GlobalUnlock(hh);
            GlobalFree(hh);
            return NULL;
        }
        ch->self_hnd = hh;
        ch->code_sel = csel;
        ch->next     = cb16_head;
        cb16_head    = ch;
    }

    for (i = 0; i < CB16_PER_CHUNK; i++) {
        if (!ch->slots[i].in_use)
            break;
    }
    if (i >= CB16_PER_CHUNK)
        return NULL;

    ch->slots[i].in_use   = 1u;
    ch->slots[i].nwords16 = nwords16;
    ch->slots[i].mode     = mode;
    ch->slots[i].teb_fs   = teb_fs;
    ch->slots[i].target32 = target32;
    ch->slots[i].data32   = cb16_next_data;
    cb16_next_data = 0;
    ch->used++;

    /* Emit 11-byte stub:
     *   68 <slot_seg>         push word slot_seg
     *   68 <slot_off>         push word slot_off
     *   EA <off> <cs>         jmp far ENTRY_TEXT:_w32s_cb16_common
     * followed by 5 NOPs. */
    slot_ptr = &ch->slots[i];
    slot_seg = SELECTOROF(slot_ptr);
    slot_off = OFFSETOF(slot_ptr);
    code = &ch->stubs[i * CB16_STUB_SIZE];
    code[0]  = 0x68u;
    code[1]  = (BYTE)(slot_seg & 0xFFu);
    code[2]  = (BYTE)(slot_seg >> 8);
    code[3]  = 0x68u;
    code[4]  = (BYTE)(slot_off & 0xFFu);
    code[5]  = (BYTE)(slot_off >> 8);
    code[6]  = 0xEAu;
    code[7]  = (BYTE)(common_off & 0xFFu);
    code[8]  = (BYTE)(common_off >> 8);
    code[9]  = (BYTE)(common_cs & 0xFFu);
    code[10] = (BYTE)(common_cs >> 8);
    code[11] = 0x90u;
    code[12] = 0x90u;
    code[13] = 0x90u;
    code[14] = 0x90u;
    code[15] = 0x90u;

    return (FARPROC)MAKELP(ch->code_sel, i * CB16_STUB_SIZE);
}

/**
 * @brief The Win32 code at [from, to) is gone (a DLL freed, a program's
 *        end): the callbacks into it, or that USER32 keeps for a procedure
 *        in it, stay but only return 0, their arguments off the stack.
 */
void thunk_cb16_dead(DWORD from, DWORD to)
{
    CB16_CHUNK FAR *ch;
    WORD i;
    for (ch = cb16_head; ch; ch = ch->next)
        for (i = 0; i < CB16_PER_CHUNK; i++) {
            CB16_SLOT FAR *s = &ch->slots[i];
            if (s->in_use && ((s->target32 >= from && s->target32 < to) ||
                              (s->data32 >= from && s->data32 < to)))
                s->target32 = 0;
        }
}

BOOL thunk_cb16_free(FARPROC cb16)
{
    WORD sel = SELECTOROF((void FAR *)cb16);
    WORD off = OFFSETOF((void FAR *)cb16);
    WORD idx;
    CB16_CHUNK FAR *ch, FAR *prev = NULL;

    if (!sel || (off & (CB16_STUB_SIZE - 1u)))
        return FALSE;
    idx = off >> 4;
    if (idx >= CB16_PER_CHUNK)
        return FALSE;

    for (ch = cb16_head; ch; prev = ch, ch = ch->next) {
        if ((ch->code_sel | 3u) == (sel | 3u)) {
            if (!ch->slots[idx].in_use)
                return FALSE;
            ch->slots[idx].in_use = 0;
            ch->used--;
            if (ch->used == 0) {
                HGLOBAL hh = ch->self_hnd;
                if (prev)
                    prev->next = ch->next;
                else
                    cb16_head = ch->next;
                FreeSelector(ch->code_sel);
                GlobalUnlock(hh);
                GlobalFree(hh);
            }
            return TRUE;
        }
    }
    return FALSE;
}

/*
 * C body of _w32s_cb16_common (entry.asm).
 * Converts the 16-bit Pascal argument list into a 32-bit __stdcall argument
 * array, chooses a valid 32-bit stack pointer (continuing on the same Win32
 * stack when currently executing on a 16-bit alias of it), and invokes the
 * Win32 target via w32s_call32_asm.
 */
DWORD __cdecl __far w32s_cb16_dispatch(void FAR *node, WORD FAR *args, WORD FAR *nbytes_out)
{
    CB16_SLOT FAR *slot = (CB16_SLOT FAR *)node;
    WORD ss16 = w32s_cur_ss();
    STK16_NODE FAR *sn;
    DWORD esp32 = 0;
    DWORD sbuf[16];
    HGLOBAL hbuf = 0;
    DWORD FAR *dargs = sbuf;
    WORD ndwords = 0;
    DWORD res;
    WORD mode;

    if (!slot || !slot->in_use) {
        *nbytes_out = 0;
        return 0;
    }

    mode = slot->mode & ~W32S_CB_CDECL;
    *nbytes_out = (slot->mode & W32S_CB_CDECL) ? 0 : (WORD)(slot->nwords16 << 1);

    if (!slot->target32)
        return 0;                       /* (thunk_cb16_dead) */

    /* If we are running on a 16-bit alias of a Win32 stack (nested 32->16->32),
     * derive the current Win32 ESP from this frame's stack address minus a
     * small guard margin so the nested 32-bit call shares the same stack. */
    for (sn = stk16_top; sn; sn = sn->next) {
        if ((sn->sel | 3u) == (ss16 | 3u)) {
            /* below everything 16-bit in use: this function's frame and
               what w32s_call32_asm pushes reach below its locals (the
               Win32 procedure's stack overwrote them with 40h, and the
               return to 16 bits loaded garbage into SS: W32FW on w16's
               own Win32s) */
            void FAR *sp_ptr = &ss16;
            WORD cur_sp = OFFSETOF(sp_ptr);
            if (cur_sp > 0x0400u)
                esp32 = W32S_LIN_TO_W32(sn->base + (DWORD)(cur_sp - 0x200u)) & ~3UL;
            break;
        }
    }
    if (!esp32)
        esp32 = thread_esp();
    if (!esp32)
        return 0;

    if ((mode == W32S_CB_WNDPROC || mode == W32S_CB_WNDPROC_DATA) &&
        slot->nwords16 >= 5u) {
        /* 16-bit Pascal WndProc(HWND, UINT, WPARAM, LPARAM):
         * args[4]=hwnd, args[3]=msg, args[2]=wParam, args[0..1]=lParam;
         * with _DATA the slot's data first (USER32's message conversion,
         * the Win32 procedure its data) */
        WORD k = 0;
        if (mode == W32S_CB_WNDPROC_DATA)
            sbuf[k++] = slot->data32;
        sbuf[k++] = (DWORD)args[4];
        sbuf[k++] = (DWORD)args[3];
        sbuf[k++] = (DWORD)args[2];
        sbuf[k++] = MAKELONG(args[0], args[1]);
        ndwords = k;
    } else if (mode == W32S_CB_WORDS_DATA) {
        /* the data, then each word zero-extended (up to 15) */
        WORD i;
        ndwords = slot->nwords16 > 15u ? 16u : slot->nwords16 + 1u;
        sbuf[0] = slot->data32;
        for (i = 1; i < ndwords; i++)
            sbuf[i] = (DWORD)args[slot->nwords16 - i];
    } else if (slot->nwords16 > 0u) {
        WORD i;
        ndwords = slot->nwords16;
        if (ndwords > 16u) {
            hbuf = GlobalAlloc(GMEM_MOVEABLE, (DWORD)ndwords << 2);
            if (!hbuf)
                return 0;
            dargs = (DWORD FAR *)GlobalLock(hbuf);
            if (!dargs) {
                GlobalFree(hbuf);
                return 0;
            }
        }
        for (i = 0; i < ndwords; i++)
            dargs[i] = (DWORD)args[ndwords - 1u - i];
    }

#ifdef W32S16_TRACE
    {
        char b[80];
        DWORD v[5];
        WORD i, k, n = 0;
        static const char t[] = "W32S16 cb ";
        v[0] = slot->target32; v[1] = esp32; v[2] = (DWORD)dargs; v[3] = ndwords;
        v[4] = MAKELONG(ss16, slot->teb_fs ? slot->teb_fs : thread_fs());
        for (i = 0; t[i]; i++)
            b[n++] = t[i];
        for (k = 0; k < 5; k++) {
            for (i = 0; i < 8; i++)
                b[n++] = "0123456789ABCDEF"[(v[k] >> (28 - 4 * i)) & 15];
            b[n++] = ' ';
        }
        b[n++] = '\r';
        b[n++] = '\n';
        b[n] = 0;
        OutputDebugString(b);
    }
#endif
    res = w32s_call32_asm(slot->target32, esp32, dargs, ndwords,
                          slot->teb_fs ? slot->teb_fs : thread_fs());

    if (hbuf) {
        GlobalUnlock(hbuf);
        GlobalFree(hbuf);
    }
    return res;
}

/* ---- lifecycle and direct 16->32 entry ---- */

void thunk_init(void)
{
    stk16_top      = NULL;
    cb16_head      = NULL;
    w32s_zero(tt, sizeof tt);
    tt_npool = 0;
}

/**
 * @brief The current task's Win32 stack and TIB selector set (0: kept).
 * @param esp32 the stack's top @param teb_fs the TIB's selector
 */
void thunk_set_thread_stack(DWORD esp32, WORD teb_fs)
{
    int i = tt_find(GetCurrentTask(), TRUE);
    if (i < 0)
        return;
    if (esp32)
        tt[i].esp32 = esp32;
    if (teb_fs)
        tt[i].fs = teb_fs;
}

DWORD thunk_call32(DWORD target32, DWORD esp32, const DWORD FAR *args,
                   WORD nargs, WORD teb_fs)
{
    if (!target32 || !g_session_up)
        return 0;
    if (!esp32)
        esp32 = thread_esp();
    if (!esp32)
        return 0;
    return w32s_call32_asm(target32, esp32, args, nargs,
                           teb_fs ? teb_fs : thread_fs());
}

void thunk_shutdown(void)
{
    while (cb16_head) {
        CB16_CHUNK FAR *ch = cb16_head;
        HGLOBAL hh = ch->self_hnd;
        cb16_head = ch->next;
        if (ch->code_sel)
            FreeSelector(ch->code_sel);
        GlobalUnlock(hh);
        GlobalFree(hh);
    }
    while (stk16_top) {
        STK16_NODE FAR *n = stk16_top;
        HGLOBAL nh = n->self_hnd;
        stk16_top = n->next;
        if (n->sel)
            FreeSelector(n->sel);
        GlobalUnlock(nh);
        GlobalFree(nh);
    }
    w32s_zero(tt, sizeof tt);
    tt_npool = 0;                       /* (the session's memory goes with it) */
}
