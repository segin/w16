/**
 * @file clpdata.h
 * @brief Clipboard formats as .CLP files hold them (clpdata.c).
 */
#ifndef CLPDATA_H
#define CLPDATA_H

#define CLP_ID          0xC350  /* the first word of a .CLP file */

BOOL    clp_savable(UINT f);
HGLOBAL clp_pack(UINT f, HANDLE h, DWORD *len);
HANDLE  clp_unpack(UINT f, HGLOBAL g, DWORD len);

#endif
