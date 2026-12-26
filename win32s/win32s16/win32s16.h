/*
 * win32s16.h - internal declarations for w16's WIN32S16.DLL (the 16-bit side
 * of Win32s; ARCHITECTURE.md 12.18, 12.20, 12.23).
 *
 * Build model: OpenWatcom 16-bit large model (-ml -zu -3 -zfp -zgp -s -zl),
 * no C runtime. Exported procedures use W32S16API (__loadds FAR PASCAL) so DS
 * is WIN32S16's DGROUP regardless of the caller's DS.
 *
 * Everything based on run-time observation is cited to ARCHITECTURE.md 12.20
 * or the probes (TK80, TK81, TK83, TK87, VXY, W32M, W32F). Interfaces not yet
 * observed against Microsoft's Win32s binaries are marked "UNVERIFIED:" with
 * the observation that would settle them.
 */
#ifndef W16_WIN32S16_H
#define W16_WIN32S16_H

#include <windows.h>

#define W32S16API __loadds FAR PASCAL

/* ---- W32S.386 device ID and observed PM API functions (12.20) ---- */
#define W32S_VXD_ID             0x002Du
#define W32S_FN_VERSION         0x0000u /* DX KERNEL DS -> EAX 00C8xxxxh, DI 1 */
#define W32S_FN_REGISTER        0x0001u /* EBX exc buf, ECX flat DS:CS, EDX exc entry, ESI DOS proc, EDI CurTDB */
#define W32S_FN_PROCEND         0x000Bu /* process / session end */
#define W32S_FN_DOSBLOCK        0x0016u /* EBX 0 -> EDX size (80h); EBX seg:sel -> register */
#define W32S_FN_START           0x001Au /* EBX seg:sel -> ECX arena base, EDX FFFDFFFFh */
#define W32S_FN_VALLOC16        0x001Du /* EDX off:sel (SP:SS) -> {addr,size,type,prot}; out EDX lin, EAX 0 */

/* Win32 virtual-memory constants passed to function 1Dh (Win32 SDK) */
#define W32S_MEM_COMMIT         0x00001000UL
#define W32S_MEM_RESERVE        0x00002000UL
#define W32S_MEM_SYSTEM         0x80000000UL    /* observed in 12.20 */
#define W32S_PAGE_NOACCESS      0x00000001UL
#define W32S_PAGE_READONLY      0x00000002UL
#define W32S_PAGE_READWRITE     0x00000004UL
#define W32S_PAGE_EXEC_RW       0x00000040UL

/* Flat selector geometry observed in 12.20: base FFFF0000h, limit 4 GB,
 * attributes C0FAh (32-bit code) and C0F2h (32-bit data). Win32 address =
 * linear address + 10000h so Win32 0..FFFFh maps to unmapped FFFF0000h..FFFFFFFFh. */
#define W32S_FLAT_BASE          0xFFFF0000UL
#define W32S_FLAT_BIAS          0x00010000UL
#define W32S_LIN_TO_W32(lin)    ((DWORD)(lin) + W32S_FLAT_BIAS)
#define W32S_W32_TO_LIN(w32)    ((DWORD)(w32) - W32S_FLAT_BIAS)

/* Observed preferred linear placement of W32SKRNL's image (12.20, fn 1Dh) */
#define W32S_KRNL_LIN_BASE      0xB0090000UL

/* ---- KERNEL imports by ordinal (win32s16.lnk, as in tests/apps/tk83.lnk) ---- */
extern WORD FAR PASCAL K_GETCURRENTPDB(void);                   /* KERNEL.37 */
extern WORD FAR PASCAL K_GETEXEPTR(WORD h);                     /* KERNEL.133 */
extern WORD FAR PASCAL K_GETEXPWINVER(WORD h);                  /* KERNEL.167 */
extern WORD FAR PASCAL K_ALLOCCSTODSALIAS(WORD sel);            /* KERNEL.170 */
extern WORD FAR PASCAL K_ALLOCDSTOCSALIAS(WORD sel);            /* KERNEL.171 */
extern WORD FAR PASCAL K_SELECTORACCESSRIGHTS(WORD sel, WORD op, WORD rights); /* KERNEL.196 */
extern void FAR PASCAL K_FARSETOWNER(WORD h, WORD owner);       /* KERNEL.403 */

/* ---- structures shared between C and assembly ---- */
#pragma pack(push, 1)

/* 32-bit register frame matching 386 PUSHFD; PUSHAD order on the stack. */
typedef struct W32S_REGS {
    DWORD edi;          /* +00 */
    DWORD esi;          /* +04 */
    DWORD ebp;          /* +08 */
    DWORD esp_pad;      /* +12 */
    DWORD ebx;          /* +16 */
    DWORD edx;          /* +20 */
    DWORD ecx;          /* +24 */
    DWORD eax;          /* +28 */
    DWORD eflags;       /* +32 */
} W32S_REGS;

/* 16:32 far pointer for 386 `jmp dword far [mem]` */
typedef struct W32S_FAR48 {
    DWORD off32;
    WORD  sel16;
} W32S_FAR48;

/*
 * UNVERIFIED: descriptor for generic 32-bit -> 16-bit API thunk calls.
 * Microsoft's internal thunk table and calling protocol between W32SKRNL /
 * USER32 / GDI32 and WIN32S16.DLL have not been observed; a trace of
 * WIN32S16's exports and W32SKRNL's calls into WIN32S16 would settle it.
 */
#define W32S_C16_CDECL          0x0001u

typedef struct W32S_CALL16 {
    DWORD target16;     /* 16:16 FARPROC (HIWORD = sel, LOWORD = off) */
    WORD  nwords;       /* count of 16-bit argument words in args[] */
    WORD  flags;        /* 0 = Pascal (callee pops), W32S_C16_CDECL = cdecl */
    DWORD result;       /* out: DX:AX returned by 16-bit target */
    WORD  out_es;       /* out: ES left by 16-bit target (e.g. GetExePtr) */
    WORD  reserved;
    WORD  args[1];      /* nwords 16-bit words in push order (args[0] pushed first) */
} W32S_CALL16;

/*
 * Descriptor of one Win32 resource to place into a synthetic 16-bit NE
 * module table (modtab.c; observed in 12.20 and TK83).
 */
typedef struct W32S_RSRC_DESC {
    WORD  type_id;          /* 0x8000|id for integer type, 0 if type_name used */
    WORD  name_id;          /* 0x8000|id for integer name, 0 if res_name used */
    LPCSTR type_name;       /* upper-case ASCII name if type_id == 0 */
    LPCSTR res_name;        /* upper-case ASCII name if name_id == 0 */
    DWORD w32_data_addr;    /* Win32 address of resource payload */
    DWORD data_size;        /* byte length of resource payload */
} W32S_RSRC_DESC;

/*
 * UNVERIFIED: handoff block describing the 16-bit side's state to a clean-room
 * W32SKRNL.DLL (or WIN32S.EXE / W32SYS.DLL). What Microsoft's WIN32S16 hands
 * to W32SKRNL at entry has not been observed.
 */
typedef struct W32S16_INFO {
    DWORD cb;                   /* sizeof(W32S16_INFO) */
    WORD  flat_cs;              /* 32-bit flat code selector (C0FAh, base FFFF0000h) */
    WORD  flat_ds;              /* 32-bit flat data selector (C0F2h, base FFFF0000h) */
    WORD  w32s16_ds;            /* WIN32S16 DGROUP selector */
    WORD  kernel_ds;            /* KERNEL DS selector (passed in DX to fn 00h) */
    DWORD vxd_version;          /* EAX from W32S.386 fn 00h (00C8xxxxh) */
    DWORD dos_block;            /* seg:sel from GlobalDOSAlloc (passed to fn 16h/1Ah) */
    DWORD arena_base;           /* linear arena base from fn 1Ah (e.g. 88000000h) */
    DWORD arena_info;           /* EDX from fn 1Ah (FFFDFFFFh) */
    DWORD krnl_w32_base;        /* Win32 base of loaded W32SKRNL image (e.g. B00A0000h) */
    DWORD krnl_w32_entry;       /* Win32 entry point of loaded W32SKRNL */
    DWORD exc_buf_lin;          /* linear address of small block 1 (fn 1Dh) */
    DWORD boot_stk_w32;         /* Win32 top of bootstrap 32-bit stack (small block 2) */
    DWORD thunk32_vxd;          /* Win32 address of 32->W32S.386 PM API thunk */
    DWORD thunk32_api16;        /* Win32 address of 32->16 API thunk (EDX -> W32S_CALL16) */
    DWORD thunk32_api16_std;    /* Win32 address of __stdcall(W32S_CALL16 *) wrapper */
    DWORD thhook_curtdb;        /* seg:off of KERNEL THHOOK+10h (CurTDB, fn 01h EDI) */
    DWORD kernel_dos_proc;      /* seg:off of KERNEL DOS-call proc (fn 01h ESI) */
} W32S16_INFO;

#pragma pack(pop)

/* Callback parameter marshalling modes (thunk.c) */
#define W32S_CB_WNDPROC         0u  /* 16-bit (HWND,UINT,WPARAM,LPARAM) -> 32-bit 4 dwords */
#define W32S_CB_WORDS           1u  /* N 16-bit WORDs zero-extended to N 32-bit DWORDs */
#define W32S_CB_WNDPROC_DATA    2u  /* the slot's data, then as W32S_CB_WNDPROC: 5 dwords */
#define W32S_CB_WORDS_DATA      3u  /* the slot's data, then as W32S_CB_WORDS */
#define W32S_CB_CDECL           0x10u   /* with a mode: a cdecl caller, which pops
                                           the arguments itself (16-bit OLE 2's
                                           interface methods) */
extern DWORD cb16_next_data;

/* ---- assembly helpers (entry.asm) ---- */
extern WORD  __cdecl w32s_flat_cs;
extern WORD  __cdecl w32s_flat_ds;
extern DWORD __cdecl w32s_vxd_entry;
extern W32S_FAR48 __cdecl w32s_tramp32_ptr;
extern W32S_FAR48 __cdecl w32s_thunk32_ret_ptr;

extern DWORD __cdecl __far w32s_find_vxd(void);
extern int   __cdecl __far w32s_call_vxd(W32S_REGS FAR *r);
extern WORD  __cdecl __far w32s_cur_cs(void);
extern WORD  __cdecl __far w32s_cur_ds(void);
extern WORD  __cdecl __far w32s_cur_ss(void);
extern WORD  __cdecl __far w32s_get_tdb_name_asm(WORD hInst, char FAR *out9);
extern int   __cdecl __far w32s_dpmi_set_desc(WORD sel, const BYTE FAR *desc8);
extern int   __cdecl __far w32s_dpmi_get_desc(WORD sel, BYTE FAR *desc8);
extern DWORD __cdecl __far w32s_lsl32(WORD sel);
extern void  __cdecl __far w32s_flat_read(WORD flat_ds, DWORD w32_addr, void FAR *dst, WORD len);
extern void  __cdecl __far w32s_flat_write(WORD flat_ds, DWORD w32_addr, const void FAR *src, WORD len);
extern DWORD __cdecl __far w32s_call32_asm(DWORD target32, DWORD esp32,
                                           const DWORD FAR *args, WORD nargs, WORD teb_fs);
extern DWORD __cdecl __far w32s_invoke16_asm(DWORD target16, const WORD FAR *args,
                                             WORD nwords, WORD flags, WORD FAR *out_es);
extern void  __cdecl __far w32s_get_stub_offs(WORD FAR *offs8);
extern void  __cdecl __far w32s_cb16_common(void);
extern WORD  __cdecl w32s_ahincr;

/* C callbacks invoked by entry.asm */
int   __cdecl __far w32s16_init(WORD hinst);
void  __cdecl __far w32s16_shutdown(void);
WORD  __cdecl __far w32s_stk16_enter(DWORD win32_esp, WORD FAR *out_sp);
void  __cdecl __far w32s_stk16_leave(WORD sel);
void  __far w32s_stk16_purge(WORD task);
BOOL  thunk_task_start(void);
void  thunk_task_end(WORD task);
void  __cdecl __far w32s_vxd_dispatch(W32S_REGS FAR *frame);
void  __cdecl __far w32s_api16_dispatch(W32S_REGS FAR *frame);
DWORD __cdecl __far w32s_cb16_dispatch(void FAR *node, WORD FAR *args, WORD FAR *nbytes_out);

/* ---- shared state & utilities (main.c) ---- */
extern HINSTANCE g_hinst;
extern W32S16_INFO g_info;
extern BOOL g_session_up;
extern DWORD g_proc_count;

void w32s_zero(void FAR *p, WORD n);
void w32s_copy(void FAR *dst, const void FAR *src, WORD n);
WORD w32s_slen(LPCSTR s);
char w32s_upper(char c);

/* ---- vxd.c: W32S.386 session, flat selectors, W32SKRNL loader ---- */
BOOL  vxd_session_start(void);
void  vxd_session_stop(void);
DWORD vxd_alloc16(DWORD lin_addr, DWORD size, DWORD type, DWORD prot);
BOOL  vxd_register_krnl(DWORD exc_buf_lin, DWORD exc_entry_w32);
void  vxd_proc_end(void);
BOOL  vxd_load_w32skrnl(LPCSTR path);

/* ---- modtab.c: synthetic 16-bit NE module tables & resource handlers ---- */
HINSTANCE modtab_create(LPCSTR modname, LPCSTR filepath, DWORD w32_base,
                        const W32S_RSRC_DESC FAR *rsrcs, WORD nrsrcs);
BOOL  modtab_destroy(HINSTANCE hInst);
void  modtab_destroy_all(void);
BOOL  modtab_hook_exe_rsrc(HINSTANCE hExeInst, WORD rsrc_type,
                           DWORD w32_data_addr, DWORD data_size);
void  modtab_unhook_exe_all(void);
BOOL  modtab_patch_exe_path(HINSTANCE hExeInst, LPCSTR win32_path);
HGLOBAL W32S16API W32S_RsrcHandler(HGLOBAL hMem, HINSTANCE hInst, HRSRC hRsrc);
HGLOBAL W32S16API W32S_ExeRsrcHandler(HGLOBAL hMem, HINSTANCE hInst, HRSRC hRsrc);

/* ---- thunk.c: 16-bit stack aliases, 32->16 dispatch, 16->32 callbacks ---- */
void    thunk_init(void);
void    thunk_shutdown(void);
void    thunk_set_thread_stack(DWORD esp32, WORD teb_fs);
FARPROC thunk_cb16_alloc(DWORD target32, WORD nwords16, WORD mode, WORD teb_fs);
BOOL    thunk_cb16_free(FARPROC cb16);
void    thunk_cb16_dead(DWORD from, DWORD to);
DWORD   thunk_call32(DWORD target32, DWORD esp32, const DWORD FAR *args,
                     WORD nargs, WORD teb_fs);

/* ---- exported procedures (main.c; UNVERIFIED names/ordinals) ---- */
BOOL      W32S16API W32S16_InitSession(void);
void      W32S16API W32S16_EndSession(void);
BOOL      W32S16API W32S16_GetInfo(W32S16_INFO FAR *out);
BOOL      W32S16API W32S16_LoadKrnl(LPCSTR path);
BOOL      W32S16API W32S16_RegisterKrnl(DWORD exc_buf_lin, DWORD exc_entry_w32);
BOOL      W32S16API W32S16_VxdCall(W32S_REGS FAR *regs);
DWORD     W32S16API W32S16_VxdAlloc(DWORD lin_addr, DWORD size, DWORD type, DWORD prot);
BOOL      W32S16API W32S16_StartProcess(HINSTANCE hExeInst, LPCSTR win32_path);
void      W32S16API W32S16_EndProcess(void);
WORD      W32S16API W32S16_GetTdbName(WORD hInst, LPSTR out9);
BOOL      W32S16API W32S16_ReadPdbFcb(WORD FAR *out8);
HINSTANCE W32S16API W32S16_CreateDllModule(LPCSTR modname, LPCSTR filepath,
                                           DWORD w32_base,
                                           const W32S_RSRC_DESC FAR *rsrcs,
                                           WORD nrsrcs);
BOOL      W32S16API W32S16_DestroyDllModule(HINSTANCE hInst);
BOOL      W32S16API W32S16_HookExeResource(HINSTANCE hExeInst, WORD rsrc_type,
                                           DWORD w32_data_addr, DWORD data_size);
BOOL      W32S16API W32S16_PatchExePath(HINSTANCE hExeInst, LPCSTR win32_path);
DWORD     W32S16API W32S16_Call32(DWORD target32, DWORD esp32,
                                  const DWORD FAR *args, WORD nargs, WORD teb_fs);
FARPROC   W32S16API W32S16_AllocCallback16(DWORD target32, WORD nwords16,
                                           WORD mode, WORD teb_fs);
BOOL      W32S16API W32S16_FreeCallback16(FARPROC cb16);
void      W32S16API W32S16_SetThreadStack(DWORD esp32, WORD teb_fs);

/* KERNEL.184 and 185 (the SDK; not in OpenWatcom's windows.h) */
DWORD WINAPI GlobalDOSAlloc(DWORD);
UINT WINAPI GlobalDOSFree(UINT);

#endif /* W16_WIN32S16_H */
