/*
 * w32sys.h - internal declarations for w16's W32SYS.DLL, the 16-bit Win32s
 * loader and PE-resource library (ARCHITECTURE.md 9.8, 12.20, 12.24, 20.2).
 *
 * Build model: OpenWatcom 16-bit large model, SS != DS (-ml -zu -2 -s -zl),
 * no C runtime. Every exported entry uses W32SYSAPI (__loadds FAR PASCAL) so
 * DS is W32SYS's DGROUP regardless of whether KERNEL, VER.DLL, or another
 * caller invokes it.
 *
 * Sources of facts:
 *   - KERNEL's ExecPE handoff (ordinal 3): kernel/loader.c, tests/apps/tk80.c,
 *     tests/apps/tk80d.c, Pietrek "Windows Internals" ch. 3, ARCHITECTURE.md 9.8.
 *   - VER.DLL's PE resource queries (ordinals 2, 6, 7): shell/ver/ver.c,
 *     tests/ver/vrp.c, tests/ver/mkinputs.py, ARCHITECTURE.md 20.2.
 *   - LoadModule of WIN32S.EXE (module W32SXXXX) with an 8-word lpCmdShow
 *     block copied into PDB:5Ch-6Bh (selector at PDB:62h): kernel/task.c,
 *     ARCHITECTURE.md 12.20, win32s/win32sexe/main.c, win32s/win32s16/main.c.
 *   - PE/COFF image and resource directory format: Microsoft PE/COFF
 *     specification (also tools/mkpe.py and kernel/loader.c).
 *   - 16-bit and 32-bit VS_VERSIONINFO layouts: Windows 3.1 SDK Vol. 3/4,
 *     Win32 SDK, tools/mkver.py, tools/mkpe.py.
 */
#ifndef W16_W32SYS_H
#define W16_W32SYS_H

#include <windows.h>

#define W32SYSAPI __loadds FAR PASCAL

/* ---- Win16 WinExec / LoadModule error codes (SDK Vol. 2, kernel/loader.c) ---- */
#define W32E_NOMEM          0u
#define W32E_NOTFOUND       2u
#define W32E_NOPATH         3u
#define W32E_BADEXE         11u
#define W32E_WIN32          21u     /* requires 32-bit extensions */

/* ---- PE/COFF structures (Microsoft PE/COFF specification, tools/mkpe.py) ---- */
#define PE_MZ_MAGIC         0x5A4Du         /* "MZ" */
#define PE_NT_MAGIC         0x00004550UL    /* "PE\0\0" */
#define PE_MACHINE_I386     0x014Cu
#define PE_OPT_MAGIC_PE32   0x010Bu
#define PE_FILE_DLL         0x2000u
#define PE_DIR_RESOURCE     2u

#define PE_RSRC_HIGH_BIT    0x80000000UL
#define PE_RSRC_OFF_MASK    0x7FFFFFFFUL
#define PE_RT_VERSION       16u

#pragma pack(push, 1)

typedef struct PE_DOS_HDR {
    WORD  e_magic;          /* "MZ" = 0x5A4D */
    WORD  e_res[29];
    DWORD e_lfanew;         /* +3Ch: file offset of "PE\0\0" */
} PE_DOS_HDR;

typedef struct PE_COFF_HDR {
    DWORD sig;              /* "PE\0\0" = 0x00004550 */
    WORD  machine;          /* 0x014C = i386 */
    WORD  num_sections;
    DWORD time_stamp;
    DWORD sym_ptr;
    DWORD num_syms;
    WORD  opt_size;
    WORD  chars;
} PE_COFF_HDR;

typedef struct PE_DATA_DIR {
    DWORD rva;
    DWORD size;
} PE_DATA_DIR;

typedef struct PE_OPT_HDR {
    WORD  magic;            /* 0x010B = PE32 */
    BYTE  lmaj;
    BYTE  lmin;
    DWORD code_size;
    DWORD idata_size;
    DWORD udata_size;
    DWORD entry_rva;
    DWORD code_base;
    DWORD data_base;
    DWORD image_base;
    DWORD sec_align;
    DWORD file_align;
    WORD  os_maj;
    WORD  os_min;
    WORD  img_maj;
    WORD  img_min;
    WORD  sub_maj;
    WORD  sub_min;
    DWORD win32_ver;
    DWORD image_size;
    DWORD headers_size;
    DWORD checksum;
    WORD  subsystem;
    WORD  dll_chars;
    DWORD stk_res;
    DWORD stk_com;
    DWORD heap_res;
    DWORD heap_com;
    DWORD loader_flags;
    DWORD num_rvas;
    PE_DATA_DIR dir[16];
} PE_OPT_HDR;

typedef struct PE_SEC_HDR {
    char  name[8];
    DWORD virt_size;
    DWORD virt_addr;
    DWORD raw_size;
    DWORD raw_ptr;
    DWORD reloc_ptr;
    DWORD line_ptr;
    WORD  num_relocs;
    WORD  num_lines;
    DWORD chars;
} PE_SEC_HDR;

typedef struct PE_RSRC_DIR {
    DWORD chars;
    DWORD time_stamp;
    WORD  major_ver;
    WORD  minor_ver;
    WORD  num_named;
    WORD  num_id;
} PE_RSRC_DIR;

typedef struct PE_RSRC_ENT {
    DWORD name_or_id;       /* bit 31 = 1: offset to PE_RSRC_STR; 0: integer ID */
    DWORD data_or_sub;      /* bit 31 = 1: subdirectory offset; 0: PE_RSRC_DATA offset */
} PE_RSRC_ENT;

typedef struct PE_RSRC_DATA {
    DWORD data_rva;         /* RVA (image-relative) of resource payload */
    DWORD size;             /* byte length of resource payload */
    DWORD code_page;
    DWORD reserved;
} PE_RSRC_DATA;

/*
 * Opaque global block returned by GetPEResourceTable (ordinal 7) and locked
 * for LoadPEResource (ordinal 6) by VER.DLL (shell/ver/ver.c).
 *
 * Layout: W32S_RTABLE_HDR, followed by num_sections W32S_SEC_MAP records
 * (for RVA -> file offset translation), followed by dir_cached bytes of the
 * .rsrc section cached in memory (larger offsets fall back to hFile reads).
 *
 * UNVERIFIED: the internal binary format of the HGLOBAL Microsoft's
 * GetPEResourceTable returns; VER.DLL only locks it, passes it straight to
 * LoadPEResource, unlocks and frees it. Dumping the block on Windows 3.1
 * with Win32s 1.30c would settle whether Microsoft stores raw .rsrc data
 * or a wrapper header there.
 */
#define W32S_RTABLE_MAGIC   0x52323357UL    /* "W32R" */

typedef struct W32S_SEC_MAP {
    DWORD virt_addr;
    DWORD virt_size;
    DWORD raw_ptr;
    DWORD raw_size;
} W32S_SEC_MAP;

typedef struct W32S_RTABLE_HDR {
    DWORD magic;            /* W32S_RTABLE_MAGIC */
    DWORD rsrc_rva;         /* DataDirectory[2].rva */
    DWORD rsrc_size;        /* DataDirectory[2].size */
    DWORD rsrc_foff;        /* file offset of .rsrc start */
    DWORD rsrc_fmax;        /* file bytes available in .rsrc section */
    DWORD num_sections;     /* count of W32S_SEC_MAP entries immediately following */
    DWORD dir_cached;       /* cached bytes of .rsrc after the section map */
} W32S_RTABLE_HDR;

/*
 * Global block whose selector is placed in LoadModule's lpCmdShow[3]
 * (copied by KERNEL into WIN32S.EXE's PDB at offset 62h; ARCHITECTURE.md
 * 12.20, kernel/task.c, win32s/win32sexe/main.c).
 *
 * Followed immediately by the NUL-terminated resolved PE executable path,
 * the NUL-terminated full Win32 command line, and the Pascal-counted DOS
 * command tail (length byte, text, CR, NUL).
 *
 * UNVERIFIED: the exact layout of the block Microsoft's W32SYS.DLL puts at
 * the selector in PDB:62h and the meaning of the other five private words
 * in PDB:60h and PDB:64h-6Bh. Settled by dropping a logging stand-in
 * WIN32S.EXE into Windows 3.1 + Win32s 1.30c and dumping PDB:5Ch-6Bh and
 * the block at selector PDB:62h.
 */
#define W32S_LAUNCH_MAGIC   0x53323357UL    /* "W32S" */

typedef struct W32S_LAUNCH_BLOCK {
    DWORD     cb;           /* total byte size of this block */
    DWORD     magic;        /* W32S_LAUNCH_MAGIC */
    WORD      version;      /* 0x0130 (Win32s 1.30) */
    WORD      cmd_show;     /* nCmdShow passed to WinExec */
    HGLOBAL   h_self;       /* own GMEM_FIXED | GMEM_SHARE handle */
    HGLOBAL   next;         /* next active launch block on W32SYS's list */
    HINSTANCE h_inst;       /* HINSTANCE returned by LoadModule(WIN32S.EXE) */
    WORD      exe_path_off; /* offset of NUL-terminated full PE path */
    WORD      cmdline_off;  /* offset of NUL-terminated Win32 command line */
    WORD      tail_off;     /* offset of DOS tail: len byte, text, CR, NUL */
} W32S_LAUNCH_BLOCK;

/* LoadModule parameter block (Windows 3.1 SDK Vol. 2, kernel/loader.c) */
typedef struct W32S_LOADPARMS {
    WORD   hEnv;
    LPSTR  lpCmdLine;
    LPVOID lpCmdShow;
    DWORD  dwReserved;
} W32S_LOADPARMS;

#pragma pack(pop)

/* ---- Assembly helpers (entry.asm) ---- */
extern WORD  __cdecl w32sys_ahincr;
extern DWORD __cdecl __far w32sys_find_vxd(void);

/* Lifecycle callbacks invoked by entry.asm */
int  __cdecl __far w32sys_init(WORD hinst);
void __cdecl __far w32sys_shutdown(void);

/* ---- CRT-free helpers (exec.c) ---- */
extern HINSTANCE g_w32sys_hinst;

void w_zero(void FAR *p, WORD n);
void w_copy(void FAR *dst, const void FAR *src, WORD n);
WORD w_slen(LPCSTR s);
char w_upper(char c);

/* ---- PE inspection and resource helpers (pe.c) ---- */
BOOL pe_validate_exe(HFILE hFile);

/* ---- Win32 -> Win16 VS_VERSIONINFO conversion (verconv.c) ---- */
BOOL    ver_is_utf16(const BYTE FAR *raw, DWORD len);
HGLOBAL ver_convert_32to16(const BYTE FAR *raw, DWORD len);

/* ---- Observed W32SYS.DLL exports (w32sys.lnk) ---- */
BOOL    W32SYSAPI IsPEFormat(LPSTR lpFileName, HFILE hFile);          /* ord 2 */
UINT    W32SYSAPI ExecPE(LPCSTR lpName, const void FAR *lpCmdTail,
                         WORD nCmdShow);                               /* ord 3 */
HGLOBAL W32SYSAPI LoadPEResource(HFILE hFile, void FAR *lpTable,
                                 LPCSTR lpName, LPCSTR lpType);        /* ord 6 */
HGLOBAL W32SYSAPI GetPEResourceTable(HFILE hFile);                     /* ord 7 */

#endif /* W16_W32SYS_H */
