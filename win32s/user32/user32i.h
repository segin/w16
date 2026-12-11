/*
 * user32i.h - w16's USER32: what its files share (no windows.h: the
 * functions are defined with DWORD arguments, as the generated ones are).
 */
#ifndef USER32I_H
#define USER32I_H

/* msg.c */
u32 inst_to16(u32 hinst);
u32 inst_to32(u32 h16);
int proc_is32(u32 p);
u32 proc_to16(u32 p);
u32 proc_to32(u32 p);
u32 call16_msg(u32 proc16, int has_extra, u32 extra, u32 hwnd, u32 msg, u32 wp, u32 lp);

/* res.c: a module's resource (0: none); its size at *size */
const void *res_find(u32 hmod, u32 type, u32 name, u32 *size);
u32 global16_from(const void *p, u32 n);        /* a 16-bit global block holding a copy */
void dlg_init(u32 hdlg);                        /* WM_INITDIALOG's fix-ups */

/* the API, as the files call it */
u32 __stdcall GetClassNameA(u32, char *, u32);
u32 __stdcall GetWindowLongA(u32, u32);
u32 __stdcall GetDlgItem(u32, u32);
u32 __stdcall SendMessageA(u32, u32, u32, u32);
u32 __stdcall GetModuleHandleA(const char *);
void __stdcall SetLastError(u32);

/* USER and KERNEL procedures, looked up once */
#define USER16(var, name) \
    static u32 var##_c; u32 var = t32_procc("USER", name, &var##_c)

#endif
