/**
 * @file pwl.h
 * @brief NET.EXE: lists of passwords (NAME.PWL), and the administrator's rules
 * (WFWSYS.CFG), which are kept in the same way (pwl.c).
 */
#ifndef W16_NET_PWL_H
#define W16_NET_PWL_H

/** @brief Kinds of entries */
enum { PWL_DOMAIN = 1, PWL_SERVER = 2, PWL_SHARE = 3, PWL_SETTING = 5 };

enum {
    PWL_BAD_FILE = 7201, PWL_CHANGED = 7202, PWL_WRONG = 7206, PWL_CORRUPT = 7207, PWL_NO_FILE = 7210,
    PWL_NO_NAME = 7213, PWL_FULL = 7212
};

/** @brief Opens a list. @param owner whose it is @return 0, PWL_WRONG: the password is another's */
int pwl_open(const char *file, const char *owner, const char *password);
/** @brief Makes an empty one, in memory (pwl_save writes it). */
int pwl_make(const char *file, const char *owner, const char *password);
/** @brief Writes it when something was changed. @return an error */
int pwl_save(void);
/** @brief Forgets the list. */
void pwl_close(void);
int pwl_is_open(void);
/** @brief Another password from now on */
void pwl_password(const char *password);
/** @brief Finds an entry. @param to gets the value and a 0 @return its length, -1: not there */
int pwl_get(int kind, const char *name, char *to, int size);
/** @brief As pwl_get, for a name of this length (WFWSYS.CFG's names end with a 0 that counts) */
int pwl_get_long(int kind, const char *name, int length, char *to, int size);
/** @brief Adds or replaces an entry; length 0 takes it out. */
int pwl_put(int kind, const char *name, const char *value, int length);

#endif
