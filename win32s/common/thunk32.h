/*
 * thunk32.h - the 32-bit side of w16's Win32s thunk DLLs (USER32, GDI32):
 * calls to 16-bit procedures through W32SKRNL's W32S_* exports (win16.c),
 * with conversions of the structures whose 16-bit layout differs.
 * Compiled into each DLL (thunk32.c); the generated thunks (tools/mkthunk32.py)
 * and the hand-written functions use it.
 */
#ifndef THUNK32_H
#define THUNK32_H

typedef unsigned long u32;
typedef long s32;
typedef unsigned short u16;
typedef short s16;
typedef unsigned char u8;

/* the argument words of a 16-bit call, in Pascal order (first pushed first) */
typedef struct {
    u16 w[32];
    u32 n;
} T16ARGS;

int t32_init(void);
u32 t32_proc(const char *module, const char *name);
u32 t32_procc(const char *module, const char *name, u32 *cache);   /* looked up once */
u32 t32_call(u32 proc, const T16ARGS *a);
u32 t32_callc(u32 proc, const T16ARGS *a);      /* cdecl: the words as cdecl pushes them */
u32 t32_ptr(const void *p, u32 len);            /* a 16:16 pointer over Win32 memory */
void t32_free(u32 p16);
u32 t32_cb(u32 target32, u32 nwords16, u32 mode);
u32 t32_cbx(u32 target32, u32 nwords16, u32 mode, u32 data);
u32 t32_flat(u32 p16);                          /* a 16:16 pointer's flat address */
u16 t32_inst16(void);

/* WIN32S16's callback modes */
#define T32_CB_WNDPROC      0u      /* (HWND, UINT, WPARAM, LPARAM) -> 4 dwords */
#define T32_CB_WORDS        1u      /* N words -> N dwords */
#define T32_CB_WNDPROC_DATA 2u      /* data, then as T32_CB_WNDPROC */
#define T32_CB_WORDS_DATA   3u      /* data, then as T32_CB_WORDS */
#define T32_CB_CDECL        0x10u   /* with a mode: a cdecl caller (it pops the arguments) */
void *t32_alloc(u32 n);
void t32_mfree(void *p);
u32 t32_slen(const char *s);
void t32_copy(void *d, const void *s, u32 n);
void t32_zero(void *d, u32 n);

#define t32_w(a, v) ((a)->w[(a)->n++] = (u16)(v))
#define t32_d(a, v) ((a)->w[(a)->n++] = (u16)((u32)(v) >> 16), (a)->w[(a)->n++] = (u16)(v))

/* a string's 16:16 pointer, an integer name (HIWORD 0) as it is */
u32 t32_str(const char *s);
void t32_unstr(u32 p16, const char *s);

/* global memory: 16-bit blocks; data handles of a clipboard format
   (memory formats copied, METAFILEPICT converted, GDI handles as they are) */
u32 t32_g16_new(u32 n, u32 *p16);
void t32_g16_unlock(u32 h16);
void t32_g16_free(u32 h16);
u32 t32_g16_from32(u32 h32);
u32 t32_g32_from16(u32 h16);
u32 t32_mfp16_from32(u32 h32);
u32 t32_mfp32_from16(u32 h16);
u32 t32_data16(u32 fmt, u32 h32);
u32 t32_data32(u32 fmt, u32 h16);
int t32_data_copied(u32 fmt);

#pragma pack(push, 1)
typedef struct { s16 left, top, right, bottom; } RECT16;
typedef struct { s16 x, y; } POINT16;
typedef struct {
    u16 hwnd, message, wParam;
    u32 lParam, time;
    s16 x, y;
} MSG16;
#pragma pack(pop)

/* Win32 RECT, POINT, MSG at a flat address */
void t32_rect_in(RECT16 *d, u32 r32);
void t32_rect_out(u32 r32, const RECT16 *s);
void t32_pt_in(POINT16 *d, u32 p32);
void t32_pt_out(u32 p32, const POINT16 *s);
void t32_msg_in(MSG16 *d, u32 m32);             /* Win32 MSG -> 16 */
void t32_msg_out(u32 m32, const MSG16 *s);      /* 16 -> Win32 MSG */

#endif
