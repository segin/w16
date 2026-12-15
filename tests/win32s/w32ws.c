/*
 * w32ws.c - W32WS.EXE, a Win32 probe of Win32s's WSOCK32 (ARCHITECTURE.md
 * 12.23a): WSOCK32 loaded, then one scenario of Windows Sockets calls
 * (startup, the database functions, a TCP socket's life, select, a UDP
 * datagram, asynchronous requests, errors), every answer and structure as
 * the Win32 program gets it in C:\W32WS.LOG. With the fake WINSOCK.DLL
 * (tests/win32s/wsfake.c) in the Windows directory, C:\W32WS.WSF shows
 * what WSOCK32 made of each call in 16 bits; without one, what WSOCK32 does
 * when there is no Windows Sockets.
 */
#include <windows.h>

void *memset(void *d, int c, unsigned n)
{
    unsigned char *p = d;
    while (n--)
        *p++ = (unsigned char)c;
    return d;
}

typedef UINT_PTR XSOCKET;
struct xsockaddr {
    short sin_family;
    unsigned short sin_port;
    unsigned long sin_addr;
    char sin_zero[8];
};
typedef struct {
    UINT fd_count;
    XSOCKET fd_array[64];
} XFDSET;
struct xtimeval {
    long tv_sec, tv_usec;
};
struct xhostent {
    char *h_name;
    char **h_aliases;
    short h_addrtype, h_length;
    char **h_addr_list;
};
struct xservent {
    char *s_name;
    char **s_aliases;
    short s_port;
    char *s_proto;
};
struct xprotoent {
    char *p_name;
    char **p_aliases;
    short p_proto;
};
typedef struct {
    WORD wVersion, wHighVersion;
    char szDescription[257];
    char szSystemStatus[129];
    unsigned short iMaxSockets, iMaxUdpDg;
    char *lpVendorInfo;
} XWSADATA;

static HANDLE out;

static void put(const char *s)
{
    DWORD n;
    WriteFile(out, s, lstrlenA(s), &n, NULL);
    FlushFileBuffers(out);
}

static void logf(const char *f, ...)
{
    char b[400];
    va_list a;
    va_start(a, f);
    wvsprintfA(b, f, a);
    va_end(a);
    lstrcatA(b, "\r\n");
    put(b);
}

static HINSTANCE ws;

static FARPROC fn(const char *name)
{
    FARPROC p = GetProcAddress(ws, name);
    if (!p)
        logf("noproc %s", name);
    return p;
}

#define CALL(type, name, args) ((type (PASCAL *) args)fn(name))

static void host(const char *what, struct xhostent *h)
{
    int i;
    if (!h) {
        logf("%s null", what);
        return;
    }
    logf("%s name=[%s] type=%d len=%d", what, h->h_name ? h->h_name : "(null)", h->h_addrtype, h->h_length);
    for (i = 0; h->h_aliases && h->h_aliases[i] && i < 4; i++)
        logf("  alias [%s]", h->h_aliases[i]);
    for (i = 0; h->h_addr_list && h->h_addr_list[i] && i < 4; i++)
        logf("  addr %08lX", *(unsigned long *)h->h_addr_list[i]);
}

static LRESULT CALLBACK wproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProcA(h, m, w, l);
}

/* a procedure called with three arguments (0, NULL, NULL: accept's
   shape): EAX its answer, EDX how many of the twelve bytes pushed are
   still there after it (ESP put back either way) */
unsigned __int64 call1(FARPROC p);
#pragma aux call1 = \
    "mov esi, esp" \
    "push 0" \
    "push 0" \
    "push 0" \
    "call eax" \
    "mov edx, esi" \
    "sub edx, esp" \
    "mov esp, esi" \
    parm [eax] value [edx eax] modify [ebx ecx esi edi];

void w32wsmain(void)
{
    XWSADATA d;
    struct xsockaddr a;
    XFDSET r, wr;
    struct xtimeval tv;
    char b[100];
    int rc, len;
    XSOCKET s, u;
    unsigned long arg;
    WNDCLASSA wc;
    HWND hw;
    out = CreateFileA("C:\\W32WS.LOG", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    SetLastError(0);
    ws = LoadLibraryA("WSOCK32.DLL");
    logf("load %d err=%lu", ws != 0, ws ? 0 : GetLastError());
    if (!ws)
        ExitProcess(0);
    {
        /* the exports: ordinals present, and the names that resolve */
        static const char *const names[] = {
            "accept", "bind", "closesocket", "connect", "getpeername", "getsockname", "getsockopt", "htonl",
            "htons", "inet_addr", "inet_ntoa", "ioctlsocket", "listen", "ntohl", "ntohs", "recv", "recvfrom",
            "select", "send", "sendto", "setsockopt", "shutdown", "socket", "gethostbyaddr", "gethostbyname",
            "getprotobyname", "getprotobynumber", "getservbyname", "getservbyport", "gethostname",
            "WSAAsyncSelect", "WSAAsyncGetHostByAddr", "WSAAsyncGetHostByName", "WSAAsyncGetProtoByNumber",
            "WSAAsyncGetProtoByName", "WSAAsyncGetServByPort", "WSAAsyncGetServByName", "WSACancelAsyncRequest",
            "WSASetBlockingHook", "WSAUnhookBlockingHook", "WSAGetLastError", "WSASetLastError",
            "WSACancelBlockingCall", "WSAIsBlocking", "WSAStartup", "WSACleanup", "__WSAFDIsSet", "WSARecvEx",
            "TransmitFile", "AcceptEx", "GetAcceptExSockaddrs", "EnumProtocolsA", "GetAddressByNameA",
            "GetNameByTypeA", "GetServiceA", "GetTypeByNameA", "SetServiceA", "inet_network", "getnetbyname",
            "rcmd", "rexec", "rresvport", "s_perror", "sethostname", "dn_expand", "WSApSetPostRoutine",
            "WsControl", "WEP", "WIN32SYSDLL", "Arecv", "Asend", "NPLoadNameSpaces", "MigrateWinsockConfiguration", 0 };
        FARPROC at[1201];
        int o, k;
        for (o = 1; o <= 1200; o++) {
            at[o] = GetProcAddress(ws, (LPCSTR)(UINT_PTR)o);
            if (at[o])
                logf("ord %d", o);
        }
        for (k = 0; names[k]; k++) {
            FARPROC p = GetProcAddress(ws, names[k]);
            if (p) {
                for (o = 1; o <= 1200 && at[o] != p; o++)
                    ;
                logf("name %s ord=%d", names[k], o <= 1200 ? o : 0);
            }
        }
    }
    {
        /* the extras, each with its NT prototype's arguments, all zero:
           what each answers and its last error */
        static const struct { const char *name; int n; } ex[] = {
            { "WSApSetPostRoutine", 1 }, { "inet_network", 1 }, { "getnetbyname", 1 }, { "rcmd", 6 },
            { "rexec", 6 }, { "rresvport", 1 }, { "sethostname", 2 }, { "dn_expand", 5 }, { "WSARecvEx", 4 },
            { "s_perror", 1 }, { "GetAddressByNameA", 10 }, { "GetAddressByNameW", 10 }, { "EnumProtocolsA", 3 },
            { "EnumProtocolsW", 3 }, { "GetTypeByNameA", 2 }, { "GetTypeByNameW", 2 }, { "GetNameByTypeA", 3 },
            { "GetNameByTypeW", 3 }, { "SetServiceA", 6 }, { "SetServiceW", 6 }, { "GetServiceA", 7 },
            { "GetServiceW", 7 }, { "NPLoadNameSpaces", 3 }, { "TransmitFile", 7 }, { 0, 0 } };
        int k;
        for (k = 0; ex[k].name; k++) {
            FARPROC p = GetProcAddress(ws, ex[k].name);
            DWORD r = 0xDEAD;
            if (!p) {
                logf("extra %s absent", ex[k].name);
                continue;
            }
            SetLastError(0);
            switch (ex[k].n) {
            case 1: r = ((DWORD (WINAPI *)(DWORD))p)(0); break;
            case 2: r = ((DWORD (WINAPI *)(DWORD, DWORD))p)(0, 0); break;
            case 3: r = ((DWORD (WINAPI *)(DWORD, DWORD, DWORD))p)(0, 0, 0); break;
            case 4: r = ((DWORD (WINAPI *)(DWORD, DWORD, DWORD, DWORD))p)(0, 0, 0, 0); break;
            case 5: r = ((DWORD (WINAPI *)(DWORD, DWORD, DWORD, DWORD, DWORD))p)(0, 0, 0, 0, 0); break;
            case 6: r = ((DWORD (WINAPI *)(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD))p)(0, 0, 0, 0, 0, 0); break;
            case 7: r = ((DWORD (WINAPI *)(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD))p)(0, 0, 0, 0, 0, 0, 0); break;
            case 10: r = ((DWORD (WINAPI *)(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD))p)(
                         0, 0, 0, 0, 0, 0, 0, 0, 0, 0); break;
            }
            logf("extra %s -> %08lX err=%lu", ex[k].name, r, GetLastError());
        }
    }
    {
        /* WEP and ordinal 24 called with three zero arguments: the answer,
           the last error, and how many bytes of arguments each takes off
           (3.1: WEP none, ordinal 24 twelve: it is accept) */
        static const struct { const char *what; LPCSTR at; } st[] = {
            { "WEP", "WEP" }, { "ord24", (LPCSTR)24 }, { 0, 0 } };
        int k;
        for (k = 0; st[k].what; k++) {
            FARPROC p = GetProcAddress(ws, st[k].at);
            unsigned __int64 v;
            if (!p) {
                logf("stack %s absent", st[k].what);
                continue;
            }
            SetLastError(0);
            v = call1(p);
            logf("stack %s -> %08lX err=%lu pops=%ld", st[k].what, (DWORD)v, GetLastError(),
                 12L - (long)((DWORD *)&v)[1]);
        }
    }
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "W32WSW";
    RegisterClassA(&wc);
    hw = CreateWindowA("W32WSW", "W32WS", WS_OVERLAPPED, 0, 0, 10, 10, NULL, NULL, wc.hInstance, NULL);
    /* before WSAStartup */
    s = CALL(XSOCKET, "socket", (int, int, int))(2, 1, 0);
    logf("socket.early %d err=%d", (int)s, CALL(int, "WSAGetLastError", (void))());
    ZeroMemory(&d, sizeof d);
    rc = CALL(int, "WSAStartup", (WORD, XWSADATA *))(0x0101, &d);
    logf("startup %d ver=%04X high=%04X desc=[%s] status=[%s] maxsock=%u maxudp=%u vendor=%d", rc, d.wVersion,
         d.wHighVersion, d.szDescription, d.szSystemStatus, d.iMaxSockets, d.iMaxUdpDg, d.lpVendorInfo != 0);
    if (rc) {
        logf("startup failed: err=%d", CALL(int, "WSAGetLastError", (void))());
        ExitProcess(0);
    }
    /* the database */
    ZeroMemory(b, sizeof b);
    len = CALL(int, "gethostname", (char *, int))(b, sizeof b);
    logf("gethostname %d [%s]", len, len ? "" : b);
    host("gethostbyname", CALL(struct xhostent *, "gethostbyname", (const char *))("example.w16"));
    host("gethostbyname.none", CALL(struct xhostent *, "gethostbyname", (const char *))("nohost"));
    logf("  err %d", CALL(int, "WSAGetLastError", (void))());
    arg = 0x0302010A;
    host("gethostbyaddr", CALL(struct xhostent *, "gethostbyaddr", (const char *, int, int))((char *)&arg, 4, 2));
    {
        struct xservent *sv = CALL(struct xservent *, "getservbyname", (const char *, const char *))("echo", "tcp");
        logf("getservbyname name=[%s] port=%04X proto=[%s]", sv ? sv->s_name : "-", sv ? (unsigned short)sv->s_port : 0,
             sv ? sv->s_proto : "-");
        sv = CALL(struct xservent *, "getservbyport", (int, const char *))(0x0700, "tcp");
        logf("getservbyport name=[%s]", sv ? sv->s_name : "-");
    }
    {
        struct xprotoent *p = CALL(struct xprotoent *, "getprotobyname", (const char *))("tcp");
        logf("getprotobyname name=[%s] proto=%d", p ? p->p_name : "-", p ? p->p_proto : -1);
        p = CALL(struct xprotoent *, "getprotobynumber", (int))(6);
        logf("getprotobynumber name=[%s]", p ? p->p_name : "-");
    }
    arg = CALL(unsigned long, "inet_addr", (const char *))("10.1.2.3");
    logf("inet_addr %08lX", arg);
    {
        char *t = CALL(char *, "inet_ntoa", (unsigned long))(0x0403020A);
        logf("inet_ntoa [%s]", t ? t : "NULL");
    }
    logf("htons %04X htonl %08lX ntohs %04X ntohl %08lX", CALL(unsigned short, "htons", (unsigned short))(0x1234),
         CALL(unsigned long, "htonl", (unsigned long))(0x12345678), CALL(unsigned short, "ntohs", (unsigned short))(0x1234),
         CALL(unsigned long, "ntohl", (unsigned long))(0x12345678));
    /* a TCP socket's life */
    s = CALL(XSOCKET, "socket", (int, int, int))(2, 1, 0);
    logf("socket %u", (unsigned)s);
    rc = 1;
    logf("setsockopt %d", CALL(int, "setsockopt", (XSOCKET, int, int, const char *, int))(s, 0xFFFF, 4, (char *)&rc, 4));
    len = 4;
    rc = 0;
    logf("getsockopt %d v=%d len=%d", CALL(int, "getsockopt", (XSOCKET, int, int, char *, int *))(s, 0xFFFF, 8, (char *)&rc, &len),
         rc, len);
    ZeroMemory(&a, sizeof a);
    a.sin_family = 2;
    a.sin_port = 0x5000;
    a.sin_addr = 0x0100007F;
    {
        /* WIN.INI [w32ws] host= (dotted) and port= give a real server to
           reach (W32WSRUN_TCP: the test host's SSH, through QEMU's 10.0.2.2) */
        char hb[32];
        int port = GetProfileIntA("w32ws", "port", 0);
        GetProfileStringA("w32ws", "host", "", hb, sizeof hb);
        if (hb[0])
            a.sin_addr = CALL(unsigned long, "inet_addr", (const char *))(hb);
        if (port)
            a.sin_port = (unsigned short)(((port & 0xFF) << 8) | ((port >> 8) & 0xFF));
    }
    {
        /* (with a real server: bound to any local address and port) */
        struct xsockaddr la = a;
        if (GetProfileIntA("w32ws", "port", 0)) {
            la.sin_addr = 0;
            la.sin_port = 0;
        }
        logf("bind %d", CALL(int, "bind", (XSOCKET, struct xsockaddr *, int))(s, &la, sizeof la));
    }
    logf("connect %d", CALL(int, "connect", (XSOCKET, struct xsockaddr *, int))(s, &a, sizeof a));
    logf("send %d", CALL(int, "send", (XSOCKET, const char *, int, int))(s, "abc", 3, 0));
    ZeroMemory(b, sizeof b);
    rc = CALL(int, "recv", (XSOCKET, char *, int, int))(s, b, sizeof b, 0);
    logf("recv %d [%s]", rc, b);
    arg = 1;
    logf("ioctlsocket.fionbio %d", CALL(int, "ioctlsocket", (XSOCKET, long, unsigned long *))(s, 0x8004667EL, &arg));
    arg = 0;
    logf("ioctlsocket.fionread %d arg=%lu", CALL(int, "ioctlsocket", (XSOCKET, long, unsigned long *))(s, 0x4004667FL, &arg),
         arg);
    len = sizeof a;
    ZeroMemory(&a, sizeof a);
    rc = CALL(int, "getsockname", (XSOCKET, struct xsockaddr *, int *))(s, &a, &len);
    logf("getsockname %d family=%d port=%04X addr=%08lX len=%d", rc, a.sin_family, a.sin_port, a.sin_addr, len);
    len = sizeof a;
    rc = CALL(int, "getpeername", (XSOCKET, struct xsockaddr *, int *))(s, &a, &len);
    logf("getpeername %d port=%04X len=%d", rc, a.sin_port, len);
    /* select */
    r.fd_count = 1;
    r.fd_array[0] = s;
    wr.fd_count = 2;
    wr.fd_array[0] = s;
    wr.fd_array[1] = s + 100;
    tv.tv_sec = 1;
    tv.tv_usec = 500;
    rc = CALL(int, "select", (int, XFDSET *, XFDSET *, XFDSET *, struct xtimeval *))(0, &r, &wr, NULL, &tv);
    logf("select %d read=%u write=%u", rc, r.fd_count, wr.fd_count);
    logf("isset %d", CALL(int, "__WSAFDIsSet", (XSOCKET, XFDSET *))(s, &r));
    /* async */
    logf("asyncselect %d", CALL(int, "WSAAsyncSelect", (XSOCKET, HWND, UINT, long))(s, hw, WM_USER + 5, 0x21));
    {
        char buf[1024];
        HANDLE t = CALL(HANDLE, "WSAAsyncGetHostByName", (HWND, UINT, const char *, char *, int))(hw, WM_USER + 6,
                                                                                                    "async.w16", buf,
                                                                                                    sizeof buf);
        logf("asyncgethostbyname %d", t != 0);
        {
            /* its answer: the message, and the hostent in the buffer
               (pointers as offsets into it) */
            /* (only with C:\W32WS.ASY: 3.1's WSOCK32 ends the program
               when WINSOCK's answer comes, so the comparison leaves it out) */
            static const char *const names[2] = { "async.w16", "nohost" };
            int k;
            for (k = 0; k < 2 && GetFileAttributesA("C:\\W32WS.ASY") != 0xFFFFFFFF; k++) {
                MSG m;
                DWORD start = GetTickCount();
                int got = 0;
                logf("async %s waiting", names[k]);
                if (k)
                    t = CALL(HANDLE, "WSAAsyncGetHostByName", (HWND, UINT, const char *, char *, int))(hw, WM_USER + 6,
                                                                                                         names[k], buf,
                                                                                                         sizeof buf);
                /* (WIN.INI [w32ws] wait=: milliseconds, 5000 by default) */
                while (GetTickCount() - start < (DWORD)GetProfileIntA("w32ws", "wait", 5000) && !got)
                    if (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
                        if (m.message == WM_USER + 6) {
                            logf("async %s msg wp=%s lp=%08lX", names[k], m.wParam == (WPARAM)t ? "task" : "other",
                                 m.lParam);
                            got = 1;
                        } else
                            DispatchMessageA(&m);
                    }
                if (!got)
                    logf("async %s no message after %lu ms", names[k], GetTickCount() - start);
                else if (!HIWORD(m.lParam)) {
                    struct xhostent *h = (struct xhostent *)buf;
                    logf("  name=%ld [%s] type=%d len=%d aliases=%ld addrs=%ld", (long)(h->h_name - buf),
                         h->h_name, h->h_addrtype, h->h_length, (long)((char *)h->h_aliases - buf),
                         (long)((char *)h->h_addr_list - buf));
                    logf("  alias0=%d addr0=%ld %08lX addr1=%d", h->h_aliases[0] != 0,
                         (long)(h->h_addr_list[0] - buf), *(unsigned long *)h->h_addr_list[0],
                         h->h_addr_list[1] != 0);
                }
            }
            t = CALL(HANDLE, "WSAAsyncGetHostByName", (HWND, UINT, const char *, char *, int))(hw, WM_USER + 6,
                                                                                                 "cancel.w16", buf,
                                                                                                 sizeof buf);
        }
        logf("cancelasync %d", CALL(int, "WSACancelAsyncRequest", (HANDLE))(t));
    }
    logf("shutdown %d", CALL(int, "shutdown", (XSOCKET, int))(s, 2));
    logf("closesocket %d", CALL(int, "closesocket", (XSOCKET))(s));
    /* a UDP datagram */
    u = CALL(XSOCKET, "socket", (int, int, int))(2, 2, 0);
    logf("socket.udp %u", (unsigned)u);
    a.sin_port = 0x3500;
    a.sin_addr = 0x08080808;
    logf("sendto %d", CALL(int, "sendto", (XSOCKET, const char *, int, int, struct xsockaddr *, int))(u, "q", 1, 0, &a,
                                                                                                        sizeof a));
    len = sizeof a;
    ZeroMemory(b, sizeof b);
    rc = CALL(int, "recvfrom", (XSOCKET, char *, int, int, struct xsockaddr *, int *))(u, b, sizeof b, 0, &a, &len);
    logf("recvfrom %d [%s] port=%04X addr=%08lX len=%d", rc, b, a.sin_port, a.sin_addr, len);
    logf("closesocket.udp %d", CALL(int, "closesocket", (XSOCKET))(u));
    /* errors and the blocking hook */
    CALL(void, "WSASetLastError", (int))(10035);
    logf("lasterror %d", CALL(int, "WSAGetLastError", (void))());
    logf("isblocking %d", CALL(int, "WSAIsBlocking", (void))());
    logf("setblockinghook %d", CALL(FARPROC, "WSASetBlockingHook", (FARPROC))((FARPROC)wproc) != 0);
    logf("unhook %d", CALL(int, "WSAUnhookBlockingHook", (void))());
    logf("cleanup %d", CALL(int, "WSACleanup", (void))());
    put("W32WS end\r\n");
    CloseHandle(out);
    ExitProcess(0);
}
