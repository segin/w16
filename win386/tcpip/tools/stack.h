/**
 * @file stack.h
 * @brief What w16's TCP/IP programs for DOS boxes share (ARCHITECTURE.md
 * 12.38): the way to the drivers. OpenWatcom, 16-bit DOS.
 */
#ifndef W16_STACK_H
#define W16_STACK_H
typedef unsigned char  BYTE;
typedef unsigned short WORD;
typedef unsigned long  DWORD;

#define DEV_WSOCK 0x3E
#define DEV_VDHCP 0x49A
#define DEV_VNBT  0x49B

/* what TCP/IP can be asked about */
#define E_LIST  0
#define E_IF    0x200                   /* a network card */
#define E_IP    0x301
#define E_TCP   0x400
#define E_UDP   0x401

/** @brief Is this Windows 3.11 in enhanced mode? */
int in_windows(void);
/** @brief A driver's API. @return its address, 0: it is not there */
DWORD driver(WORD id);
/** @brief Call one. @param entry from driver() @param regs AX, CX, ES:BX as a
 *         far pointer, SI, DI, DX @return AX */
WORD call_driver(DWORD entry, WORD ax, WORD cx, void far *esbx, WORD di, WORD dx, WORD si);
/** @brief A question to TCP/IP (WsControl). @param entity E_... @param
 *         instance @param class, type, id what @param ctx 16 bytes, or 0
 *         @param size buf's; then how much came @return 0, or an error */
DWORD ask(WORD entity, DWORD instance, WORD class, WORD type, WORD id, const void *ctx, void far *buf, DWORD *size);
/** @brief A value of WINDOWS\\SYSTEM.INI. @param dir Windows' directory
 *         @return its length, 0: none */
int ini(const char *dir, const char *section, const char *key, char *val, int size);
/** @brief Windows' directory. @param dir 128 bytes @return 0: not found */
int windows_dir(char *dir);
/** @brief An address as text (in one of eight buffers). */
char *dotted(DWORD ip);
#endif
