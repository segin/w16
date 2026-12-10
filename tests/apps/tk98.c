/*
 * tk98.c - BIOS INT 13h through DPMI 0300h, for the INT 13h translation
 * device INT13 (ARCHITECTURE.md 12.25): started as the shell
 * on MS-DOS (tests/int13probe.sh) with a second, blank disk 81h
 * (INPUTRUN_HDD2) and, under WIN386, VXKD.386's FastDisk for drive 81h
 * (tests/vxd/vxk.asm: its reads give byte j of sector s as (s * 7 + j) &
 * 0FFh), it writes C:\TK.LOG, one line per call:
 *   NAME ax=AX cf=CF [bx= cx= dx=] [data=the first 8 bytes [the 8 at 512]]
 *   r001   read cylinder 0 head 0 sector 1, one sector (LBA 0: completed
 *          by the FastDisk at once)
 *   r002x2 read sectors 2-3 of head 0 (LBA 1-2: an odd first sector, the
 *          FastDisk completes it 10 ms later)
 *   w011   write cylinder 0 head 1 sector 1 (LBA 63), then r011 reads it
 *   v001x3 verify three sectors
 *   p      AH=08h, the drive's parameters (not a FastDisk command)
 *   badh   head 20 (the drive has 16), bads sector 0, bad0 count 0
 *   d82    a read of drive 82h (no such disk)
 *   st     AH=01h, the last status
 * The disk's own sectors are zero: data other than the pattern (or what
 * was written) came from the BIOS, not the FastDisk.
 */
#include <windows.h>
#include <string.h>

DWORD WINAPI GlobalDOSAlloc(DWORD n);
UINT WINAPI GlobalDOSFree(UINT sel);

static HFILE lf;

static void put(LPCSTR s)
{
    _lwrite(lf, s, lstrlen(s));
}

static void hex(DWORD v, int digits)
{
    char b[10];
    int i;
    for (i = digits - 1; i >= 0; i--) {
        b[i] = "0123456789ABCDEF"[(WORD)v & 15];
        v >>= 4;
    }
    b[digits] = 0;
    put(b);
}

#pragma pack(1)
static struct rmregs {
    DWORD edi, esi, ebp, res, ebx, edx, ecx, eax;
    WORD flags, es, ds, fs, gs, ip, cs, sp, ss;
} rm;
#pragma pack()

static WORD sim13(void)
{
    WORD fail = 0;
    _asm {
        push es
        push di
        push bx
        push cx
        mov ax, ds
        mov es, ax
        mov di, offset rm
        mov ax, 0300h
        mov bx, 0013h
        xor cx, cx
        int 31h
        jnc ok
        mov fail, 1
    ok:
        pop cx
        pop bx
        pop di
        pop es
    }
    return fail;
}

static WORD rseg, psel;

/* AH=fn, AL=n, drive d, cylinder c, head h, sector s; the buffer at
   rseg:0; data: log the buffer's first bytes (and those at 512 too) */
static void call(LPCSTR name, BYTE fn, BYTE n, BYTE d, WORD c, BYTE h, BYTE s, int data)
{
    BYTE FAR *b = (BYTE FAR *)MAKELP(psel, 0);
    int i;
    _fmemset(&rm, 0, sizeof rm);
    rm.eax = ((WORD)fn << 8) | n;
    rm.ecx = ((c & 0xFF) << 8) | ((c >> 2) & 0xC0) | (s & 0x3F);
    rm.edx = ((WORD)h << 8) | d;
    rm.es = rseg;
    rm.ebx = 0;
    rm.flags = 0x0202;
    put(name);
    if (sim13()) { put(" dpmi-failed\r\n"); return; }
    put(" ax="); hex((WORD)rm.eax, 4);
    put(" cf="); hex(rm.flags & 1, 1);
    if (data == 2) {
        put(" bx="); hex((WORD)rm.ebx, 4);
        put(" cx="); hex((WORD)rm.ecx, 4);
        put(" dx="); hex((WORD)rm.edx, 4);
    }
    if (data == 1 || data == 3) {
        put(" data=");
        for (i = 0; i < 8; i++) { hex(b[i], 2); put(i < 7 ? "." : ""); }
        if (data == 3) {
            put(" ");
            for (i = 0; i < 8; i++) { hex(b[512 + i], 2); put(i < 7 ? "." : ""); }
        }
    }
    put("\r\n");
}

int __cdecl __far tmain(void)
{
    DWORD m;
    BYTE FAR *b;
    int i;
    lf = _lcreat("C:\\TK.LOG", 0);
    if (lf == HFILE_ERROR) return 1;
    m = GlobalDOSAlloc(1024);
    if (!m) { put("TK98 no DOS memory\r\n"); _lclose(lf); return 1; }
    rseg = HIWORD(m);
    psel = LOWORD(m);
    b = (BYTE FAR *)MAKELP(psel, 0);
    put("TK98\r\n");
    _fmemset(b, 0xEE, 1024);
    call("r001", 0x02, 1, 0x81, 0, 0, 1, 1);
    _fmemset(b, 0xEE, 1024);
    call("r002x2", 0x02, 2, 0x81, 0, 0, 2, 3);
    for (i = 0; i < 512; i++) b[i] = (BYTE)(i ^ 0x5A);
    b[0] = 'T'; b[1] = 'K'; b[2] = '9'; b[3] = '8';
    call("w011", 0x03, 1, 0x81, 0, 1, 1, 0);
    _fmemset(b, 0xEE, 1024);
    call("r011", 0x02, 1, 0x81, 0, 1, 1, 1);
    call("v001x3", 0x04, 3, 0x81, 0, 0, 1, 0);
    call("p", 0x08, 0, 0x81, 0, 0, 0, 2);
    call("badh", 0x02, 1, 0x81, 0, 20, 1, 0);
    call("bads", 0x02, 1, 0x81, 0, 0, 0, 0);
    call("bad0", 0x02, 0, 0x81, 0, 0, 1, 0);
    call("d82", 0x02, 1, 0x82, 0, 0, 1, 0);
    call("st", 0x01, 0, 0x81, 0, 0, 0, 0);
    put("TK98 done\r\n");
    GlobalDOSFree(psel);
    _lclose(lf);
    return 0;
}
