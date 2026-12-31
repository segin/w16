/**
 * @file scale.c
 * @brief w16 Media Player: the scale over the position bar, as Windows 3.1's divides and labels it.
 */
#include <stddef.h>
#include "scale.h"

/**
 * @brief a * b / c, rounded to the nearest (a half up), without losing bits.
 * @param b below 32768 @param c not 0
 */
mp_dword mp_muldiv(mp_dword a, unsigned b, mp_dword c)
{
    mp_dword whole = a / c, part = a % c, q = 0, rest = 0;
    unsigned bit;
    for (bit = 0x4000; bit; bit >>= 1) {
        q <<= 1;
        if (rest >= c - rest) { rest -= c - rest; q++; }
        else rest += rest;
        if (b & bit) {
            q += whole;
            if (part && rest >= c - part) { rest -= c - part; q++; }
            else rest += part;
        }
    }
    return rest >= c - rest ? q + 1 : q;
}

/** @brief The distance of two marks: the largest that goes six times into the medium. */
mp_dword mp_interval(mp_dword length)
{
    static const mp_dword steps[] = {
        72000000, 36000000, 18000000, 7200000, 3600000, 1800000, 600000, 300000, 120000, 60000, 30000, 15000,
        10000, 5000, 2000, 1000, 500, 250, 100, 50, 25, 10, 5, 2, 1
    };
    unsigned i;
    for (i = 0; i < sizeof steps / sizeof *steps - 1 && steps[i] > length / 6; i++) ;
    return steps[i];
}

/** @brief What the texts are in with that distance. */
int mp_unit(mp_dword interval, int frames)
{
    return frames ? UNIT_FRAMES : interval < 250 ? UNIT_MS : interval < 15000 ? UNIT_SEC : interval < 600000 ? UNIT_MIN : UNIT_HOUR;
}

/** @brief v in decimal, at least so many digits. @return behind it */
static char *number(char *p, mp_dword v, int digits)
{
    char b[12];
    int n = 0;
    do { b[n++] = (char)('0' + (int)(v % 10)); v /= 10; } while (v || n < digits);
    while (n) *p++ = b[--n];
    return p;
}

static int text_of(char *p, mp_dword v, int unit, const struct scale_room *r)
{
    char *s = p;
    if (unit == UNIT_MS || unit == UNIT_FRAMES)
        p = number(p, v, 1);
    else if (unit == UNIT_SEC) {
        v += 5;                 /* (hundredths, rounded) */
        p = number(p, v / 1000, 1);
        *p++ = r->decimal;
        p = number(p, v % 1000 / 10, 2);
    } else {
        v /= unit == UNIT_MIN ? 1000 : 60000L;
        p = number(p, v / 60, 1);
        *p++ = r->time;
        p = number(p, v % 60, 2);
    }
    *p = 0;
    return (int)(p - s);
}

/** @brief A scale of time or frames. @param length not 0 */
void mp_time_scale(const struct scale_room *r, mp_dword start, mp_dword length, int frames, scale_mark mark)
{
    mp_dword step = mp_interval(length), at, to_next = step - start % step;
    int unit = mp_unit(step, frames), digits, free = -32000, limit, x, left, n;
    char text[24];
    digits = length < 10 ? 1 : length < 100 ? 2 : length < 1000 ? 3 : length < 10000 ? 4 : 5;
    limit = r->arrow + r->span - (digits + 3) * r->digit;       /* (the last text's room) */
    for (at = 0; at < length; ) {
        x = r->x0 + (int)mp_muldiv(at, r->span, length);
        n = text_of(text, start + at, unit, r);
        left = x - n * r->digit / 2;
        if (left < limit && left >= free) {
            mark(x, left, text);
            free = left + (n + 1) * r->digit;
        } else
            mark(x, 0, NULL);
        if (to_next > length - at) break;
        at += to_next;
        to_next = step;
    }
    /* the end is always told, moved to the right if need be */
    n = text_of(text, start + length, unit, r);
    x = r->x0 + r->span;
    left = x - n * r->digit / 2;
    mark(x, left < free ? free : left, text);
}

/** @brief A scale of tracks. @param at where they start @param first the first one's number */
void mp_track_scale(const struct scale_room *r, mp_dword start, mp_dword length, const mp_dword MP_FAR *at, unsigned n,
                    unsigned first, scale_mark mark)
{
    unsigned i;
    int free = -32000, x, left, digits;
    char text[12];
    for (i = 0; i < n; i++) {
        if (i + 1 < n && at[i] == at[i + 1])    /* (an empty one) */
            continue;
        x = r->x0 + (int)mp_muldiv(at[i] < start ? 0 : at[i] - start, r->span, length);
        digits = (int)(number(text, (mp_dword)i + first, 1) - text);
        text[digits] = 0;
        left = x - digits * r->digit / 2;
        if (left > free) {
            mark(x, left, text);
            free = left + digits * r->digit;
        } else
            mark(x, 0, NULL);
    }
    mark(r->x0 + r->span, 0, NULL);
}
