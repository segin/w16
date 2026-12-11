/*
 * dde.c - w16's USER32: DDEML, through 16-bit DDEML.DLL. Its handles
 * (instances, HSZs, HCONVs, HDDEDATAs) are DWORDs in 16 bits too and pass
 * as they are; CONVCONTEXT and CONVINFO are converted, the callback is a
 * 16-bit procedure calling the Win32 one, DdeAccessData's pointer the
 * 16-bit one's flat address. The DDE lParam packing functions are
 * Windows 3.1's: both values in the lParam's words.
 */
#include "thunk32.h"
#include "user32i.h"

#define LOW(v)  ((u32)(v) & 0xFFFFu)
#define HIGH(v) (((u32)(v) >> 16) & 0xFFFFu)

/* a failure (0) sets ERROR_INVALID_PARAMETER, as Win32s's DDE functions do
   (W32ALL on 3.1) */
static u32 r57(u32 r)
{
    if (!r)
        SetLastError(0x57);
    return r;
}

static u32 dproc(const char *name, u32 *cache)
{
    if (!*cache)
        *cache = t32_proc("DDEML", name);
    return *cache;
}

#define DDE16(var, name) static u32 var; T16ARGS a; a.n = 0; (void)dproc(name, &var)

/* CONVCONTEXT: cb, wFlags, wCountryID, iCodePage, dwLangID, dwSecurity */
#pragma pack(push, 1)
typedef struct { u16 cb, wFlags, wCountryID; s16 iCodePage; u32 dwLangID, dwSecurity; } CC16;
typedef struct {
    u32 cb, hUser, hConvPartner, hszSvcPartner, hszServiceReq, hszTopic, hszItem;
    u16 wFmt, wType, wStatus, wConvst, wLastError;
    u32 hConvList;
    CC16 ConvCtxt;
} CI16;
#pragma pack(pop)

static void cc16_from32(CC16 *d, const u32 *s)
{
    d->cb = sizeof *d;
    d->wFlags = (u16)s[1];
    d->wCountryID = (u16)s[2];
    d->iCodePage = (s16)s[3];
    d->dwLangID = s[4];
    d->dwSecurity = s[5];
}

static void cc32_from16(u32 *d, const CC16 *s)
{
    d[0] = 36;
    d[1] = s->wFlags;
    d[2] = s->wCountryID;
    d[3] = (u32)(s32)s->iCodePage;
    d[4] = s->dwLangID;
    d[5] = s->dwSecurity;
    d[6] = d[7] = d[8] = 0;
}

/* the callback: (UINT, UINT, HCONV, HSZ, HSZ, HDDEDATA, DWORD, DWORD),
   fourteen words after the Win32 procedure */
typedef u32 (__stdcall *DDECB)(u32, u32, u32, u32, u32, u32, u32, u32);

static u32 __stdcall dde_cb_in(u32 proc, u32 type, u32 fmt, u32 a1, u32 a0, u32 b1, u32 b0,
                               u32 c1, u32 c0, u32 d1, u32 d0, u32 e1, u32 e0, u32 f1, u32 f0)
{
    return ((DDECB)proc)(type, fmt, a0 | (a1 << 16), b0 | (b1 << 16), c0 | (c1 << 16),
                         d0 | (d1 << 16), e0 | (e1 << 16), f0 | (f1 << 16));
}

u32 __stdcall DdeInitializeA(u32 *inst, u32 proc, u32 cmd, u32 res)
{
    u32 p, cb, r;
    DDE16(f, "DDEINITIALIZE");
    cb = proc ? t32_cbx((u32)dde_cb_in, 14, T32_CB_WORDS_DATA, proc) : 0;
    p = t32_ptr(inst, 4);
    t32_d(&a, p);
    t32_d(&a, cb);
    t32_d(&a, cmd);
    t32_d(&a, res);
    r = t32_call(f, &a) & 0xFFFFu;
    t32_free(p);
    return r57(r);
}

u32 __stdcall DdeUninitialize(u32 inst)
{
    DDE16(f, "DDEUNINITIALIZE");
    t32_d(&a, inst);
    return r57(t32_call(f, &a) & 0xFFFFu);
}

static u32 connect(u32 f, u32 inst, u32 svc, u32 topic, u32 list, int has_list, const u32 *cc)
{
    T16ARGS a;
    CC16 c;
    u32 p = 0, r;
    if (cc) {
        cc16_from32(&c, cc);
        p = t32_ptr(&c, sizeof c);
    }
    a.n = 0;
    t32_d(&a, inst);
    t32_d(&a, svc);
    t32_d(&a, topic);
    if (has_list)
        t32_d(&a, list);
    t32_d(&a, p);
    r = t32_call(f, &a);
    t32_free(p);
    return r;
}

u32 __stdcall DdeConnect(u32 inst, u32 svc, u32 topic, const u32 *cc)
{
    static u32 f;
    return r57(connect(dproc("DDECONNECT", &f), inst, svc, topic, 0, 0, cc));
}

u32 __stdcall DdeConnectList(u32 inst, u32 svc, u32 topic, u32 list, const u32 *cc)
{
    static u32 f;
    return r57(connect(dproc("DDECONNECTLIST", &f), inst, svc, topic, list, 1, cc));
}

static u32 d1(const char *name, u32 *cache, u32 v)
{
    T16ARGS a;
    a.n = 0;
    t32_d(&a, v);
    return t32_call(dproc(name, cache), &a);
}

static u32 d2(const char *name, u32 *cache, u32 v, u32 w)
{
    T16ARGS a;
    a.n = 0;
    t32_d(&a, v);
    t32_d(&a, w);
    return t32_call(dproc(name, cache), &a);
}

u32 __stdcall DdeDisconnect(u32 h) { static u32 f; return r57(d1("DDEDISCONNECT", &f, h) & 0xFFFFu); }
u32 __stdcall DdeDisconnectList(u32 h) { static u32 f; return r57(d1("DDEDISCONNECTLIST", &f, h) & 0xFFFFu); }
u32 __stdcall DdeReconnect(u32 h) { static u32 f; return r57(d1("DDERECONNECT", &f, h)); }
u32 __stdcall DdeUnaccessData(u32 h) { static u32 f; return r57(d1("DDEUNACCESSDATA", &f, h) & 0xFFFFu); }
u32 __stdcall DdeFreeDataHandle(u32 h) { static u32 f; return r57(h ? d1("DDEFREEDATAHANDLE", &f, h) & 0xFFFFu : 0); }
u32 __stdcall DdeGetLastError(u32 i) { static u32 f; return d1("DDEGETLASTERROR", &f, i) & 0xFFFFu; }
u32 __stdcall DdeQueryNextServer(u32 l, u32 c) { static u32 f; return r57(d2("DDEQUERYNEXTSERVER", &f, l, c)); }
u32 __stdcall DdeFreeStringHandle(u32 i, u32 h) { static u32 f; return r57(d2("DDEFREESTRINGHANDLE", &f, i, h) & 0xFFFFu); }
u32 __stdcall DdeKeepStringHandle(u32 i, u32 h) { static u32 f; return r57(d2("DDEKEEPSTRINGHANDLE", &f, i, h) & 0xFFFFu); }

u32 __stdcall DdeCmpStringHandles(u32 h1, u32 h2)
{
    static u32 f;
    return r57((u32)(s32)(s16)d2("DDECMPSTRINGHANDLES", &f, h1, h2));
}

u32 __stdcall DdeQueryConvInfo(u32 hconv, u32 tid, u32 *ci)
{
    CI16 c;
    u32 p, r;
    DDE16(f, "DDEQUERYCONVINFO");
    if (!ci)
        return r57(0);
    t32_zero(&c, sizeof c);
    c.cb = sizeof c;
    p = t32_ptr(&c, sizeof c);
    t32_d(&a, hconv);
    t32_d(&a, tid);
    t32_d(&a, p);
    r = t32_call(f, &a);
    t32_free(p);
    if (!r)
        return r57(0);
    ci[0] = 96;
    ci[1] = c.hUser; ci[2] = c.hConvPartner; ci[3] = c.hszSvcPartner;
    ci[4] = c.hszServiceReq; ci[5] = c.hszTopic; ci[6] = c.hszItem;
    ci[7] = c.wFmt; ci[8] = c.wType; ci[9] = c.wStatus; ci[10] = c.wConvst;
    ci[11] = c.wLastError; ci[12] = c.hConvList;
    cc32_from16(&ci[13], &c.ConvCtxt);
    ci[22] = ci[23] = 0;                /* hwnd, hwndPartner (UNVERIFIED) */
    return r57(96);
}

u32 __stdcall DdeSetUserHandle(u32 hconv, u32 id, u32 user)
{
    DDE16(f, "DDESETUSERHANDLE");
    t32_d(&a, hconv);
    t32_d(&a, id);
    t32_d(&a, user);
    return r57(t32_call(f, &a) & 0xFFFFu);
}

u32 __stdcall DdeEnableCallback(u32 inst, u32 hconv, u32 cmd)
{
    DDE16(f, "DDEENABLECALLBACK");
    t32_d(&a, inst);
    t32_d(&a, hconv);
    t32_w(&a, cmd);
    return r57(t32_call(f, &a) & 0xFFFFu);
}

u32 __stdcall DdeNameService(u32 inst, u32 h1, u32 h2, u32 cmd)
{
    DDE16(f, "DDENAMESERVICE");
    t32_d(&a, inst);
    t32_d(&a, h1);
    t32_d(&a, h2);
    t32_w(&a, cmd);
    return r57(t32_call(f, &a));
}

u32 __stdcall DdeClientTransaction(const u8 *data, u32 cb, u32 hconv, u32 item, u32 fmt,
                                   u32 type, u32 timeout, u32 *result)
{
    u32 pd = 0, pr = 0, r;
    DDE16(f, "DDECLIENTTRANSACTION");
    /* data a buffer of cb bytes, or a data handle (cb FFFFFFFFh) */
    if (data && cb != 0xFFFFFFFFu)
        pd = t32_ptr(data, cb);
    else
        pd = (u32)data;
    if (result)
        pr = t32_ptr(result, 4);
    t32_d(&a, pd);
    t32_d(&a, cb);
    t32_d(&a, hconv);
    t32_d(&a, item);
    t32_w(&a, fmt);
    t32_w(&a, type);
    t32_d(&a, timeout);
    t32_d(&a, pr);
    r = t32_call(f, &a);
    if (data && cb != 0xFFFFFFFFu)
        t32_free(pd);
    t32_free(pr);
    return r57(r);
}

u32 __stdcall DdeAbandonTransaction(u32 inst, u32 hconv, u32 id)
{
    DDE16(f, "DDEABANDONTRANSACTION");
    t32_d(&a, inst);
    t32_d(&a, hconv);
    t32_d(&a, id);
    return r57(t32_call(f, &a) & 0xFFFFu);
}

u32 __stdcall DdePostAdvise(u32 inst, u32 topic, u32 item)
{
    DDE16(f, "DDEPOSTADVISE");
    t32_d(&a, inst);
    t32_d(&a, topic);
    t32_d(&a, item);
    return r57(t32_call(f, &a) & 0xFFFFu);
}

u32 __stdcall DdeCreateDataHandle(u32 inst, const u8 *src, u32 cb, u32 off, u32 item,
                                  u32 fmt, u32 cmd)
{
    u32 p, r;
    DDE16(f, "DDECREATEDATAHANDLE");
    p = src ? t32_ptr(src, cb + off) : 0;
    t32_d(&a, inst);
    t32_d(&a, p);
    t32_d(&a, cb);
    t32_d(&a, off);
    t32_d(&a, item);
    t32_w(&a, fmt);
    t32_w(&a, cmd);
    r = t32_call(f, &a);
    t32_free(p);
    return r57(r);
}

static u32 data_io(const char *name, u32 *cache, u32 h, u8 *buf, u32 cb, u32 off)
{
    T16ARGS a;
    u32 p = buf ? t32_ptr(buf, cb) : 0, r;
    a.n = 0;
    t32_d(&a, h);
    t32_d(&a, p);
    t32_d(&a, cb);
    t32_d(&a, off);
    r = t32_call(dproc(name, cache), &a);
    t32_free(p);
    return r;
}

u32 __stdcall DdeAddData(u32 h, u8 *src, u32 cb, u32 off)
{
    static u32 f;
    return r57(data_io("DDEADDDATA", &f, h, src, cb, off));
}

u32 __stdcall DdeGetData(u32 h, u8 *dst, u32 cb, u32 off)
{
    static u32 f;
    return r57(data_io("DDEGETDATA", &f, h, dst, cb, off));
}

u32 __stdcall DdeAccessData(u32 h, u32 *size)
{
    u32 p = size ? t32_ptr(size, 4) : 0, r;
    DDE16(f, "DDEACCESSDATA");
    t32_d(&a, h);
    t32_d(&a, p);
    r = t32_call(f, &a);
    t32_free(p);
    return r57(t32_flat(r));
}

u32 __stdcall DdeCreateStringHandleA(u32 inst, const char *s, u32 cp)
{
    u32 p = t32_str(s), r;
    DDE16(f, "DDECREATESTRINGHANDLE");
    t32_d(&a, inst);
    t32_d(&a, p);
    t32_w(&a, cp);
    r = t32_call(f, &a);
    t32_unstr(p, s);
    return r57(r);
}

u32 __stdcall DdeQueryStringA(u32 inst, u32 hsz, char *buf, u32 cb, u32 cp)
{
    u32 p = buf ? t32_ptr(buf, cb) : 0, r;
    DDE16(f, "DDEQUERYSTRING");
    t32_d(&a, inst);
    t32_d(&a, hsz);
    t32_d(&a, p);
    t32_d(&a, cb);
    t32_w(&a, cp);
    r = t32_call(f, &a);
    t32_free(p);
    return r57(r);
}

/* ---- the DDE messages' lParam: Windows 3.1's, two words ---- */

u32 __stdcall PackDDElParam__(u32 msg, u32 lo, u32 hi)
{
    (void)msg;
    return LOW(lo) | (LOW(hi) << 16);
}

u32 __stdcall UnpackDDElParam(u32 msg, u32 lp, u32 *lo, u32 *hi)
{
    (void)msg;
    if (lo)
        *lo = LOW(lp);
    if (hi)
        *hi = HIGH(lp);
    return 1;
}

u32 __stdcall FreeDDElParam(u32 msg, u32 lp)
{
    (void)msg, (void)lp;
    return 1;
}

u32 __stdcall ReuseDDElParam__(u32 lp, u32 in, u32 out, u32 lo, u32 hi)
{
    (void)lp, (void)in, (void)out;
    return LOW(lo) | (LOW(hi) << 16);
}
