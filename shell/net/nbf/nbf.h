/**
 * @file nbf.h
 * @brief NETBEUI.EXE, NetBIOS over 802.2 for DOS (ARCHITECTURE.md 15.30): what its parts share.
 */
#ifndef W16_NBF_H
#define W16_NBF_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

struct ncb {
    u8 command, result, session, number;
    u8 far *buffer;
    u16 length;
    u8 to[16], name[16];
    u8 receive, send;
    void far *post;
    u8 adapter, done;
    u8 reserved[14];
};

#define MTU 1500

/* ---- the card (mac.c) ---- */

/** @brief A frame that has come: from its destination on */
struct frame { u8 used, next, lan; u16 length, at; u8 d[MTU + 14]; };
#define FRAMES 10
extern struct frame frames[FRAMES];
/** @brief How many cards it is bound to: each is an adapter of its own, from LANABASE= on, with its own names and sessions */
#define CARDS 4
extern volatile u8 lans;
/** @brief The one that is worked for just now (0: the first): work() and what it calls set it */
extern u8 lan;
extern u8 macs[CARDS][6];
#define my_mac macs[lan]
extern u16 link_speed;

/** @brief The next frame that has come, 0xFF: none. It has to be given back. */
u8 frame_next(void);
void frame_free(u8 n);
int frames_left(void);
/** @brief A free buffer, 0xFF: none; and one of ours put among those that have come */
u8 frame_claim(void);
void frame_put(u8 n);
/** @brief Sends. @param head what is before the data, from the destination on; its length is put in
 * @param a,na,b,nb two pieces of data @return is it on its way? */
int mac_send(const u8 *head, u16 nhead, const u8 far *a, u16 na, const u8 far *b, u16 nb);
/** @brief Registers with PROTMAN. @return 0, or why not: 1 none is there, 2 no [NETBEUI], 3 too late */
int mac_register(void);
/** @brief After the binding: the card (lan) is opened. @return an error */
int mac_open(void);
extern u8 bound, timer_1c;
extern u16 lana_base;
/** @brief [NETBEUI] in PROTOCOL.INI: NETBIOSRETRIES=, NETBIOSTIMEOUT= (in ticks), DLCRETRIES= */
extern u16 ask_again, ask_every, link_tries;

/* ---- NetBIOS (nbf.c) ---- */

void work(void);
extern volatile u8 again, tick_due;
extern u32 ticks;
void nbf_start(void);

extern void go(void), hook(void), disable(void), enable(void);
extern u16 call_far(void *entry, const u16 *words, int n);

#endif
