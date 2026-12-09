/*
 * sh16.c - SH16: key handles whose low word is not a key's node: Win32's
 * predefined keys (HKEY_CLASSES_ROOT 80000000h, HKEY_CURRENT_USER
 * 80000001h, HKEY_LOCAL_MACHINE 80000002h, HKEY_USERS 80000003h), which
 * Win32s's WIN32S16.DLL passes to SHELL.DLL as they are (7-Zip's File
 * Manager opening HKEY_CURRENT_USER\Software\7-Zip), and MAKELONG(n, 1)
 * for n a hash bucket's entry (1..37), the first entry after them, and
 * the top node's ".classes" (and a sweep of low words 0-45). For each: RegQueryValue, RegEnumKey,
 * RegOpenKey of a missing key; then RegCreateKey, RegSetValue,
 * RegQueryValue, RegEnumKey and RegDeleteKey below two of them, REG.DAT
 * copied after each step (C:\R<nn>.DAT). Run as the shell
 * (tests/shellprobe.sh SH16). Each case is announced before it runs, so a
 * hang shows where.
 */
#include <windows.h>

#define TK_REF "sh16ref.h"
#include "tklog.h"
#include "shprobe.h"

static char buf[300];

static void say(const char *s)
{
    out("case ");
    out(s);
    out("\r\n");
}

static void query(const char *nm, HKEY k, LPCSTR sub)
{
    char n[64];
    LONG r, cb = sizeof buf;
    say(nm);
    buf[0] = 'X';
    buf[1] = 0;
    r = RegQueryValue(k, sub, buf, &cb);
    obs_l(nm, r);
    suffix(n, nm, ".text");
    obs_s(n, buf);
}

static void enumk(const char *nm, HKEY k, DWORD i)
{
    char n[64];
    LONG r;
    say(nm);
    buf[0] = 'X';
    buf[1] = 0;
    r = RegEnumKey(k, i, buf, sizeof buf);
    obs_l(nm, r);
    suffix(n, nm, ".name");
    obs_s(n, buf);
}

static void openk(const char *nm, HKEY k, LPCSTR sub)
{
    char n[64];
    HKEY h = (HKEY)0x12345678L;
    LONG r;
    say(nm);
    r = RegOpenKey(k, sub, &h);
    obs_l(nm, r);
    suffix(n, nm, ".h");
    obs_l(n, (LONG)h);
    if (r == ERROR_SUCCESS)
        RegCloseKey(h);
}

static void createk(const char *nm, HKEY k, LPCSTR sub)
{
    char n[64];
    HKEY h = (HKEY)0x12345678L;
    LONG r;
    say(nm);
    r = RegCreateKey(k, sub, &h);
    obs_l(nm, r);
    suffix(n, nm, ".h");
    obs_l(n, (LONG)h);
    if (r == ERROR_SUCCESS)
        RegCloseKey(h);
}

static const struct { const char *nm; DWORD k; } keys[] = {
    { "w32cr", 0x80000000L },
    { "w32cu", 0x80000001L },
    { "w32lm", 0x80000002L },
    { "w32us", 0x80000003L },
    { "b1", 0x00010001L },
    { "b2", 0x00010002L },
    { "b37", 0x00010025L },
    { "e38", 0x00010026L },
    { 0, 0 }
};

int __cdecl tmain(void)
{
    char n[64];
    int i;
    DWORD j;

    WaitEvent(0);
    InitApp((HINSTANCE)init_regs[5]);
    out("SH16 key handles that are not keys\r\n");
    snapshot("R00.DAT");

    for (i = 0; keys[i].nm; i++) {
        HKEY k = (HKEY)keys[i].k;
        suffix(n, keys[i].nm, ".q");
        query(n, k, NULL);
        suffix(n, keys[i].nm, ".enum0");
        enumk(n, k, 0);
        suffix(n, keys[i].nm, ".open");
        openk(n, k, "w16none");
    }

    /* which low words stand for the top node: RegEnumKey's first name for
       MAKELONG(n, 1) and MAKELONG(n, 8000h), n 0..45 */
    {
        WORD lo, hi;
        for (hi = 1; hi; hi = hi == 1 ? 0x8000 : 0)
            for (lo = 0; lo <= 45; lo++) {
                LONG r;
                char nm2[24];
                buf[0] = 'X';
                buf[1] = 0;
                r = RegEnumKey((HKEY)MAKELONG(lo, hi), 0, buf, sizeof buf);
                lstrcpy(nm2, hi == 1 ? "sweep1." : "sweep8.");
                nm2[7] = (char)('0' + lo / 10);
                nm2[8] = (char)('0' + lo % 10);
                nm2[9] = 0;
                obs_l(nm2, r);
                suffix(n, nm2, ".name");
                obs_s(n, buf);
            }
    }

    /* below HKEY_CURRENT_USER and HKEY_LOCAL_MACHINE */
    createk("cu.create", (HKEY)0x80000001L, "w16cu");
    snapshot("R01.DAT");
    say("cu.set");
    obs_l("cu.set", RegSetValue((HKEY)0x80000001L, "w16cu", REG_SZ, "vcu", 3));
    query("cu.q", (HKEY)0x80000001L, "w16cu");
    snapshot("R02.DAT");
    createk("lm.create", (HKEY)0x80000002L, "w16lm\\sub");
    snapshot("R03.DAT");
    openk("cu.open.none", (HKEY)0x80000001L, "w16none");
    openk("cu.open", (HKEY)0x80000001L, "w16cu");
    openk("lm.open", (HKEY)0x80000002L, "w16lm\\sub");
    query("cr.q.cu", (HKEY)HKEY_CLASSES_ROOT, "w16cu");
    query("top.q.cu", (HKEY)0L, "w16cu");
    for (j = 0; j < 4; j++) {
        suffix(n, "cu.enum", j == 0 ? "0" : j == 1 ? "1" : j == 2 ? "2" : "3");
        enumk(n, (HKEY)0x80000001L, j);
    }
    say("cu.delete");
    obs_l("cu.delete", RegDeleteKey((HKEY)0x80000001L, "w16cu"));
    say("lm.delete");
    obs_l("lm.delete", RegDeleteKey((HKEY)0x80000002L, "w16lm"));
    snapshot("R04.DAT");
    out("SH16 done\r\n");
    return failures;
}
