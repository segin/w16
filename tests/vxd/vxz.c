/**
 * @file vxz.c
 * @brief VXZ.386, a probe VxD of w16's own (test only): what VNETSUP has for
 * Windows for Workgroups' other network drivers: its version, the settings
 * (strings in place of their addresses), the drives, and answers to
 * challenges. To COM1 at Init_Complete, each line starting "VXZ "
 * (tests/smb/nsupcmp.sh).
 */
#include "w16vxd.h"

#pragma data_seg("_TEXT", "CODE")

static vu32 inb(vu32 port);
static void outb(vu32 port, vu32 v);
#pragma aux inb = "in al, dx" "movzx eax, al" parm [edx] value [eax] modify exact [eax];
#pragma aux outb = "out dx, al" parm [edx] [eax] modify exact [];

void __cdecl ns_version(struct vregs *r);
void __cdecl ns_settings(struct vregs *r);
vu32 __cdecl ns_answer(const char *challenge, const char *password, vu8 *answer);

static void put(char c)
{
    int i;
    for (i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) ;
    outb(0x3F8, c);
}
static void text(const char *s) { while (*s) put(*s++); }
static void hex(vu32 v, int n)
{
    while (n--)
        put("0123456789abcdef"[v >> n * 4 & 15]);
}
static void line(const char *s) { text("\r\nVXZ "); text(s); }

static void show(void)
{
    static const struct { const char *challenge, *password; } a[] = {
        { "12345678", "SECRET\0\0\0\0\0\0\0\0" }, { "\0\0\0\0\0\0\0\0", "\0\0\0\0\0\0\0\0\0\0\0\0\0\0" },
        { "\xFF\x80\x01\x7F\x55\xAA\x10\xEF", "ABCDEFGHIJKLMN" }
    };
    static vu8 out[256] = { 1 };
    struct vregs r;
    vu8 *b;
    vu32 i, k;
    r.eax = r.ebx = r.ecx = r.edx = r.esi = r.edi = r.ebp = r.eflags = 0;
    ns_version(&r);
    line("version ");
    hex(r.eax, 8);
    r.eax = 0;
    ns_settings(&r);
    line("carry ");
    put((char)('0' + (r.eflags & 1)));
    text(" zero ");
    put((char)('0' + (r.eflags >> 6 & 1)));
    b = (vu8 *)r.eax;
    for (i = 0; i < 0x10; i += 4) {
        const char *s = *(const char **)(b + i);
        line("");
        hex(i, 2);
        text(s ? " \"" : " none");
        if (s) {
            text(s);
            put('"');
        }
    }
    for (; i < 0x5C; i += 4) {
        line("");
        hex(i, 2);
        put(' ');
        hex(*(vu32 *)(b + i), 8);
    }
    for (b = *(vu8 **)(b + 0x5C); b; b = *(vu8 **)(b + 9)) {
        line("drive ");
        put((char)*b);
        put(' ');
        text(*(const char **)(b + 1));
        put(' ');
        hex(*(vu32 *)(b + 5), 8);
    }
    for (i = 0; i < 3; i++) {
        ns_answer(a[i].challenge, a[i].password, out);
        line("answer ");
        for (k = 0; k < 24; k++)
            hex(out[k], 2);
    }
    line("end\r\n");
}

/** @brief The control procedure. */
void __cdecl vxz_control(struct vregs *r)
{
    r->eflags &= ~VF_CF;
    if (r->eax == INIT_COMPLETE)
        show();
}
