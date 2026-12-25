/**
 * @file stack.c
 * @brief The way of w16's TCP/IP programs to the drivers (stack.h).
 */
#include <dos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stack.h"

static DWORD wsock;

int in_windows(void)
{
    union REGS r;
    r.x.ax = 0x1600;
    int86(0x2F, &r, &r);
    return r.h.al != 0x80 && (r.h.al > 3 || r.h.al == 3 && r.h.ah >= 10);
}

DWORD driver(WORD id)
{
    union REGS r;
    struct SREGS s;
    segread(&s);
    r.x.ax = 0x1684; r.x.bx = id; r.x.di = 0; s.es = 0;
    int86x(0x2F, &r, &r, &s);
    return (DWORD)s.es << 16 | r.x.di;
}

/* The entry is reached by a far return; what it changes is saved here. */
extern WORD vxdcall(WORD ax, WORD cx, WORD es, WORD bx, WORD di, WORD dx, WORD si);
static DWORD target;
#pragma aux vxdcall = \
    "push bp" "push ds" "call dword ptr target" "pop ds" "pop bp" \
    parm [ax] [cx] [es] [bx] [di] [dx] [si] value [ax] modify [bx cx dx si di es];

WORD call_driver(DWORD entry, WORD ax, WORD cx, void far *esbx, WORD di, WORD dx, WORD si)
{
    target = entry;
    return vxdcall(ax, cx, FP_SEG(esbx), FP_OFF(esbx), di, dx, si);
}

DWORD ask(WORD entity, DWORD instance, WORD class, WORD type, WORD id, const void *ctx, void far *buf, DWORD *size)
{
    DWORD in[9], b[6];
    WORD r;
    if (!wsock && !(wsock = driver(DEV_WSOCK))) return 0xFFFFFFFFul;
    memset(in, 0, sizeof in);
    in[0] = entity; in[1] = instance; in[2] = class; in[3] = type; in[4] = id;
    if (ctx) memcpy(in + 5, ctx, 16);
    b[0] = (DWORD)(void far *)in; b[1] = (DWORD)buf; b[2] = sizeof in; b[3] = *size; b[4] = 6; b[5] = 0;
    r = call_driver(wsock, 0x118, sizeof b, b, 0, 0, 0);
    *size = b[3];
    return r;
}

int windows_dir(char *dir)
{
    char *p = getenv("windir"), *e;
    char file[140];
    FILE *f;
    int n;
    if (!p) p = getenv("WINDIR");
    if (p && *p && strlen(p) < 116) {
        strcpy(dir, p);
        n = strlen(dir);
        if (dir[n - 1] == '\\') dir[n - 1] = 0;
        return 1;
    }
    for (p = getenv("PATH"); p && *p; p = *e ? e + 1 : e) {
        for (e = p; *e && *e != ';'; e++) ;
        n = (int)(e - p);
        if (!n || n >= 116) continue;
        memcpy(dir, p, n);
        if (dir[n - 1] == '\\') n--;
        dir[n] = 0;
        sprintf(file, "%s\\WIN.COM", dir);
        if ((f = fopen(file, "rb")) == 0) continue;
        fclose(f);
        return 1;
    }
    return 0;
}

int ini(const char *dir, const char *section, const char *key, char *val, int size)
{
    char line[256], *p, *q;
    FILE *f;
    int in = 0, n = strlen(section), k = strlen(key);
    *val = 0;
    sprintf(line, "%s\\SYSTEM.INI", dir);
    if ((f = fopen(line, "r")) == 0) return 0;
    while (fgets(line, sizeof line, f)) {
        for (p = line; *p == ' ' || *p == '\t'; p++) ;
        if (*p == '[') { in = !strnicmp(p + 1, section, n) && p[n + 1] == ']'; continue; }
        if (!in || strnicmp(p, key, k)) continue;
        for (p += k; *p == ' ' || *p == '\t'; p++) ;
        if (*p++ != '=') continue;
        while (*p == ' ' || *p == '\t') p++;
        for (q = p + strlen(p); q > p && (q[-1] == '\n' || q[-1] == '\r' || q[-1] == ' ' || q[-1] == '\t'); q--) ;
        *q = 0;
        strncpy(val, p, size - 1);
        val[size - 1] = 0;
        break;
    }
    fclose(f);
    return strlen(val);
}

char *dotted(DWORD ip)
{
    static char text[8][16];
    static int next;
    char *t = text[next++ & 7];
    BYTE *b = (BYTE *)&ip;
    sprintf(t, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
    return t;
}
