/**
 * @file load.h
 * @brief NET.EXE: device drivers loaded after DOS has started (load.c).
 */
#ifndef W16_NET_LOAD_H
#define W16_NET_LOAD_H

/** @brief Moves this program to the top of memory, so that what it leaves resident is at the bottom: it
 * starts once more there. Call it first of all, both times. @return an error */
int go_high(const char *self);
/** @brief Loads a character device's driver. @param command its file and its options
 * @param high upper memory, when there is some @param was_high is it there? @return an error */
int load_driver(const char *command, int high, int *was_high);
/** @brief Binds the network's drivers together (PROTMAN's BindAndStart). */
int bind_all(void);

/** @brief A program that is run now goes to the bottom of memory (1), or as set before (0). */
void low_memory(int on);

#endif
