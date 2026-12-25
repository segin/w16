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
#define DEV_VIP   0x489
#define DEV_VTCP  0x48A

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

/* resolve.c; addresses as on the wire, the first number in the lowest byte */
#define NOADDRESS 0xFFFFFFFFul
/** @brief 1.2.3.4 (or fewer numbers, also octal and hexadecimal) as an address.
 *  @return NOADDRESS: it is none */
DWORD address(const char *s);
/** @brief Its bytes the other way round. */
DWORD swapped(DWORD v);
/** @brief Milliseconds, DOS's clock (ten, or fifty-five, at a time). */
DWORD ticks(void);
/** @brief Others may have the processor. */
void idle(void);
#define getvector(n) (*(DWORD far *)MK_FP(0, 4 * (n)))
/** @brief A name's address: this computer, HOSTS, DNS, NetBIOS.
 *  @param found 256 bytes: the name it really has @return 0: nobody knows it */
int address_of(const char *name, DWORD *ip, char *found);
/** @brief An address's name (not from NetBIOS). @return 0: none */
int name_of(DWORD ip, char *found);
/** @brief This computer's name with its domain, "" if it has none. */
const char *our_name(void);
/** @brief A port's name in SERVICES. @param port the number itself @param name
 *         32 bytes @return 0: none */
int service_of(WORD port, const char *proto, char *name);

/* tool.c */
/** @brief From now on Ctrl+C ends the program with 3. */
void interruptible(void);
/** @brief A driver's call begins (1) or is over (0): Ctrl+C waits meanwhile. */
void in_call(int now);
/** @brief A message, and the end with 1. */
void fail(const char *f, const char *a);
/** @brief The number behind a switch, or fail(). @param v the switch
 *  @param missing said when there is nothing behind it */
DWORD number(char **v, DWORD least, DWORD most, const char *missing);
void wait_ms(DWORD ms);

/* tables.c */
#define E_ICMP  0x380
#define E_ARP   0x280
#define ANY     0xFFFFFFFFul
#pragma pack(1)
struct if_entry { DWORD index, type, mtu, speed, addrlen; BYTE addr[8]; DWORD admin, oper, changed,
    in[6],                              /* bytes, packets to one, to many, discarded, wrong, of unknown protocols */
    out[5], queue, namelen; char name[257]; };
struct ip_entry { DWORD ip, index, mask, bcast, most; WORD context, pad; };
struct route { DWORD to, index, metric, metrics[3], by, type, proto, age, mask, metric5; };
struct arp_entry { DWORD index, len; BYTE addr[8]; DWORD ip, type; };
struct tcp_entry { DWORD state, here, hport, there, tport; };   /* ports as on the wire */
struct udp_entry { DWORD here, hport; };
#pragma pack()
/** @brief VTCP.386's API, and which cards there are. @return 0: no TCP/IP */
int tables_open(void);
/** @brief The cards: how many, each one's instance, that of an index. */
int card_count(void);
DWORD card_instance(int i);
DWORD instance_of(DWORD index);
/** @brief An entity's counters (id 1). @return TDI's status */
WORD get_info(WORD entity, DWORD instance, void far *buf, WORD size);
/** @brief A whole table. @param size one entry's @param count how many came
 *  @return for _ffree(), 0: an error (or no memory) */
void far *get_table(WORD entity, DWORD instance, WORD id, WORD size, int *count);
/** @brief One entry set (a type of 2 deletes it). @return TDI's status */
WORD set_entry(WORD entity, DWORD instance, WORD id, void far *entry, WORD size);
/** @brief The routes to, and by way of, an address, or ANY. @return how many */
int print_routes(DWORD to, DWORD by);

/* echo.c */
struct echo_options { BYTE ttl, tos, flags, n; const BYTE *data; };     /* flags 2: not in pieces; n bytes of IP options */
struct echo_reply { void far *data; WORD room; DWORD from, ms; WORD n; BYTE ttl, optlen, opt[40]; };
/** @brief VIP.386's API. @return 0: it is not there */
int echo_open(void);
/** @brief An echo asked for and waited for. @param ms so long at most @param r
 *         data and room are the caller's; from is 0 if nobody said anything
 *         @return IP's status, 0: an answer */
DWORD echo(DWORD to, DWORD ms, const void far *data, WORD n, const struct echo_options *o, struct echo_reply *r);
/** @brief Such a status as text. */
const char *echo_text(DWORD st);
#endif
