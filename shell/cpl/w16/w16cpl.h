/*
 * w16cpl.h - w16's W16CPL.CPL: Control Panel's "w16" applet, which shows
 * and changes SYSTEM.INI's [w16] section (docs/w16-settings.md). A w16
 * extension: Windows 3.1 has no [w16] section (ARCHITECTURE.md 14.9).
 *
 * Built large model, SS != DS (a DLL), no C runtime.
 */
#ifndef W16CPL_H
#define W16CPL_H

#include <windows.h>
#include "cpl.h"

#define IDI_W16             1

#define IDS_NAME            1
#define IDS_INFO            2
#define IDS_DEFAULT         3   /* "%s (default)" */
#define IDS_NOTSET          4   /* "(not set)" */
#define IDS_EMPTY           5   /* "(empty)" */
#define IDS_ENH             6   /* "Enhancement. Default: %s. Windows 3.1: %s." */
#define IDS_ENHNOSTOCK      7   /* "Enhancement. Default: %s." */
#define IDS_DBG             8   /* "Debugging aid. Default: %s." */
#define IDS_OTHER           9   /* a key this applet does not know */
#define IDS_NODEF           10  /* "none" */
#define IDS_DESC            100 /* + the key's index in the table */

#define DLG_W16             100
#define DLG_RESTART         101

#define IDC_W_LIST          200
#define IDC_W_VALUE         201
#define IDC_W_KIND          202
#define IDC_W_DESC          203
#define IDC_W_DEFAULT       204
#define IDC_W_STOCK         205
#define IDC_RS_ICON         210
#define IDC_RS_RESTART      211
#define IDC_RS_CONTINUE     212

#endif
