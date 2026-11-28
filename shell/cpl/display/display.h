/*
 * display.h - w16's DISPCPL.CPL: Control Panel's "Display" applet, which
 * chooses the display driver (VGA.DRV, or SVGA.DRV in one of the modes
 * the VESA BIOS offers), writes SYSTEM.INI and restarts w16. A w16
 * extension: Windows 3.1 changed display drivers only through Windows
 * Setup (ARCHITECTURE.md 14.8).
 *
 * Built large model, SS != DS (a DLL), no C runtime.
 */
#ifndef DISPLAY_H
#define DISPLAY_H

#include <windows.h>
#include "cpl.h"

#define IDI_DISPLAY         1

#define IDS_NAME            1
#define IDS_INFO            2
#define IDS_TITLE           3
#define IDS_VGA             4
#define IDS_SVGA            5
#define IDS_C4              6
#define IDS_C8              7
#define IDS_C15             8
#define IDS_C16             9
#define IDS_C24             10
#define IDS_OTHER           11
#define IDS_NOVBE           12
#define IDS_TESTASK         13
#define IDS_TESTDONE        14
#define IDS_TESTBAD         15
#define IDS_SVGADESC        16
#define IDS_VGADESC         17

#define DLG_DISPLAY         100
#define DLG_RESTART         101

#define IDC_DP_CURRENT      200
#define IDC_DP_LIST         201
#define IDC_DP_TEST         202
#define IDC_DP_HELP         203
#define IDC_DP_NOTE         204
#define IDC_RS_ICON         210
#define IDC_RS_RESTART      211
#define IDC_RS_CONTINUE     212

#endif
