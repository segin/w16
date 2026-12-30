/**
 * @file protman.h
 * @brief PROTMAN.DOS, the Protocol Manager of NDIS 2.0.1 for DOS (ARCHITECTURE.md 15.31): what its parts share.
 */
#ifndef W16_PROTMAN_H
#define W16_PROTMAN_H
#include "ndis2.h"

#define W(p) (*(u16 far *)(p))
#define D(p) (*(u32 far *)(p))
#define MODULES 16
#define NAMES 32                        /* all bindings together */
#define PRIORITIES 8

/* protman.asm */
extern u16 call_far(void far *entry, const u16 far *words, int n);
extern u16 disable(void);
extern void restore(u16 flags), say(const char *text);
extern void far entry(void);
extern void far up_request(void), far up_transmit(void), far up_look(void), far up_done(void), far up_chain(void), far up_status(void);

/* text.c */
void copy(void far *to, const void far *from, u16 n);
void clear(void far *p, u16 n);
/** @brief Module names: 15 letters at most, capitals or not */
int same_name(const char far *a, const char far *b);
u8 upper_case(u8 c);
#define SEGMENT(p) ((u16)((u32)(void far *)(p) >> 16))
#define OFFSET(p) ((u16)(u32)(void far *)(p))
#define ADDRESS(s, o) ((void far *)((u32)(s) << 16 | (u16)(o)))

/* ini.c: PROTOCOL.INI in memory */
extern u8 dynamic, bind_status;
extern char priority[PRIORITIES][16];
extern u8 far *image;
extern u16 image_length;
/** @brief Reads the file. @param to where its image goes, 8 KB at most @return a text of what is wrong, or 0 */
const char *read_ini(const char *path, u8 *to);
void sum_image(void);
int image_good(void);

/* vector.c: several protocols on one card */
struct common far *vector_for(struct common far *card, u16 *error);
/** @brief What a card's protocols are bound to: its vector, or itself */
struct common far *vector_of(struct common far *card);
/** @brief The order in which a card's protocols see a frame */
void vectors_sort(void);
void vector_forget(struct common far *protocol);
extern u16 system_request(struct common far *m, u16 what, struct common far *other, u16 word);

#endif
