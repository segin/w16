/**
 * @file net.h
 * @brief NET.EXE: what its parts share.
 */
#ifndef W16_NET_H
#define W16_NET_H

/** @brief Numbers of errors that are used by name */
enum {
    ERR_SYNTAX = -1,            /**< the command line: exit code 255 */
    ERR_NOT_SUPPORTED = 50,
    ERR_NOT_STARTED = 2184, ERR_BAD_SERVICE = 2185, ERR_CANNOT_STOP = 2191,
    ERR_NO_WORKSTATION = 3521, ERR_IN_WINDOWS = 3545, ERR_NO_NETWORK = 3653
};

/** @brief One error: its number, its text, and what `NET HELP NUMBER` adds */
struct error { int number; const char *text, *more; };

/** @brief A command's help */
struct topic { const char *name, *text; };

extern const struct error errors[];             /* ends with number 0 */
extern const struct topic topics[];             /* ends with name NULL */
extern const char overview[];

/** @brief Prints text, lines broken at a blank before column 79 when they are longer. */
void say(const char *form, ...);

#endif
