/**
 * @file scale.h
 * @brief w16 Media Player: where the scale's marks and texts go. No Windows in it, so that the host can check it
 *        (tests/host/mpscale.c).
 */
#ifndef MP_SCALE_H
#define MP_SCALE_H
#ifdef MP_HOST
typedef unsigned int mp_dword;
#define MP_FAR
#else
typedef unsigned long mp_dword;
#define MP_FAR __far
#endif

/** What a medium's scale is in. */
enum { UNIT_MS, UNIT_SEC, UNIT_MIN, UNIT_HOUR, UNIT_FRAMES };

/** The room for the scale, in pixels. */
struct scale_room {
    int x0;             /**< the start of the medium */
    int span;           /**< from there to its end */
    int arrow;          /**< the position bar's left arrow's width */
    int digit;          /**< a digit's width */
    char decimal, time; /**< the signs in 1.50 and 1:30 */
};

/** One mark: text NULL if it has none, left where the text starts. */
typedef void (*scale_mark)(int x, int left, const char *text);

mp_dword mp_muldiv(mp_dword a, unsigned b, mp_dword c);
mp_dword mp_interval(mp_dword length);
int mp_unit(mp_dword interval, int frames);
void mp_time_scale(const struct scale_room *r, mp_dword start, mp_dword length, int frames, scale_mark mark);
void mp_track_scale(const struct scale_room *r, mp_dword start, mp_dword length, const mp_dword MP_FAR *at, unsigned n,
                    unsigned first, scale_mark mark);
#endif
