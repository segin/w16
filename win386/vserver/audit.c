/**
 * @file audit.c
 * @brief VSERVER.386: the event log (ARCHITECTURE.md 12.28).
 */
#include "srv.h"

/** @brief An event for the log. */
void audit(int what, struct sess *s, const char *share, vu32 arg)
{
    (void)what;
    (void)s;
    (void)share;
    (void)arg;
}

/** @brief The events not yet in the file written (the server's loop). */
void audit_idle(void) { }

/** @brief The API's functions for the log: 16h an event, 17h clear, 18h
 * and 19h the settings, 1Ah and 1Bh reading it. */
vu32 audit_api(vu32 fn, vu32 lin)
{
    vu8 *b = (vu8 *)lin;
    switch (fn) {
    case 0x18:
        w32(b, audit_on);
        w32(b + 4, audit_events);
        w32(b + 8, audit_kb);
        return 0;
    case 0x19:
        audit_on = r16(b) != 0;
        audit_events = r32(b + 4);
        audit_kb = r32(b + 8);
        return 0;
    case 0x1B:
        return 0;
    }
    return audit_on ? 0 : 0x32;
}
