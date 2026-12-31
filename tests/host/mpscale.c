/**
 * @file mpscale.c
 * @brief The scales of w16's Media Player (shell/mplayer/scale.c) against Windows 3.1's: marks and texts at their pixels
 *        on VGA, for media of 1 ms to 10 hours, frames, tracks. "x" alone: a mark without a text.
 */
#include <stdio.h>
#include <string.h>
#include "../../shell/mplayer/scale.h"

static char got[4000];
static void mark(int x, int left, const char *text)
{
    (void)left;
    sprintf(got + strlen(got), "%s@%d ", text ? text : "", x);
}

static int bad;
static struct scale_room room = { 25, 329, 17, 6, '.', ':' };
static void check(const char *name, const char *want)
{
    if (strcmp(got, want)) { bad++; printf("FAIL %s\n  want %s\n  got  %s\n", name, want, got); }
    got[0] = 0;
}
static void time_(const char *name, mp_dword start, mp_dword len, int frames, const char *want)
{
    mp_time_scale(&room, start, len, frames, mark);
    check(name, want);
}

int main(void)
{
    static mp_dword t4[] = { 0, 30000, 60000, 90000 }, t5[] = { 0, 500, 1000, 80000, 99000 }, t99[99], t120[120], one[] = { 0 }, two[] = { 0, 0, 50 };
    char *p, *q;
    int i;
    time_("1 ms", 0, 1, 0, "0@25 1@354 ");
    time_("720 ms", 0, 720, 0, "0@25 100@71 200@116 300@162 400@208 500@253 600@299 @345 720@354 ");
    time_("999 ms", 0, 999, 0, "0@25 100@58 200@91 300@124 400@157 500@190 600@223 700@256 800@288 @321 999@354 ");
    time_("1 s", 0, 1000, 0, "0@25 100@58 200@91 300@124 400@157 500@190 600@222 700@255 800@288 @321 1000@354 ");
    room.decimal = ',';
    time_("10 s", 0, 10000, 0, "0,00@25 1,00@58 2,00@91 3,00@124 4,00@157 5,00@190 6,00@222 7,00@255 8,00@288 @321 10,00@354 ");
    room.decimal = '.';
    time_("59 s", 0, 59000, 0, "0.00@25 @53 10.00@81 @109 20.00@137 @164 30.00@192 @220 40.00@248 @276 50.00@304 @332 59.00@354 ");
    time_("60 s", 0, 60000, 0, "0.00@25 10.00@80 20.00@135 30.00@190 40.00@244 50.00@299 60.00@354 ");
    time_("2:01", 0, 121000, 0, "0:00@25 0:15@66 0:30@107 0:45@147 1:00@188 1:15@229 1:30@270 @310 @351 2:01@354 ");
    time_("1 h", 0, 3600000, 0, "0:00@25 0:10@80 0:20@135 0:30@190 0:40@244 0:50@299 1:00@354 ");
    time_("10 h", 0, 36000000, 0, "0:00@25 1:00@58 2:00@91 3:00@124 4:00@157 5:00@190 6:00@222 7:00@255 8:00@288 @321 10:00@354 ");
    time_("from 5 s", 5000, 60000, 0, "5.00@25 @52 20.00@107 30.00@162 40.00@217 50.00@272 @327 65.00@354 ");
    time_("frames", 0, 1000, 1, "0@25 100@58 200@91 300@124 400@157 500@190 600@222 700@255 800@288 @321 1000@354 ");
    mp_track_scale(&room, 0, 60000, one, 1, 1, mark); check("1 track", "1@25 @354 ");
    mp_track_scale(&room, 0, 120000, t4, 4, 1, mark); check("4 tracks", "1@25 2@107 3@190 4@272 @354 ");
    mp_track_scale(&room, 0, 100000, t5, 5, 1, mark); check("uneven", "1@25 @27 @28 4@288 5@351 @354 ");
    mp_track_scale(&room, 0, 100, two, 3, 0, mark); check("an empty track", "1@25 2@190 @354 ");
    mp_track_scale(&room, 0, 100, two, 0, 1, mark); check("no tracks", "@354 ");
    for (i = 0; i < 99; i++) t99[i] = (mp_dword)(3600000.0 * i / 99);
    mp_track_scale(&room, 0, 3600000, t99, 99, 1, mark);
    /* (the texts alone) */
    for (p = q = got; *p; ) {
        char *e = strchr(p, ' ') + 1;
        if (*p != '@') { memmove(q, p, e - p); q += e - p; }
        p = e;
    }
    *q = 0;
    check("99 tracks", "1@25 3@32 6@42 9@52 12@62 16@75 20@88 24@101 28@115 32@128 36@141 40@155 44@168 48@181 52@194 56@208 60@221 "
          "64@234 68@248 72@261 76@274 80@288 84@301 88@314 92@327 96@341 ");
    /* three digits are shown whole (3.1 cuts them to two) */
    for (i = 0; i < 120; i++) t120[i] = i * 1000;
    mp_track_scale(&room, 0, 120000, t120, 120, 1, mark);
    if (!strstr(got, " 100@") && !strstr(got, " 101@") && !strstr(got, " 102@") && !strstr(got, " 103@") && !strstr(got, " 104@")) { bad++; printf("FAIL 120 tracks: %s\n", got); }
    /* the largest numbers there are */
    if (mp_muldiv(0xFFFFFFFFu, 4096, 0xFFFFFFFFu) != 4096 || mp_muldiv(0xFFFFFFFFu, 4096, 4096) != 0xFFFFFFFFu ||
        mp_muldiv(1, 1, 2) != 1 || mp_muldiv(1, 1, 3) != 0 || mp_muldiv(0x80000000u, 3, 6) != 0x40000000u) { bad++; puts("FAIL mp_muldiv"); }
    if (!bad) puts("mpscale: 19 scales as Windows 3.1 divides them");
    return bad != 0;
}
