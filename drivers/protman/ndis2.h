/**
 * @file ndis2.h
 * @brief The published interface of NDIS 2.0.1 (3Com and Microsoft): its tables, requests and results.
 */
#ifndef W16_NDIS2_H
#define W16_NDIS2_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;

/** @brief The table each module shows */
struct common {
    u16 size;
    u8 level[2];
    u16 reserved;
    u8 version[2];
    u32 what;                           /**< 1 binds above, 2 below, 4 may come and go */
    char name[16];
    u8 upper, upper_kind, lower, lower_kind;    /**< levels: 1 a card, 2 and more protocols */
    u16 id, ds;
    void far *system;
    u8 far *facts, far *status;
    void far *above, far *below;
    u32 reserved2[2];
};

/** @brief A card's functions; a protocol's */
struct card_entries { struct common far *common; void far *request, far *transmit, far *transfer, far *release, far *on, far *off; };
struct protocol_entries { struct common far *common; u32 what; void far *request_confirm, far *transmit_confirm, far *lookahead, far *done, far *chain, far *status; };

enum { INITIATE_BIND = 1, BIND, INITIATE_PREBIND, INITIATE_UNBIND, UNBIND };    /* a module's system requests */
enum { OPEN_ADAPTER = 4, CLOSE_ADAPTER, RESET_MAC, SET_FILTER, ADD_MULTICAST, DELETE_MULTICAST, UPDATE_STATISTICS, CLEAR_STATISTICS, INTERRUPT_ME, SET_FUNCTIONAL, SET_LOOKAHEAD };

enum {
    DONE = 0, WAIT_FOR_RELEASE = 1, QUEUED = 2, NOT_RECOGNIZED = 3, REJECTED = 4, FORWARD = 5, OUT_OF_RESOURCE = 6, BAD_PARAMETER = 7,
    BAD_FUNCTION = 8, NOT_SUPPORTED = 9, HARDWARE_ERROR = 10, TRANSMIT_ERROR = 11, NO_SUCH_DESTINATION = 12,
    ALREADY_STARTED = 0x20, INCOMPLETE = 0x21, NOT_INITIALIZED = 0x22, NO_HARDWARE = 0x23, HARDWARE_FAILURE = 0x24, BAD_CONFIGURATION = 0x25,
    INCOMPATIBLE_MAC = 0x27, INIT_FAILED = 0x28, NO_BINDING = 0x29, ALREADY_REGISTERED = 0x2C, NO_PATH = 0x2D, NO_MEMORY = 0x2E, NO_INFO = 0x2F, GENERAL_FAILURE = 0xFF
};

/** @brief A request to PROTMAN$ */
struct protman { u16 what, status; void far *one, far *two; u16 word; };

#endif
