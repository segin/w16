/*
 * exc.c - Structured Exception Handling (SEH) and fault dispatch for
 * w16's W32SKRNL.DLL (win32s/w32skrnl/).
 *
 * Observed protocol with W32S.386 (ARCHITECTURE.md 12.20, win386/vxd/w32s.c):
 *   1. W32SKRNL registers w32s_fault_buf (EBX, linear) and w32s_exc_entry
 *      (EDX, Win32) with W32S.386 function 01h.
 *   2. On an unresolved fault in Win32 code (0Eh #PF, 0Dh #GP, 00h #DE,
 *      06h #UD), W32S.386 writes { vec, Client_Reg_Struc (0x6C bytes),
 *      CR2, DR6 } to w32s_fault_buf and redirects EIP to w32s_exc_entry.
 *   3. w32s_exc_entry copies the buffer onto the stack and calls
 *      w32s_exc_dispatch here, which builds EXCEPTION_RECORD and CONTEXT,
 *      calls W32S.386 14h (ECX=0) for Dr0-Dr7 and 15h (ECX=0, EDX=1) for
 *      FloatSave, and walks the SEH handler chain rooted at FS:[0]
 *      (tests/win32s/w32mx.asm).
 *   4. If a handler returns ExceptionContinueExecution (0), W32SKRNL calls
 *      14h (ECX=1) and 15h (ECX=3, EDX=0 and EDX=1) and resumes CONTEXT.
 *   5. If no handler takes the exception (W32F modes p and g on 3.1),
 *      the unhandled filter runs and the process ends silently without a
 *      box so Windows and other Win32 programs continue.
 */
#include "w32skrnl.h"

/* Static fault buffer whose linear address is given to W32S.386 fn 01h. */
struct w32s_fault_buf w32s_fault_buf;

static struct w32_seh_frame *get_seh_head(void)
{
    if (w32s_get_fs() != 0)
        return (struct w32_seh_frame *)w32s_fs_get(0);
    return w32s_cur_proc ? w32s_cur_proc->tib.ExceptionList
                         : (struct w32_seh_frame *)0xFFFFFFFFu;
}

static void set_seh_head(struct w32_seh_frame *f)
{
    if (w32s_get_fs() != 0)
        w32s_fs_set(0, (u32)f);
    if (w32s_cur_proc)
        w32s_cur_proc->tib.ExceptionList = f;
}

/* Check whether a 32-bit instruction at eip is a ring-0 privileged opcode
 * (CLI, STI, HLT, IN, OUT, INS, OUTS, MOV CRx/DRx, CLTS, INVD/WBINVD/INVLPG)
 * so #GP with error code 0 reports STATUS_PRIVILEGED_INSTRUCTION (W32M: cli, hlt). */
static int is_privileged_opcode(u32 eip)
{
    u8 b0;
    if (IsBadReadPtr((const void *)eip, 1u))
        return 0;
    b0 = *(const u8 *)eip;
    if (b0 == 0xFAu || b0 == 0xFBu || b0 == 0xF4u) /* CLI, STI, HLT */
        return 1;
    if ((b0 >= 0x6Cu && b0 <= 0x6Fu) ||            /* INS/OUTS */
        (b0 >= 0xE4u && b0 <= 0xE7u) ||            /* IN/OUT imm8 */
        (b0 >= 0xECu && b0 <= 0xEFu))              /* IN/OUT dx */
        return 1;
    if (b0 == 0x0Fu && !IsBadReadPtr((const void *)(eip + 1u), 1u)) {
        u8 b1 = *(const u8 *)(eip + 1u);
        if (b1 == 0x06u || b1 == 0x08u || b1 == 0x09u ||
            (b1 >= 0x20u && b1 <= 0x26u))
            return 1;
    }
    return 0;
}

static void build_exc_from_fault(struct w32_exc_record *er,
                                 const struct w32s_fault_buf *fb)
{
    k_memset(er, 0, sizeof *er);
    er->ExceptionAddress = (void *)fb->regs.eip;
    switch (fb->vec) {
    case 0x0Eu: /* #PF */
        er->ExceptionCode = STATUS_ACCESS_VIOLATION;
        er->NumberParameters = 2u;
        er->ExceptionInformation[0] = (fb->regs.error & 2u) ? 1u : 0u;
        er->ExceptionInformation[1] = LIN_TO_W32(fb->cr2);
        break;
    case 0x0Du: /* #GP */
        if (fb->regs.error == 0 && is_privileged_opcode(fb->regs.eip)) {
            er->ExceptionCode = STATUS_PRIVILEGED_INSTRUCTION;
        } else {
            er->ExceptionCode = STATUS_ACCESS_VIOLATION;
            er->NumberParameters = 2u;
            er->ExceptionInformation[0] = 0u;
            er->ExceptionInformation[1] = 0xFFFFFFFFu;
        }
        break;
    case 0x00u: /* #DE */
        er->ExceptionCode = STATUS_INTEGER_DIVIDE_BY_ZERO;
        break;
    case 0x01u: /* #DB */
        er->ExceptionCode = STATUS_SINGLE_STEP;
        break;
    case 0x03u: /* #BP */
        er->ExceptionCode = STATUS_BREAKPOINT;
        break;
    case 0x04u: /* #OF */
        er->ExceptionCode = STATUS_INTEGER_OVERFLOW;
        break;
    case 0x05u: /* #BR */
        er->ExceptionCode = STATUS_ARRAY_BOUNDS_EXCEEDED;
        break;
    case 0x06u: /* #UD */
        er->ExceptionCode = STATUS_ILLEGAL_INSTRUCTION;
        break;
    case 0x0Cu: /* #SS */
        er->ExceptionCode = STATUS_STACK_OVERFLOW;
        break;
    default:
        er->ExceptionCode = STATUS_ACCESS_VIOLATION;
        break;
    }
}

static void build_ctx_from_fault(struct w32_context *ctx,
                                 const struct w32s_fault_buf *fb)
{
    u32 thread = w32s_cur_proc ? (u32)w32s_cur_proc : 0;

    k_memset(ctx, 0, sizeof *ctx);
    ctx->ContextFlags = CONTEXT_FULL | CONTEXT_FLOATING_POINT | CONTEXT_DEBUG_REGISTERS;
    ctx->SegGs  = fb->regs.gs;
    ctx->SegFs  = fb->regs.fs;
    ctx->SegEs  = fb->regs.es;
    ctx->SegDs  = fb->regs.ds;
    ctx->Edi    = fb->regs.edi;
    ctx->Esi    = fb->regs.esi;
    ctx->Ebx    = fb->regs.ebx;
    ctx->Edx    = fb->regs.edx;
    ctx->Ecx    = fb->regs.ecx;
    ctx->Eax    = fb->regs.eax;
    ctx->Ebp    = fb->regs.ebp;
    ctx->Eip    = fb->regs.eip;
    ctx->SegCs  = fb->regs.cs;
    ctx->EFlags = fb->regs.eflags;
    ctx->Esp    = fb->regs.esp;
    ctx->SegSs  = fb->regs.ss;

    /* Populate Dr0-Dr7 (14h ECX=0) and FloatSave (15h ECX=0, EDX=1),
     * matching Windows 3.1's W32SKRNL calls (ARCHITECTURE.md 12.20). */
    vxd_debug_regs(thread, ctx, 0u);
    vxd_fpu_state(thread, (u32)ctx, 0u, 1u);
}

#ifdef W32SKRNL_TRACE
static void tr(const char *s, u32 v)
{
    char b[12]; int i;
    OutputDebugStringA(s);
    for (i = 0; i < 8; i++) b[i] = "0123456789ABCDEF"[(v >> (28 - 4 * i)) & 15];
    b[8] = '\r'; b[9] = '\n'; b[10] = 0;
    OutputDebugStringA(b);
}
#define TR(s, v) tr(s, (u32)(v))
#else
#define TR(s, v)
#endif

static void dispatch_exception(struct w32_exc_record *er, struct w32_context *ctx)
{
    struct w32_seh_frame *frame;
    struct w32_seh_frame *nested = NULL;
    u32 depth = 0;
    u32 thread = w32s_cur_proc ? (u32)w32s_cur_proc : 0;

    for (frame = get_seh_head();
         frame && frame != (struct w32_seh_frame *)0xFFFFFFFFu;
         frame = frame->next) {
        void *dc = NULL;
        u32 disp;

        TR("EXC frame ", frame);
        if (++depth > 4096u || IsBadReadPtr(frame, sizeof *frame)) {
            TR("EXC badframe ", frame);
            er->ExceptionFlags |= EH_STACK_INVALID;
            break;
        }
        if (IsBadCodePtr((const void *)(u32)frame->handler)) {
            TR("EXC badhandler ", frame->handler);
            break;
        }

        /* the low byte only: a handler built with byte-sized enums
           (OpenWatcom's default; W32M's) returns its EXCEPTION_DISPOSITION
           in AL, the rest of EAX left over, and Win32s 1.30c on Windows 3.1
           resumes such a program (UNVERIFIED that it masks rather than
           tolerating it some other way) */
        disp = w32s_seh_call(frame->handler, er, frame, ctx, &dc) & 0xFFu;
        TR("EXC disp ", disp);
        if (nested && frame == nested) {
            er->ExceptionFlags &= ~EH_NESTED_CALL;
            nested = NULL;
        }

        if (disp == EXC_CONTINUE_EXECUTION) {
            if (er->ExceptionFlags & EXCEPTION_NONCONTINUABLE)
                break;
            /* Observed on Windows 3.1 (12.20): 14h (set) and 15h (ECX=3)
             * before resuming the thread's context. */
            vxd_debug_regs(thread, ctx, 1u);
            vxd_fpu_state(thread, (u32)ctx, 3u, 0u);
            vxd_fpu_state(thread, (u32)ctx, 3u, 1u);
            w32s_resume_context(ctx);
        } else if (disp == EXC_NESTED_EXCEPTION) {
            er->ExceptionFlags |= EH_NESTED_CALL;
            if (dc && (struct w32_seh_frame *)dc > nested)
                nested = (struct w32_seh_frame *)dc;
        } else if (disp != EXC_CONTINUE_SEARCH) {
            break;
        }

        if (frame->next == frame)
            break;
    }

    /* No SEH frame handled the exception: invoke the top-level filter. */
    {
        struct w32_exc_ptrs ep;
        ep.ExceptionRecord = er;
        ep.ContextRecord = ctx;
        if (UnhandledExceptionFilter(&ep) == EXCEPTION_CONTINUE_EXECUTION &&
            !(er->ExceptionFlags & EXCEPTION_NONCONTINUABLE)) {
            vxd_debug_regs(thread, ctx, 1u);
            vxd_fpu_state(thread, (u32)ctx, 3u, 0u);
            vxd_fpu_state(thread, (u32)ctx, 3u, 1u);
            w32s_resume_context(ctx);
        }
    }

    /* Unhandled Win32 fault: end the faulting process cleanly without a box,
     * as observed for W32F modes p and g on Windows 3.1 (ARCHITECTURE.md 12.20). */
    ExitProcess(er->ExceptionCode);
}

/* Entry from entry.asm _w32s_exc_entry with a stack copy of w32s_fault_buf. */
void __cdecl w32s_exc_dispatch(struct w32s_fault_buf *fb)
{
    struct w32_exc_record er;
    struct w32_context ctx;

    build_exc_from_fault(&er, fb);
    build_ctx_from_fault(&ctx, fb);
#ifdef W32SKRNL_APITRACE
    {
        void w32s_api_dump(void);
        w32s_api_dump();
    }
#endif
#ifdef W32SKRNL_TRACE
    TR("EXC code ", er.ExceptionCode);
    TR("EXC info0 ", er.ExceptionInformation[0]);
    TR("EXC info1 ", er.ExceptionInformation[1]);
    TR("EXC eip ", ctx.Eip);
    TR("EXC esp ", ctx.Esp);
    TR("EXC eax ", ctx.Eax);
    TR("EXC ebx ", ctx.Ebx);
    TR("EXC ecx ", ctx.Ecx);
    TR("EXC edx ", ctx.Edx);
    TR("EXC esi ", ctx.Esi);
    TR("EXC edi ", ctx.Edi);
    if (!IsBadReadPtr((const void *)ctx.Esp, 16)) {
        TR("EXC [esp] ", ((const u32 *)ctx.Esp)[0]);
        TR("EXC [esp+4] ", ((const u32 *)ctx.Esp)[1]);
        TR("EXC [esp+8] ", ((const u32 *)ctx.Esp)[2]);
    }
    /* where the program's image holds the address it jumped to */
    if (w32s_cur_proc && w32s_cur_proc->exe_mod) {
        const u32 *p = (const u32 *)w32s_cur_proc->exe_mod->base;
        u32 n = w32s_cur_proc->exe_mod->size / 4, i, k = 0;
        TR("EXC image ", (u32)p);
        {
            struct w32_mbi mb;
            u32 a, hits = 0;
            for (a = 0x86000000u; a < 0x8C000000u && hits < 12; a += mb.RegionSize) {
                if (VirtualQuery((const void *)a, &mb, sizeof mb) < sizeof mb || !mb.RegionSize)
                    break;
                if (mb.State == 0x1000 && !(a >= 0x88041000u && a < 0x88047000u)) {
                    const u32 *q = (const u32 *)a;
                    u32 j;
                    for (j = 0; j < mb.RegionSize / 4 && hits < 12; j++)
                        if (q[j] == ctx.Eip) {
                            TR("EXC found at ", (u32)(q + j));
                            hits++;
                        }
                }
            }
        }
        {
            struct w32_mbi mb;
            u32 a;
            for (a = (u32)p; a < (u32)p + w32s_cur_proc->exe_mod->size; a += mb.RegionSize) {
                if (VirtualQuery((const void *)a, &mb, sizeof mb) < sizeof mb || !mb.RegionSize)
                    break;
                TR("EXC region ", a);
                TR("EXC  size ", mb.RegionSize);
                TR("EXC  state ", mb.State);
                TR("EXC  prot ", mb.Protect);
            }
        }
        TR("EXC ecx ", ctx.Ecx);
        if (!IsBadReadPtr((const void *)ctx.Ecx, 16)) {
            TR("EXC [ecx] ", ((const u32 *)ctx.Ecx)[0]);
            TR("EXC [ecx+4] ", ((const u32 *)ctx.Ecx)[1]);
        }
        {
            const u32 *q = (const u32 *)0x88000000u;
            u32 j, kk = 0;
            for (j = 0; j < 0x40000u / 4 && kk < 8; j++)
                if (!IsBadReadPtr(q + j, 4) && q[j] == ctx.Eip) {
                    TR("EXC low held at ", (u32)(q + j));
                    kk++;
                }
            q = (const u32 *)ctx.Esp;
            for (j = 0; j < 64; j++)
                if (!IsBadReadPtr(q + j, 4))
                    TR("EXC stk ", q[j]);
        }
        for (i = 0; i < n && k < 8; i++)
            if (!IsBadReadPtr(p + i, 4) && p[i] == ctx.Eip) {
                TR("EXC held at ", (u32)(p + i));
                k++;
            }
    }
#endif
    dispatch_exception(&er, &ctx);
}

/* ---- Exported Win32 SEH APIs ---- */

w32_ufilter_fn W32API SetUnhandledExceptionFilter(w32_ufilter_fn lpTopLevelExceptionFilter)
{
    w32_ufilter_fn prev = NULL;
    if (w32s_cur_proc) {
        prev = w32s_cur_proc->ufilter;
        w32s_cur_proc->ufilter = lpTopLevelExceptionFilter;
    }
    return prev;
}

s32 W32API UnhandledExceptionFilter(struct w32_exc_ptrs *ExceptionInfo)
{
    if (w32s_cur_proc && w32s_cur_proc->ufilter)
        return w32s_cur_proc->ufilter(ExceptionInfo);
    return EXCEPTION_EXECUTE_HANDLER;
}

void W32API RaiseException(u32 dwExceptionCode, u32 dwExceptionFlags,
                           u32 nNumberOfArguments, const u32 *lpArguments)
{
    struct w32_exc_record er;
    struct w32_context ctx;
    u32 i;
    u32 thread = w32s_cur_proc ? (u32)w32s_cur_proc : 0;

    k_memset(&er, 0, sizeof er);
    er.ExceptionCode = dwExceptionCode;
    er.ExceptionFlags = dwExceptionFlags & EXCEPTION_NONCONTINUABLE;
    er.ExceptionAddress = (void *)(u32)RaiseException;
    if (lpArguments && nNumberOfArguments) {
        if (nNumberOfArguments > EXCEPTION_MAXIMUM_PARAMETERS)
            nNumberOfArguments = EXCEPTION_MAXIMUM_PARAMETERS;
        er.NumberParameters = nNumberOfArguments;
        for (i = 0; i < nNumberOfArguments; i++)
            er.ExceptionInformation[i] = lpArguments[i];
    }

    k_memset(&ctx, 0, sizeof ctx);
    ctx.ContextFlags = CONTEXT_FULL | CONTEXT_FLOATING_POINT | CONTEXT_DEBUG_REGISTERS;
    ctx.SegCs = w32s_get_cs();
    ctx.SegDs = w32s_get_ds();
    ctx.SegEs = w32s_get_es();
    ctx.SegFs = w32s_get_fs();
    ctx.SegGs = w32s_get_gs();
    ctx.SegSs = w32s_get_ss();
    /* Resume right after RaiseException if a handler returns ContinueExecution
     * (UNVERIFIED: exact caller-frame capture for RaiseException). */
    vxd_debug_regs(thread, &ctx, 0u);
    vxd_fpu_state(thread, (u32)&ctx, 0u, 1u);

    /* Walk SEH frames directly so returning from RaiseException works cleanly
     * when a handler returns ExceptionContinueExecution without altering EIP. */
    {
        struct w32_seh_frame *frame;
        u32 depth = 0;
        for (frame = get_seh_head();
             frame && frame != (struct w32_seh_frame *)0xFFFFFFFFu;
             frame = frame->next) {
            void *dc = NULL;
            u32 disp;
            if (++depth > 4096u || IsBadReadPtr(frame, sizeof *frame))
                break;
            if (IsBadCodePtr((const void *)(u32)frame->handler))
                break;
            disp = w32s_seh_call(frame->handler, &er, frame, &ctx, &dc) & 0xFFu;
            if (disp == EXC_CONTINUE_EXECUTION) {
                if (er.ExceptionFlags & EXCEPTION_NONCONTINUABLE)
                    break;
                if (ctx.Eip != 0)
                    w32s_resume_context(&ctx);
                return;
            }
            if (frame->next == frame)
                break;
        }
    }
    ExitProcess(er.ExceptionCode);
}

void W32API RtlUnwind(void *TargetFrame, void *TargetIp,
                      struct w32_exc_record *ExceptionRecord, void *ReturnValue)
{
    struct w32_exc_record local_er;
    struct w32_context ctx;
    struct w32_seh_frame *frame;
    u32 depth = 0;

    if (!ExceptionRecord) {
        k_memset(&local_er, 0, sizeof local_er);
        local_er.ExceptionCode = 0xC0000027u; /* STATUS_UNWIND */
        local_er.ExceptionFlags = EH_UNWINDING;
        local_er.ExceptionAddress = TargetIp;
        ExceptionRecord = &local_er;
    } else {
        ExceptionRecord->ExceptionFlags |= EH_UNWINDING;
    }
    if (!TargetFrame)
        ExceptionRecord->ExceptionFlags |= EH_EXIT_UNWIND;

    k_memset(&ctx, 0, sizeof ctx);
    ctx.ContextFlags = CONTEXT_FULL;
    ctx.Eax = (u32)ReturnValue;
    ctx.Eip = (u32)TargetIp;
    ctx.SegCs = w32s_get_cs();
    ctx.SegDs = w32s_get_ds();
    ctx.SegEs = w32s_get_es();
    ctx.SegFs = w32s_get_fs();
    ctx.SegGs = w32s_get_gs();
    ctx.SegSs = w32s_get_ss();

    frame = get_seh_head();
    while (frame && frame != (struct w32_seh_frame *)0xFFFFFFFFu &&
           (void *)frame != TargetFrame) {
        struct w32_seh_frame *next;
        void *dc = NULL;
        u32 disp;

        if (++depth > 4096u || IsBadReadPtr(frame, sizeof *frame))
            break;
        next = frame->next;
        set_seh_head(next);
        if (!IsBadCodePtr((const void *)(u32)frame->handler)) {
            disp = w32s_seh_call(frame->handler, ExceptionRecord, frame, &ctx, &dc) & 0xFFu;
            if (disp == EXC_COLLIDED_UNWIND && dc) {
                frame = (struct w32_seh_frame *)dc;
                continue;
            }
        }
        if (next == frame)
            break;
        frame = next;
    }
    if (TargetIp) {
        ctx.Eip = (u32)TargetIp;
        ctx.Esp = (u32)&TargetFrame;
        w32s_resume_context(&ctx);
    }
}
