/*
 * w32skrnl.h - w16's clean-room W32SKRNL.DLL (32-bit Win32s kernel).
 *
 * Sources:
 *   - Observed W32S.386 PM API (device 002Dh) and Win32s memory/exception
 *     behaviour on Windows 3.1: ARCHITECTURE.md 12.18-12.20 and
 *     win386/vxd/w32s.c.
 *   - Documented Win32 KERNEL32 APIs and structures: Win32 SDK and
 *     Microsoft PE/COFF specification (also tools/mkpe.py).
 *   - First Win32 test programs: tests/win32s/w32m.c, w32f.c, w32t.c.
 *
 * Flat memory model (observed in ARCHITECTURE.md 12.20):
 *   WIN32S16.DLL builds flat 32-bit code and data LDT selectors with base
 *   FFFF0000h and limit 4 GB, so a Win32 address is linear + 10000h and a
 *   linear address is Win32 - 10000h. Win32 00000000h-0000FFFFh maps to
 *   linear FFFF0000h-FFFFFFFFh (not present). W32S.386's PM API takes
 *   linear addresses unless noted as Win32 addresses.
 */
#ifndef W32SKRNL_H
#define W32SKRNL_H

typedef unsigned char       u8;
typedef unsigned short      u16;
typedef unsigned int        u32;
typedef signed char         s8;
typedef signed short        s16;
typedef signed int          s32;

#ifndef NULL
#define NULL ((void *)0)
#endif

#define W32_STATIC_ASSERT(name, cond) typedef char w32_sa_##name[(cond) ? 1 : -1]

/* Win32 <-> linear address conversion (flat selector base FFFF0000h) */
#define W32_FLAT_BIAS       0x10000u
#define W32_TO_LIN(a)       ((u32)(a) - W32_FLAT_BIAS)
#define LIN_TO_W32(a)       ((u32)(a) + W32_FLAT_BIAS)

/* Win32 standard calling convention for exported KERNEL32 functions */
#define W32API              __stdcall

#define PAGE_SIZE           4096u
#define ALLOC_GRAN          65536u
#define INVALID_HANDLE_VAL  0xFFFFFFFFu

/* ---- Win32 memory constants (Win32 SDK) ---- */
#define MEM_COMMIT          0x00001000u
#define MEM_RESERVE         0x00002000u
#define MEM_DECOMMIT        0x00004000u
#define MEM_RELEASE         0x00008000u
#define MEM_FREE            0x00010000u
#define MEM_PRIVATE         0x00020000u
#define MEM_MAPPED          0x00040000u
#define MEM_IMAGE           0x01000000u

/* Win32s internal VirtualAlloc flag (observed in 12.20 / w32s.c):
 * system memory allocated outside the Win32 user arena. */
#define W32S_MEM_SYSTEM     0x80000000u

#define PAGE_NOACCESS           0x01u
#define PAGE_READONLY           0x02u
#define PAGE_READWRITE          0x04u
#define PAGE_WRITECOPY          0x08u
#define PAGE_EXECUTE            0x10u
#define PAGE_EXECUTE_READ       0x20u
#define PAGE_EXECUTE_READWRITE  0x40u
#define PAGE_EXECUTE_WRITECOPY  0x80u
#define PAGE_GUARD              0x100u
#define PAGE_NOCACHE            0x200u

#define SEC_COMMIT              0x08000000u
#define SEC_IMAGE               0x01000000u
#define SEC_RESERVE             0x04000000u

#define FILE_MAP_COPY           0x0001u
#define FILE_MAP_WRITE          0x0002u
#define FILE_MAP_READ           0x0004u
#define FILE_MAP_ALL_ACCESS     0x000F001Fu

/* Heap flags (Win32 SDK) */
#define HEAP_NO_SERIALIZE           0x00000001u
#define HEAP_GROWABLE               0x00000002u
#define HEAP_GENERATE_EXCEPTIONS    0x00000004u
#define HEAP_ZERO_MEMORY            0x00000008u
#define HEAP_REALLOC_IN_PLACE_ONLY  0x00000010u

/* Global / Local memory flags (Win32 SDK) */
#define GMEM_FIXED          0x0000u
#define GMEM_MOVEABLE       0x0002u
#define GMEM_ZEROINIT       0x0040u
#define GMEM_MODIFY         0x0080u
#define GMEM_DISCARDABLE    0x0100u
#define GMEM_DISCARDED      0x4000u
#define GMEM_LOCKCOUNT      0x00FFu
#define GMEM_INVALID_HANDLE 0x8000u

/* File I/O constants (Win32 SDK) */
#define GENERIC_READ            0x80000000u
#define GENERIC_WRITE           0x40000000u
#define CREATE_NEW              1u
#define CREATE_ALWAYS           2u
#define OPEN_EXISTING           3u
#define OPEN_ALWAYS             4u
#define TRUNCATE_EXISTING       5u
#define FILE_BEGIN              0u
#define FILE_CURRENT            1u
#define FILE_END                2u
#define FILE_TYPE_UNKNOWN       0u
#define FILE_TYPE_DISK          1u
#define FILE_TYPE_CHAR          2u
#define FILE_ATTRIBUTE_READONLY 0x00000001u
#define FILE_ATTRIBUTE_HIDDEN   0x00000002u
#define FILE_ATTRIBUTE_SYSTEM   0x00000004u
#define FILE_ATTRIBUTE_DIRECTORY 0x00000010u
#define FILE_ATTRIBUTE_ARCHIVE  0x00000020u
#define FILE_ATTRIBUTE_NORMAL   0x00000080u
#define STD_INPUT_HANDLE        0xFFFFFFF6u /* (DWORD)-10 */
#define STD_OUTPUT_HANDLE       0xFFFFFFF5u /* (DWORD)-11 */
#define STD_ERROR_HANDLE        0xFFFFFFF4u /* (DWORD)-12 */

/* DLL entry reasons (Win32 SDK) */
#define DLL_PROCESS_DETACH      0u
#define DLL_PROCESS_ATTACH      1u
#define DLL_THREAD_ATTACH       2u
#define DLL_THREAD_DETACH       3u

/* Win32 error codes (Win32 SDK, plus Win32s 1.30c observed codes in 12.20) */
#define ERROR_SUCCESS               0u
#define ERROR_INVALID_FUNCTION      1u
#define ERROR_FILE_NOT_FOUND        2u
#define ERROR_PATH_NOT_FOUND        3u
#define ERROR_TOO_MANY_OPEN_FILES   4u
#define ERROR_ACCESS_DENIED         5u
#define ERROR_INVALID_HANDLE        6u
#define ERROR_NOT_ENOUGH_MEMORY     8u
#define ERROR_INVALID_BLOCK         9u
#define ERROR_BAD_FORMAT            11u
#define ERROR_INVALID_ACCESS        12u
#define ERROR_INVALID_DATA          13u
#define ERROR_OUTOFMEMORY           14u
#define ERROR_NO_MORE_FILES         18u
#define ERROR_SHARING_VIOLATION     32u
#define ERROR_HANDLE_EOF            38u
#define ERROR_NOT_SUPPORTED         50u
#define ERROR_FILE_EXISTS           80u
#define ERROR_INVALID_PARAMETER     87u
#define ERROR_INSUFFICIENT_BUFFER   122u
#define ERROR_MOD_NOT_FOUND         126u
#define ERROR_PROC_NOT_FOUND        127u
#define ERROR_NEGATIVE_SEEK         131u
#define ERROR_DISCARDED             157u
#define ERROR_ALREADY_EXISTS        183u
#define ERROR_ENVVAR_NOT_FOUND      203u
#define ERROR_MORE_DATA             234u
#define ERROR_INVALID_ADDRESS       487u
#define ERROR_NOACCESS              998u
#define ERROR_RESOURCE_DATA_NOT_FOUND 1812u
#define ERROR_RESOURCE_TYPE_NOT_FOUND 1813u
#define ERROR_RESOURCE_NAME_NOT_FOUND 1814u
#define ERROR_RESOURCE_LANG_NOT_FOUND 1815u

/* NT status codes observed from W32S.386 (12.20 / win386/vxd/w32s.c) */
#define STATUS_SUCCESS                  0x00000000u
#define STATUS_ACCESS_VIOLATION         0xC0000005u
#define STATUS_INVALID_PARAMETER        0xC000000Du
#define STATUS_NO_MEMORY                0xC0000017u
#define STATUS_CONFLICTING_ADDRESSES    0xC0000018u
#define STATUS_ILLEGAL_INSTRUCTION      0xC000001Du
#define STATUS_NONCONTINUABLE_EXCEPTION 0xC0000025u
#define STATUS_ARRAY_BOUNDS_EXCEEDED    0xC000008Cu
#define STATUS_INTEGER_DIVIDE_BY_ZERO   0xC0000094u
#define STATUS_INTEGER_OVERFLOW         0xC0000095u
#define STATUS_PRIVILEGED_INSTRUCTION   0xC0000096u
#define STATUS_INSUFFICIENT_RESOURCES   0xC000009Au
#define STATUS_MEMORY_NOT_ALLOCATED     0xC00000A0u
#define STATUS_STACK_OVERFLOW           0xC00000FDu
#define STATUS_BREAKPOINT               0x80000003u
#define STATUS_SINGLE_STEP              0x80000004u

/* SEH constants (Win32 SDK) */
#define EXCEPTION_NONCONTINUABLE        0x01u
#define EH_NONCONTINUABLE               0x01u
#define EH_UNWINDING                    0x02u
#define EH_EXIT_UNWIND                  0x04u
#define EH_STACK_INVALID                0x08u
#define EH_NESTED_CALL                  0x10u
#define EXCEPTION_MAXIMUM_PARAMETERS    15u

#define EXC_CONTINUE_EXECUTION          0u  /* ExceptionContinueExecution */
#define EXC_CONTINUE_SEARCH             1u  /* ExceptionContinueSearch */
#define EXC_NESTED_EXCEPTION            2u  /* ExceptionNestedException */
#define EXC_COLLIDED_UNWIND             3u  /* ExceptionCollidedUnwind */

#define EXCEPTION_EXECUTE_HANDLER       1
#define EXCEPTION_CONTINUE_SEARCH       0
#define EXCEPTION_CONTINUE_EXECUTION    (-1)

#define CONTEXT_i386                    0x00010000u
#define CONTEXT_CONTROL                 (CONTEXT_i386 | 0x01u)
#define CONTEXT_INTEGER                 (CONTEXT_i386 | 0x02u)
#define CONTEXT_SEGMENTS                (CONTEXT_i386 | 0x04u)
#define CONTEXT_FLOATING_POINT          (CONTEXT_i386 | 0x08u)
#define CONTEXT_DEBUG_REGISTERS         (CONTEXT_i386 | 0x10u)
#define CONTEXT_FULL                    (CONTEXT_CONTROL | CONTEXT_INTEGER | CONTEXT_SEGMENTS)

#define TLS_OUT_OF_INDEXES              0xFFFFFFFFu

/* ---- Win32 documented structures ---- */

struct w32_mbi {
    void   *BaseAddress;
    void   *AllocationBase;
    u32     AllocationProtect;
    u32     RegionSize;
    u32     State;
    u32     Protect;
    u32     Type;
};
W32_STATIC_ASSERT(mbi_size, sizeof(struct w32_mbi) == 0x1C);

struct w32_float_save {
    u32     ControlWord;
    u32     StatusWord;
    u32     TagWord;
    u32     ErrorOffset;
    u32     ErrorSelector;
    u32     DataOffset;
    u32     DataSelector;
    u8      RegisterArea[80];
    u32     Cr0NpxState;
};
W32_STATIC_ASSERT(float_save_size, sizeof(struct w32_float_save) == 112);

/* x86 Win32 CONTEXT: matches W32S.386 14h (Dr0 at +0x04) and 15h (FloatSave at +0x1C) */
struct w32_context {
    u32     ContextFlags;       /* +0x00 */
    u32     Dr0;                /* +0x04 */
    u32     Dr1;                /* +0x08 */
    u32     Dr2;                /* +0x0C */
    u32     Dr3;                /* +0x10 */
    u32     Dr6;                /* +0x14 */
    u32     Dr7;                /* +0x18 */
    struct w32_float_save FloatSave; /* +0x1C..+0x8B (112 bytes; FNSAVE is 108) */
    u32     SegGs;              /* +0x8C */
    u32     SegFs;              /* +0x90 */
    u32     SegEs;              /* +0x94 */
    u32     SegDs;              /* +0x98 */
    u32     Edi;                /* +0x9C */
    u32     Esi;                /* +0xA0 */
    u32     Ebx;                /* +0xA4 */
    u32     Edx;                /* +0xA8 */
    u32     Ecx;                /* +0xAC */
    u32     Eax;                /* +0xB0 */
    u32     Ebp;                /* +0xB4 */
    u32     Eip;                /* +0xB8 */
    u32     SegCs;              /* +0xBC */
    u32     EFlags;             /* +0xC0 */
    u32     Esp;                /* +0xC4 */
    u32     SegSs;              /* +0xC8 */
};
W32_STATIC_ASSERT(context_size, sizeof(struct w32_context) == 0xCC);

struct w32_exc_record {
    u32     ExceptionCode;
    u32     ExceptionFlags;
    struct w32_exc_record *ExceptionRecord;
    void   *ExceptionAddress;
    u32     NumberParameters;
    u32     ExceptionInformation[EXCEPTION_MAXIMUM_PARAMETERS];
};

struct w32_exc_ptrs {
    struct w32_exc_record  *ExceptionRecord;
    struct w32_context     *ContextRecord;
};

typedef u32 (__cdecl *w32_seh_handler)(struct w32_exc_record *er, void *frame,
                                       struct w32_context *ctx, void *dc);
typedef s32 (W32API *w32_ufilter_fn)(struct w32_exc_ptrs *ep);

/* SEH registration frame on the thread stack, chained from FS:[0] (w32mx.asm) */
struct w32_seh_frame {
    struct w32_seh_frame   *next;
    w32_seh_handler         handler;
};

/* Thread Information Block (TIB) addressed by FS (Win32 x86) */
struct w32_tib {
    struct w32_seh_frame   *ExceptionList;  /* FS:[0x00] */
    void                   *StackBase;      /* FS:[0x04] */
    void                   *StackLimit;     /* FS:[0x08] */
    void                   *SubSystemTib;   /* FS:[0x0C] */
    u32                     FiberData;      /* FS:[0x10] */
    void                   *ArbitrarySlot;  /* FS:[0x14] */
    struct w32_tib         *Self;           /* FS:[0x18] */
    u32                     Reserved1;      /* FS:[0x1C] */
    u32                     ProcessId;      /* FS:[0x20] */
    u32                     ThreadId;       /* FS:[0x24] */
    u32                     Reserved2;      /* FS:[0x28] */
    void                  **TlsArray;       /* FS:[0x2C] */
    u32                     Reserved3;      /* FS:[0x30] */
    u32                     LastErrorValue; /* FS:[0x34] */
    u32                     Reserved4[72];  /* up to 158h bytes, as Win32s's */
};

struct w32_system_info {
    u32     dwOemId;
    u32     dwPageSize;
    void   *lpMinimumApplicationAddress;
    void   *lpMaximumApplicationAddress;
    u32     dwActiveProcessorMask;
    u32     dwNumberOfProcessors;
    u32     dwProcessorType;
    u32     dwAllocationGranularity;
    u16     wProcessorLevel;
    u16     wProcessorRevision;
};

struct w32_startup_info {
    u32     cb;
    char   *lpReserved;
    char   *lpDesktop;
    char   *lpTitle;
    u32     dwX;
    u32     dwY;
    u32     dwXSize;
    u32     dwYSize;
    u32     dwXCountChars;
    u32     dwYCountChars;
    u32     dwFillAttribute;
    u32     dwFlags;
    u16     wShowWindow;
    u16     cbReserved2;
    u8     *lpReserved2;
    u32     hStdInput;
    u32     hStdOutput;
    u32     hStdError;
};

struct w32_osversion_info {
    u32     dwOSVersionInfoSize;
    u32     dwMajorVersion;
    u32     dwMinorVersion;
    u32     dwBuildNumber;
    u32     dwPlatformId;
    char    szCSDVersion[128];
};

struct w32_crit_sec {
    void   *DebugInfo;
    s32     LockCount;
    s32     RecursionCount;
    u32     OwningThread;
    u32     LockSemaphore;
    u32     SpinCount;
};

/* ---- W32S.386 fault buffer (observed in 12.20 / win386/vxd/w32s.c) ---- */
#pragma pack(1)
struct w32s_client_regs {
    u32 edi, esi, ebp, esp0, ebx, edx, ecx, eax, error, eip;
    u16 cs, p1;
    u32 eflags, esp;
    u16 ss, p2, es, p3, ds, p4, fs, p5, gs, p6;
    u32 alt_eip;
    u16 alt_cs, p7;
    u32 alt_eflags, alt_esp;
    u16 alt_ss, p8, alt_es, p9, alt_ds, p10, alt_fs, p11, alt_gs, p12;
};

struct w32s_fault_buf {
    u32                     vec;    /* +0x00 */
    struct w32s_client_regs regs;   /* +0x04..+0x6F (0x6C bytes) */
    u32                     cr2;    /* +0x70 */
    u32                     dr6;    /* +0x74 */
};
#pragma pack()
W32_STATIC_ASSERT(client_regs_size, sizeof(struct w32s_client_regs) == 0x6C);
W32_STATIC_ASSERT(fault_buf_size, sizeof(struct w32s_fault_buf) == 0x78);

/* ---- PE/COFF structures (Microsoft PE/COFF specification, tools/mkpe.py) ---- */
#pragma pack(1)
struct pe_dos_hdr {
    u16 e_magic;        /* "MZ" = 0x5A4D */
    u16 e_res[29];
    u32 e_lfanew;       /* +0x3C: file offset of "PE\0\0" */
};

struct pe_file_hdr {
    u16 Machine;                /* 0x014C = i386 */
    u16 NumberOfSections;
    u32 TimeDateStamp;
    u32 PointerToSymbolTable;
    u32 NumberOfSymbols;
    u16 SizeOfOptionalHeader;
    u16 Characteristics;
};

struct pe_data_dir {
    u32 VirtualAddress;
    u32 Size;
};

struct pe_opt_hdr {
    u16 Magic;                  /* 0x010B = PE32 */
    u8  MajorLinkerVersion;
    u8  MinorLinkerVersion;
    u32 SizeOfCode;
    u32 SizeOfInitializedData;
    u32 SizeOfUninitializedData;
    u32 AddressOfEntryPoint;
    u32 BaseOfCode;
    u32 BaseOfData;
    u32 ImageBase;
    u32 SectionAlignment;
    u32 FileAlignment;
    u16 MajorOperatingSystemVersion;
    u16 MinorOperatingSystemVersion;
    u16 MajorImageVersion;
    u16 MinorImageVersion;
    u16 MajorSubsystemVersion;
    u16 MinorSubsystemVersion;
    u32 Win32VersionValue;
    u32 SizeOfImage;
    u32 SizeOfHeaders;
    u32 CheckSum;
    u16 Subsystem;
    u16 DllCharacteristics;
    u32 SizeOfStackReserve;
    u32 SizeOfStackCommit;
    u32 SizeOfHeapReserve;
    u32 SizeOfHeapCommit;
    u32 LoaderFlags;
    u32 NumberOfRvaAndSizes;
    struct pe_data_dir DataDirectory[16];
};

struct pe_nt_hdrs {
    u32                 Signature;      /* "PE\0\0" = 0x00004550 */
    struct pe_file_hdr  FileHeader;
    struct pe_opt_hdr   OptionalHeader;
};

struct pe_sec_hdr {
    u8  Name[8];
    u32 VirtualSize;
    u32 VirtualAddress;
    u32 SizeOfRawData;
    u32 PointerToRawData;
    u32 PointerToRelocations;
    u32 PointerToLinenumbers;
    u16 NumberOfRelocations;
    u16 NumberOfLinenumbers;
    u32 Characteristics;
};

struct pe_export_dir {
    u32 Characteristics;
    u32 TimeDateStamp;
    u16 MajorVersion;
    u16 MinorVersion;
    u32 Name;
    u32 Base;
    u32 NumberOfFunctions;
    u32 NumberOfNames;
    u32 AddressOfFunctions;
    u32 AddressOfNames;
    u32 AddressOfNameOrdinals;
};

struct pe_import_desc {
    u32 OriginalFirstThunk;
    u32 TimeDateStamp;
    u32 ForwarderChain;
    u32 Name;
    u32 FirstThunk;
};

struct pe_rsrc_dir {
    u32 Characteristics;
    u32 TimeDateStamp;
    u16 MajorVersion;
    u16 MinorVersion;
    u16 NumberOfNamedEntries;
    u16 NumberOfIdEntries;
};

struct pe_rsrc_entry {
    u32 Name;
    u32 OffsetToData;
};

struct pe_rsrc_data {
    u32 OffsetToData;
    u32 Size;
    u32 CodePage;
    u32 Reserved;
};
#pragma pack()

W32_STATIC_ASSERT(pe_sec_size, sizeof(struct pe_sec_hdr) == 40);
W32_STATIC_ASSERT(pe_nt_size, sizeof(struct pe_nt_hdrs) == 0xF8);

#define PE_DIR_EXPORT       0u
#define PE_DIR_IMPORT       1u
#define PE_DIR_RESOURCE     2u
#define PE_DIR_BASERELOC    5u

#define PE_FILE_DLL         0x2000u
#define PE_SCN_DISCARDABLE  0x02000000u
#define PE_SCN_MEM_EXECUTE  0x20000000u
#define PE_SCN_MEM_READ     0x40000000u
#define PE_SCN_MEM_WRITE    0x80000000u

/* ---- W32S.386 register block for PM API calls ---- */
struct w32s_vxd_regs {
    u32 eax;        /* +0x00 */
    u32 ebx;        /* +0x04 */
    u32 ecx;        /* +0x08 */
    u32 edx;        /* +0x0C */
    u32 esi;        /* +0x10 */
    u32 edi;        /* +0x14 */
    u32 eflags;     /* +0x18 */
};

/* ---- WIN32S16 <-> W32SKRNL bootstrap and thunk contract ----
 *
 * UNVERIFIED: the exact binary interface between WIN32S16.DLL and
 * W32SKRNL.DLL (entry points, thunk table layout, and process startup
 * block) has not been observed on Windows 3.1. Only W32SKRNL's calls to
 * W32S.386 (12.20) and WIN32S16's 16-bit KERNEL/USER calls were observed.
 * A run-time hook on WIN32S16's 16-to-32 transition and 32-to-16 thunks
 * under Windows 3.1 (e.g. via VXY) would settle the exact layout.
 */
struct w32s_win16_ops {
    /* DOS file operations (return DOS handle or 0xFFFFFFFF on failure) */
    u32 (__cdecl *file_open)(const char *path, u32 access_mode, u32 *dos_err);
    u32 (__cdecl *file_create)(const char *path, u32 attr, u32 *dos_err);
    u32 (__cdecl *file_read)(u32 dos_h, void *buf, u32 len, u32 *dos_err);
    u32 (__cdecl *file_write)(u32 dos_h, const void *buf, u32 len, u32 *dos_err);
    u32 (__cdecl *file_seek)(u32 dos_h, s32 off, u32 origin, u32 *dos_err);
    u32 (__cdecl *file_close)(u32 dos_h, u32 *dos_err);
    u32 (__cdecl *file_delete)(const char *path, u32 *dos_err);
    u32 (__cdecl *file_attr)(const char *path, u32 set, u32 val, u32 *dos_err);
    u32 (__cdecl *file_dup)(u32 dos_h, u32 *dos_err);
    u32 (__cdecl *file_commit)(u32 dos_h, u32 *dos_err);

    /* 16-bit Windows KERNEL / USER services */
    u32 (__cdecl *get_version)(void);
    u32 (__cdecl *get_tick_count)(void);
    u32 (__cdecl *get_win_dir)(char *buf, u32 n);
    u32 (__cdecl *get_sys_dir)(char *buf, u32 n);
    u32 (__cdecl *get_cur_dir)(char *buf, u32 n);
    u32 (__cdecl *set_cur_dir)(const char *path);
    void (__cdecl *yield)(void);
    void (__cdecl *output_debug_string)(const char *s);
    void (__cdecl *fatal_app_exit)(const char *s);

    /* 16-bit synthetic NE module table for Win32 DLLs (TK83 / 12.20) and exit */
    u32 (__cdecl *register_dll16)(const char *name, u32 pe_base);
    void (__cdecl *unregister_dll16)(u32 hinst16);
    void (__cdecl *exit_task)(u32 exit_code);
};

struct w32s_boot_info {
    u32     size;               /* sizeof(struct w32s_boot_info) */
    u32     vxd_thunk_off;      /* offset of VxD PM API call thunk */
    u32     vxd_thunk_sel;      /* 16-bit CS of thunk, or 0 for 32-bit fn */
    u16     flat_cs;            /* flat 32-bit CS selector (base FFFF0000h) */
    u16     flat_ds;            /* flat 32-bit DS selector (base FFFF0000h) */
    u32     kernel_dos_proc;    /* 16-bit seg:off of KERNEL DOS proc (01h ESI) */
    u32     cur_tdb_ptr;        /* 16-bit seg:off of THHOOK+10h CurTDB (01h EDI) */
    u32     arena_base;         /* linear Win32 arena base from 1Ah ECX */
    u32     krnl_base;          /* Win32 load base of W32SKRNL.DLL */
    const struct w32s_win16_ops *win16;     /* set by W32S_Init from the below */
    /* w16's WIN32S16 <-> W32SKRNL contract (both w16's; Microsoft's is
       not this): the Win32 address of WIN32S16's __stdcall 32 -> 16 call
       (thunk32_api16_std, W32S_CALL16 *), and the 16:16 addresses of its
       services (W16OP_*), each a FAR PASCAL function of DWORD arguments */
    u32     call16;
    u32     nops16;
    u32     ops16[64];       /* (W16OP_COUNT used; room to grow) */
};

/* the services' order in ops16 (WIN32S16's ops16.c has the same) */
enum {
    W16OP_OPEN, W16OP_CREATE, W16OP_READ, W16OP_WRITE, W16OP_SEEK, W16OP_CLOSE,
    W16OP_DELETE, W16OP_ATTR, W16OP_DUP, W16OP_COMMIT, W16OP_VERSION, W16OP_TICKS,
    W16OP_WINDIR, W16OP_SYSDIR, W16OP_CURDIR, W16OP_SETDIR, W16OP_YIELD,
    W16OP_DEBUGSTR, W16OP_FATAL, W16OP_REGDLL, W16OP_UNREGDLL, W16OP_FSSEL,
    W16OP_GETPROC16, W16OP_PTR16, W16OP_FREEPTR16, W16OP_CB16, W16OP_SETFS,
    W16OP_FLAT16, W16OP_DOS, W16OP_CLOCKS, W16OP_CBDEAD,
    W16OP_COUNT
};

struct w32s_proc_params {
    u32     size;               /* sizeof(struct w32s_proc_params) */
    const char *exe_path;       /* full DOS path of Win32 EXE */
    const char *cmdline;        /* full command line (program + args) */
    const char *env_block;      /* double-NUL-terminated ANSI environment */
    u16     htask16;            /* 16-bit HTASK of WIN32S.EXE instance */
    u16     pdb_sel;            /* 16-bit PDB/PSP selector of task */
    u16     show_cmd;           /* nCmdShow from WinExec/LoadModule */
    u16     hinst16;            /* WIN32S.EXE's instance (the program's windows') */
    void   *stack_base;         /* top of Win32 stack (for TIB) */
    void   *stack_limit;        /* bottom of Win32 stack (for TIB) */
};

/* ---- Internal kernel state structures (no fixed limits: linked lists) ---- */

struct w32_module {
    struct w32_module  *next;
    u32                 base;       /* Win32 load base */
    u32                 size;       /* SizeOfImage */
    u32                 entry;      /* Win32 AddressOfEntryPoint (or 0) */
    u32                 img_num;    /* image number passed to W32S 04h/05h */
    u32                 vxd_handle; /* return value from W32S 04h */
    u32                 mark;       /* (loader.c's sweep) */
    u32                 is_dll;
    u32                 hinst16;    /* 16-bit synthetic module instance, or 0 */
    u32                 owner_pid;  /* 0 = shared/system */
    u32                 rec[8];     /* image record handed to W32S 04h */
    char               *path;       /* full DOS path (sys_alloc) */
    char               *name;       /* base file name (points into path) */
};

struct w32_mapping {
    struct w32_mapping *next;
    u32                 vxd_id;     /* mapping number from W32S 0Dh */
    u32                 refcount;   /* open handles referencing this mapping */
    u32                 protect;
    u32                 size_lo;
    u32                 size_hi;
    char               *name;       /* optional name (sys_alloc), or NULL */
};

struct w32_view {
    struct w32_view    *next;
    u32                 w32_addr;   /* Win32 base address of view */
    u32                 lin_addr;   /* linear base address of view */
    u32                 size;
    u32                 owner_pid;
};

#define HND_FREE        0u
#define HND_FILE        1u
#define HND_MAPPING     2u
#define HND_STD         3u

struct w32_handle {
    u32                 kind;
    u32                 owner_pid;
    u32                 dos_h;      /* HND_FILE / HND_STD */
    u32                 access;
    struct w32_mapping *map;        /* HND_MAPPING */
};

struct w32_process {
    struct w32_process *next;
    u32                 pid;
    u32                 tid;
    u16                 htask16;
    u16                 pdb_sel;
    u16                 show_cmd;
    u16                 flags;          /* W32P_* */
    u16                 hinst16;        /* its WIN32S.EXE's instance: its
                                           windows' and classes' */
    u16                 pad16;
    struct w32_module  *exe_mod;
    void               *process_heap;
    char               *cmdline;
    char               *env_block;
    u32                 env_size;
    u32                 error_mode;
    u32                 std_in;
    u32                 std_out;
    u32                 std_err;
    w32_ufilter_fn      ufilter;
    struct w32_tib      tib;
    /* Dynamic TLS table (doubles when full: zero-one-infinity) */
    void              **tls_vals;
    u32                 tls_cap;
};

/* w32_process.flags */
#define W32P_ENDING     0x0002u     /* its DLLs have been told (file.c) */
#define W32P_UT_LOADED  0x0001u     /* a Universal Thunk has loaded its 16-bit DLL (ut.c) */

/* ---- Global kernel state (vxd.c / file.c / exc.c) ---- */
extern struct w32s_boot_info    w32s_boot;
extern struct w32s_fault_buf    w32s_fault_buf;
/* the current process: the one whose task runs (file.c w32s_cur_proc_ref:
   KERNEL's current TDB read at each use). It was one variable, set as a
   process started and moved to the list's next at an end: with two Win32
   programs, one's end left the other calling with the wrong process (its
   TLS, heap and handles), and Photoshop 4.0.1 faulted after W32UT ended */
extern struct w32_process      *w32s_cur_proc_var;
struct w32_process **w32s_cur_proc_ref(void);
#define w32s_cur_proc           (*w32s_cur_proc_ref())
extern int                      w32s_initialized;

/* ---- Assembly helpers (entry.asm) ---- */
void __cdecl w32s_exc_entry(void);
void __cdecl w32s_resume_context(const struct w32_context *ctx);
void __cdecl w32s_vxd_call_asm(u32 off, u32 sel, struct w32s_vxd_regs *r);
u32  __cdecl w32s_fs_get(u32 off);
void __cdecl w32s_fs_set(u32 off, u32 val);
u32  __cdecl w32s_get_cs(void);
u32  __cdecl w32s_get_ds(void);
u32  __cdecl w32s_get_es(void);
u32  __cdecl w32s_get_fs(void);
u32  __cdecl w32s_get_gs(void);
u32  __cdecl w32s_get_ss(void);
u32  __cdecl w32s_seh_call(w32_seh_handler fn, struct w32_exc_record *er,
                           void *frame, struct w32_context *ctx, void *dc);
void __cdecl w32s_debug_break(void);
u32  __cdecl w32s_call_dllmain(u32 entry, u32 hinst, u32 reason, u32 reserved);
u32  __cdecl w32s_call_exe_entry(u32 entry);
s32  __cdecl w32s_interlocked_inc(volatile s32 *p);
s32  __cdecl w32s_interlocked_dec(volatile s32 *p);
s32  __cdecl w32s_interlocked_xchg(volatile s32 *p, s32 v);

/* ---- Utility helpers (vxd.c) ---- */
void *k_memset(void *dst, int c, u32 n);
void *k_memcpy(void *dst, const void *src, u32 n);
void *k_memmove(void *dst, const void *src, u32 n);
u32   k_strlen(const char *s);
char *k_strcpy(char *dst, const char *src);
int   k_strcmp(const char *a, const char *b);
int   k_stricmp(const char *a, const char *b);
int   k_strnicmp(const char *a, const char *b, u32 n);
u32   ntstatus_to_win32(u32 status);
u32   dos_err_to_win32(u32 dos_err);

/* ---- W32S.386 PM API wrappers (vxd.c) ---- */
int  vxd_call(struct w32s_vxd_regs *r);
int  vxd_register_kernel(u32 fault_lin, u32 exc_w32, u16 flat_cs, u16 flat_ds,
                         u32 dos_proc, u32 curtdb_ptr);
void vxd_unregister_kernel(void);
u32  vxd_virtual_alloc(u32 lin, u32 size, u32 type, u32 prot, u32 *out_lin);
u32  vxd_virtual_free(u32 lin, u32 size, u32 free_type, u32 *out_ok);
u32  vxd_virtual_protect(u32 lin, u32 size, u32 new_prot, u32 *old_prot, u32 *out_ok);
u32  vxd_virtual_query(u32 lin, struct w32_mbi *mbi, u32 len, u32 *out_bytes);
void vxd_lock_shared(u32 rec, u32 lin, u32 task);
u32  vxd_register_image(u32 *rec_w32, u32 pe_w32, u32 img_num, u32 proc_w32);
int  vxd_load_section(u32 lin_addr, u32 vsize, u32 raw_size, u32 sh_w32);
void vxd_unload_image(u32 lin_base, u32 w32_base, u32 img_num);
u32  vxd_create_mapping(u32 *out_id, u32 cookie, u32 *size_pair, u32 prot,
                        u32 sec_flags, u32 dos_h, u32 pdb_sel);
u32  vxd_close_mapping(u32 id, u32 *out_cookie);
u32  vxd_map_view(u32 id, u32 off_lo, u32 off_hi, u32 bytes, u32 access,
                  u32 prot, u32 *out_lin, u32 *out_mapped);
u32  vxd_unmap_view_query(u32 lin, u32 *out_size);
u32  vxd_unmap_view_end(u32 lin, u32 w32);
void vxd_debug_regs(u32 thread, struct w32_context *ctx, u32 set_mode);
void vxd_fpu_state(u32 thread, u32 frame_or_ctx, u32 ecx_mode, u32 edx_flag);
void vxd_process_start(u32 proc_w32);
void vxd_process_end(void);

/* ---- Internal subsystem entry points ---- */
int   sys_heap_init(void);
void  sys_heap_shutdown(void);
void *sys_alloc(u32 size);
void *sys_zalloc(u32 size);
void  sys_free(void *p);
char *sys_strdup(const char *s);
void  heap_cleanup_process(struct w32_process *p);

void  vm_cleanup_process(u32 pid);
int   vm_is_view(u32 w32);
void  vm_close_mapping_obj(struct w32_mapping *m);

void  loader_init(u32 krnl_base);
struct w32_module *loader_load_pe(const char *path, int is_exe);
void  loader_cleanup_process(u32 pid);

u32   handle_alloc(u32 kind, u32 owner_pid, u32 dos_h, u32 access,
                   struct w32_mapping *map);
struct w32_handle *handle_get(u32 h);
void  handle_cleanup_process(u32 pid);

void __cdecl w32s_exc_dispatch(struct w32s_fault_buf *fb);
u32  __cdecl w32s_dll_main(u32 hinst, u32 reason, void *reserved);

/* ---- Exported W32SKRNL bootstrap functions ---- */
u32  W32API W32S_Init(const struct w32s_boot_info *bi);
/* win16.c: the services as w32s_win16_ops, through boot_info's table */
const struct w32s_win16_ops *win16_ops_build(void);
u32  win16_fs_selector(void *base, u32 size);
u32  win16_call(u32 op, u32 n, u32 a0, u32 a1, u32 a2, u32 a3);
/* a DOS call through WIN32S16 (op_dos): registers, two buffers of up to
   512 bytes (mode 1 DS:DX the first, 2 DS:SI the first, 4 ES:DI the
   second, 8 the second the DTA); CF the result */
struct w16_dosreq {
    u16 ax, bx, cx, dx, si, di, flags, mode;
    u32 buf1, len1, buf2, len2;
};
u32  win16_dos(struct w16_dosreq *q);
/* kernel2.c: a path as Win32s gives DOS ("" the current directory) */
const char *w32_path(const char *p, char *buf, u32 cap);
extern u16 w32s_hinst16;
/* entry.asm: the entry run on a stack of its own; ExitProcess comes back
   to w32s_run_on_stack's caller through w32s_exit_jump */
u32  __cdecl w32s_run_on_stack(u32 entry, u32 stack_top, u16 fs, u32 *frame);
void __cdecl w32s_exit_jump(u32 code, u32 frame);
u32 w32s_run_frame(void);               /* file.c: the current task's program's */
u32  W32API W32S_RunProcess(const struct w32s_proc_params *pp);
u32  W32API W32S_TaskDied(u32 htask16);
void *W32API W32S_SharedHeap(void);
void ut_process_end(u32 pid);
u32  W32API W32S_Instance16(void);
u32  W32API W32S_GetProc16(const char *module, const char *name);
u32  W32API W32S_Call16(u32 target16, u32 nwords, const u16 *words);
u32  W32API W32S_Ptr16(const void *p, u32 len);
void W32API W32S_FreePtr16(u32 p16);
u32  W32API W32S_Callback16(u32 target32, u32 nwords16, u32 mode);
u32  W32API W32S_Callback16Ex(u32 target32, u32 nwords16, u32 mode, u32 data);
u32  W32API W32S_Flat16(u32 p16);
u32  W32API IsDBCSLeadByte(u32 c);      /* kernel32.spec's thunk */
void W32API W32S_Shutdown(void);

/* ---- Exported Win32 KERNEL32 functions ---- */
u32   W32API GetLastError(void);
void  W32API SetLastError(u32 err);

void *W32API VirtualAlloc(void *lpAddress, u32 dwSize, u32 flAllocationType, u32 flProtect);
u32   W32API VirtualFree(void *lpAddress, u32 dwSize, u32 dwFreeType);
u32   W32API VirtualProtect(void *lpAddress, u32 dwSize, u32 flNewProtect, u32 *lpflOldProtect);
u32   W32API VirtualQuery(const void *lpAddress, struct w32_mbi *lpBuffer, u32 dwLength);
void  W32API GetSystemInfo(struct w32_system_info *lpSystemInfo);

u32   W32API CreateFileMappingA(u32 hFile, void *lpAttributes, u32 flProtect,
                                u32 dwMaximumSizeHigh, u32 dwMaximumSizeLow, const char *lpName);
u32   W32API OpenFileMappingA(u32 dwDesiredAccess, u32 bInheritHandle, const char *lpName);
void *W32API MapViewOfFile(u32 hFileMappingObject, u32 dwDesiredAccess,
                           u32 dwFileOffsetHigh, u32 dwFileOffsetLow, u32 dwNumberOfBytesToMap);
void *W32API MapViewOfFileEx(u32 hFileMappingObject, u32 dwDesiredAccess,
                             u32 dwFileOffsetHigh, u32 dwFileOffsetLow,
                             u32 dwNumberOfBytesToMap, void *lpBaseAddress);
u32   W32API UnmapViewOfFile(const void *lpBaseAddress);

u32   W32API IsBadReadPtr(const void *lp, u32 ucb);
u32   W32API IsBadWritePtr(void *lp, u32 ucb);
u32   W32API IsBadCodePtr(const void *lpfn);
u32   W32API IsBadStringPtrA(const char *lpsz, u32 ucchMax);

void *W32API GetProcessHeap(void);
void *W32API HeapCreate(u32 flOptions, u32 dwInitialSize, u32 dwMaximumSize);
u32   W32API HeapDestroy(void *hHeap);
void *W32API HeapAlloc(void *hHeap, u32 dwFlags, u32 dwBytes);
void *W32API HeapReAlloc(void *hHeap, u32 dwFlags, void *lpMem, u32 dwBytes);
u32   W32API HeapFree(void *hHeap, u32 dwFlags, void *lpMem);
u32   W32API HeapSize(void *hHeap, u32 dwFlags, const void *lpMem);
u32   heap_validate(void *hHeap, u32 dwFlags, const void *lpMem);

u32   W32API GlobalAlloc(u32 uFlags, u32 dwBytes);
u32   W32API GlobalReAlloc(u32 hMem, u32 dwBytes, u32 uFlags);
u32   W32API GlobalFree(u32 hMem);
void *W32API GlobalLock(u32 hMem);
u32   W32API GlobalUnlock(u32 hMem);
u32   W32API GlobalSize(u32 hMem);
u32   W32API GlobalFlags(u32 hMem);
u32   W32API GlobalHandle(const void *pMem);

u32   W32API LocalAlloc(u32 uFlags, u32 uBytes);
u32   W32API LocalReAlloc(u32 hMem, u32 uBytes, u32 uFlags);
u32   W32API LocalFree(u32 hMem);
void *W32API LocalLock(u32 hMem);
u32   W32API LocalUnlock(u32 hMem);
u32   W32API LocalSize(u32 hMem);
u32   W32API LocalFlags(u32 hMem);
u32   W32API LocalHandle(const void *pMem);

u32   W32API GetModuleHandleA(const char *lpModuleName);
u32   W32API GetModuleFileNameA(u32 hModule, char *lpFilename, u32 nSize);
u32   W32API LoadLibraryA(const char *lpLibFileName);
u32   W32API LoadLibraryExA(const char *lpLibFileName, u32 hFile, u32 dwFlags);
u32   W32API FreeLibrary(u32 hLibModule);
void *W32API GetProcAddress(u32 hModule, const char *lpProcName);

u32   W32API FindResourceA(u32 hModule, const char *lpName, const char *lpType);
u32   W32API FindResourceExA(u32 hModule, const char *lpType, const char *lpName, u16 wLanguage);
u32   W32API LoadResource(u32 hModule, u32 hResInfo);
void *W32API LockResource(u32 hResData);
u32   W32API SizeofResource(u32 hModule, u32 hResInfo);
u32   W32API FreeResource(u32 hResData);

u32   W32API CreateFileA(const char *lpFileName, u32 dwDesiredAccess, u32 dwShareMode,
                         void *lpSecurityAttributes, u32 dwCreationDisposition,
                         u32 dwFlagsAndAttributes, u32 hTemplateFile);
u32   W32API ReadFile(u32 hFile, void *lpBuffer, u32 nNumberOfBytesToRead,
                      u32 *lpNumberOfBytesRead, void *lpOverlapped);
u32   W32API WriteFile(u32 hFile, const void *lpBuffer, u32 nNumberOfBytesToWrite,
                       u32 *lpNumberOfBytesWritten, void *lpOverlapped);
u32   W32API SetFilePointer(u32 hFile, s32 lDistanceToMove, s32 *lpDistanceToMoveHigh,
                            u32 dwMoveMethod);
u32   W32API GetFileSize(u32 hFile, u32 *lpFileSizeHigh);
u32   W32API GetFileType(u32 hFile);
u32   W32API FlushFileBuffers(u32 hFile);
u32   W32API SetEndOfFile(u32 hFile);
u32   W32API DeleteFileA(const char *lpFileName);
u32   W32API GetFileAttributesA(const char *lpFileName);
u32   W32API CloseHandle(u32 hObject);
u32   W32API DuplicateHandle(u32 hSourceProcessHandle, u32 hSourceHandle,
                             u32 hTargetProcessHandle, u32 *lpTargetHandle,
                             u32 dwDesiredAccess, u32 bInheritHandle, u32 dwOptions);
u32   W32API GetStdHandle(u32 nStdHandle);
u32   W32API SetStdHandle(u32 nStdHandle, u32 hHandle);

char *W32API GetCommandLineA(void);
void  W32API GetStartupInfoA(struct w32_startup_info *lpStartupInfo);
u32   W32API GetVersion(void);
u32   W32API GetVersionExA(struct w32_osversion_info *lpVersionInfo);
u32   W32API GetCurrentProcess(void);
u32   W32API GetCurrentProcessId(void);
u32   W32API GetCurrentThread(void);
u32   W32API GetCurrentThreadId(void);
void  W32API ExitProcess(u32 uExitCode);
u32   W32API TerminateProcess(u32 hProcess, u32 uExitCode);
u32   W32API GetTickCount(void);
void  W32API Sleep(u32 dwMilliseconds);
u32   W32API SetErrorMode(u32 uMode);
u32   W32API GetWindowsDirectoryA(char *lpBuffer, u32 uSize);
u32   W32API GetSystemDirectoryA(char *lpBuffer, u32 uSize);
u32   W32API GetCurrentDirectoryA(u32 nBufferLength, char *lpBuffer);
u32   W32API SetCurrentDirectoryA(const char *lpPathName);
char *W32API GetEnvironmentStrings(void);
u32   W32API GetEnvironmentVariableA(const char *lpName, char *lpBuffer, u32 nSize);
u32   W32API SetEnvironmentVariableA(const char *lpName, const char *lpValue);

u32   W32API TlsAlloc(void);              /* entry.asm: tls_alloc with its caller */
u32   W32API tls_alloc(u32 caller);
void  tls_module_gone(u32 from, u32 to);
void  loader_detach_process(u32 pid);
u32   W32API TlsFree(u32 dwTlsIndex);
void *W32API TlsGetValue(u32 dwTlsIndex);
u32   W32API TlsSetValue(u32 dwTlsIndex, void *lpTlsValue);

void  W32API InitializeCriticalSection(struct w32_crit_sec *lpCriticalSection);
void  W32API DeleteCriticalSection(struct w32_crit_sec *lpCriticalSection);
void  W32API EnterCriticalSection(struct w32_crit_sec *lpCriticalSection);
void  W32API LeaveCriticalSection(struct w32_crit_sec *lpCriticalSection);
s32   W32API InterlockedIncrement(volatile s32 *lpAddend);
s32   W32API InterlockedDecrement(volatile s32 *lpAddend);
s32   W32API InterlockedExchange(volatile s32 *Target, s32 Value);

w32_ufilter_fn W32API SetUnhandledExceptionFilter(w32_ufilter_fn lpTopLevelExceptionFilter);
s32   W32API UnhandledExceptionFilter(struct w32_exc_ptrs *ExceptionInfo);
void  W32API RaiseException(u32 dwExceptionCode, u32 dwExceptionFlags,
                            u32 nNumberOfArguments, const u32 *lpArguments);
void  W32API RtlUnwind(void *TargetFrame, void *TargetIp,
                       struct w32_exc_record *ExceptionRecord, void *ReturnValue);

void  W32API OutputDebugStringA(const char *lpOutputString);
void  W32API DebugBreak(void);
void  W32API FatalAppExitA(u32 uAction, const char *lpMessageText);

s32   W32API lstrlenA(const char *lpString);
char *W32API lstrcpyA(char *lpString1, const char *lpString2);
char *W32API lstrcpynA(char *lpString1, const char *lpString2, s32 iMaxLength);
char *W32API lstrcatA(char *lpString1, const char *lpString2);
s32   W32API lstrcmpA(const char *lpString1, const char *lpString2);
s32   W32API lstrcmpiA(const char *lpString1, const char *lpString2);
s32   W32API MultiByteToWideChar(u32 CodePage, u32 dwFlags, const char *lpMultiByteStr,
                                 s32 cbMultiByte, u16 *lpWideCharStr, s32 cchWideChar);
s32   W32API WideCharToMultiByte(u32 CodePage, u32 dwFlags, const u16 *lpWideCharStr,
                                 s32 cchWideChar, char *lpMultiByteStr, s32 cbMultiByte,
                                 const char *lpDefaultChar, u32 *lpUsedDefaultChar);

#endif /* W32SKRNL_H */
