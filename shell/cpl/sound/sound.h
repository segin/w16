/**
 * @file sound.h
 * @brief SND.CPL, the Sound applet (sound.c; ARCHITECTURE.md 14.12). The
 * controls' IDs are what 3.1's window dumps show.
 */
#ifndef W16_SNDCPL_H
#define W16_SNDCPL_H

#include <windows.h>
#include "cpl.h"
#include "cplutil.h"

#define IDI_SOUND       100
#define DLG_SOUND       42
#define IDC_SD_DIR      100
#define IDC_SD_EVENTS   101
#define IDC_SD_EVLABEL  102
#define IDC_SD_FILES    103
#define IDC_SD_FLABEL   104
#define IDC_SD_TEST     106
#define IDC_SD_ENABLE   108
#define HC_SOUND        5121            /* the Help button: its topic */

#define IDS_NAME        1
#define IDS_INFO        2
#define IDS_NONE        3
#define IDS_NOPLAY      7

#endif
