/**
 * @file mstimer.c
 * @brief w16's MCISEQ.DRV: the multimedia timer's callback, in a fixed
 * segment of its own (it runs at interrupt time).
 *
 * It only wakes the device's task (mmTaskSignal: PostAppMessage, which may
 * be called at interrupt time); the task sends the MIDI events.
 */
#include "mciseq.h"

/** @brief A one-shot timer has run out: the device's task is woken.
 *  @param id the timer @param msg unused @param user the task's handle
 *  @param r1, r2 unused */
void FAR PASCAL ms_timecb(UINT id, UINT msg, DWORD user, DWORD r1, DWORD r2)
{
    (void)id;
    (void)msg;
    (void)r1;
    (void)r2;
    mmTaskSignal((HTASK)LOWORD(user));
}
