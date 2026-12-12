/*
 * math.c - w16's CRTDLL: the maths functions, on fpu.asm's x87 cores:
 * errno EDOM for an argument out of the domain (sqrt and log of a
 * negative, asin of more than 1), ERANGE for a result too large; the
 * float.h functions (_control87, _controlfp, _clearfp, _statusfp,
 * _fpreset, _fpclass, _isnan, _finite, _copysign, _chgsign, _logb,
 * _scalb, _nextafter); the Bessel functions; _hypot and _cabs.
 */
#include "crt.h"

double __cdecl crt_fsqrt(double);
double __cdecl crt_fabs(double);
double __cdecl crt_fsin(double);
double __cdecl crt_fcos(double);
double __cdecl crt_ftan(double);
double __cdecl crt_fatan2(double, double);
double __cdecl crt_fln(double);
double __cdecl crt_flog10(double);
double __cdecl crt_fexp(double);
double __cdecl crt_fpowpos(double, double);
double __cdecl crt_ffmod(double, double);
double __cdecl crt_ffloor(double);
double __cdecl crt_fceil(double);
double __cdecl crt_ftrunc(double);
double __cdecl crt_fscale(double, int);
double __cdecl crt_fxtract(double, int *);
unsigned __cdecl crt_getcw(void);
void __cdecl crt_setcw(unsigned);
unsigned __cdecl crt_getsw(void);
unsigned __cdecl crt_clearsw(void);
void __cdecl crt_finit(void);
int crt_classify(double v);
extern double crt_HUGE_dll;

#define HI(x) (((DWORD *)&(x))[1])
#define LO(x) (((DWORD *)&(x))[0])
#define PI 3.14159265358979323846
#define HUGE crt_HUGE_dll

static int isnan_(double x)
{
    return ((HI(x) >> 20) & 0x7FF) == 0x7FF && ((HI(x) & 0xFFFFF) || LO(x));
}

static double nan_(void)
{
    double r;
    HI(r) = 0xFFF80000UL;               /* (the "indefinite": -1.#IND) */
    LO(r) = 0;
    return r;
}

static double domain(void)
{
    crt_errno = EDOM;
    return nan_();
}

static double range(double r)
{
    crt_errno = ERANGE;
    return r;
}

double __cdecl sqrt(double x)
{
    if (x < 0)
        return domain();
    return crt_fsqrt(x);
}

double __cdecl fabs(double x)
{
    return crt_fabs(x);
}

/* sin, cos, tan: fsin's own range (2^63); beyond it, a total loss of
   precision (ERANGE, 0) */
double __cdecl sin(double x)
{
    if (crt_fabs(x) >= 9.2233720368547758e18)
        return range(0.0);
    return crt_fsin(x);
}

double __cdecl cos(double x)
{
    if (crt_fabs(x) >= 9.2233720368547758e18)
        return range(0.0);
    return crt_fcos(x);
}

double __cdecl tan(double x)
{
    if (crt_fabs(x) >= 9.2233720368547758e18)
        return range(0.0);
    return crt_ftan(x);
}

double __cdecl atan(double x)
{
    return crt_fatan2(x, 1.0);
}

double __cdecl atan2(double y, double x)
{
    if (y == 0 && x == 0)
        return domain();
    return crt_fatan2(y, x);
}

double __cdecl asin(double x)
{
    if (x > 1 || x < -1)
        return domain();
    return crt_fatan2(x, crt_fsqrt(1 - x * x));
}

double __cdecl acos(double x)
{
    if (x > 1 || x < -1)
        return domain();
    return crt_fatan2(crt_fsqrt(1 - x * x), x);
}

double __cdecl exp(double x)
{
    if (x > 709.782712893384)
        return range(HUGE);
    if (x < -745.1332191019412)
        return range(0.0);
    return crt_fexp(x);
}

double __cdecl log(double x)
{
    if (x < 0)
        return domain();
    if (x == 0)
        return range(-HUGE);
    return crt_fln(x);
}

double __cdecl log10(double x)
{
    if (x < 0)
        return domain();
    if (x == 0)
        return range(-HUGE);
    return crt_flog10(x);
}

double __cdecl pow(double x, double y)
{
    double r;
    if (y == 0)
        return 1.0;
    if (x == 0) {
        if (y < 0)
            return domain();
        return 0.0;
    }
    if (x < 0) {
        double t = crt_ftrunc(y);
        if (t != y)
            return domain();    /* (a negative base to a fractional power) */
        r = crt_fpowpos(-x, y);
        /* odd integer powers keep the sign */
        if (crt_ffmod(t, 2.0) != 0)
            r = -r;
    } else
        r = crt_fpowpos(x, y);
    if (crt_classify(r) == 1)
        crt_errno = ERANGE;
    return r;
}

double __cdecl fmod(double x, double y)
{
    if (y == 0)
        return 0.0;
    return crt_ffmod(x, y);
}

double __cdecl floor(double x)
{
    return crt_ffloor(x);
}

double __cdecl ceil(double x)
{
    return crt_fceil(x);
}

double __cdecl sinh(double x)
{
    double e;
    if (crt_fabs(x) > 710.4758600739439)
        return range(x < 0 ? -HUGE : HUGE);
    e = crt_fexp(x);
    return (e - 1 / e) / 2;
}

double __cdecl cosh(double x)
{
    double e;
    if (crt_fabs(x) > 710.4758600739439)
        return range(HUGE);
    e = crt_fexp(x);
    return (e + 1 / e) / 2;
}

double __cdecl tanh(double x)
{
    double e;
    if (x > 20)
        return 1.0;
    if (x < -20)
        return -1.0;
    e = crt_fexp(2 * x);
    return (e - 1) / (e + 1);
}

double __cdecl modf(double x, double *ip)
{
    double t = crt_ftrunc(x);
    *ip = t;
    return x - t;
}

double __cdecl frexp(double x, int *ex)
{
    int e;
    double m;
    if (x == 0 || crt_classify(x)) {
        *ex = 0;
        return x;
    }
    m = crt_fxtract(x, &e);             /* 1 <= |m| < 2 */
    *ex = e + 1;
    return m / 2;
}

double __cdecl ldexp(double x, int e)
{
    double r = crt_fscale(x, e);
    if (crt_classify(r) == 1)
        crt_errno = ERANGE;
    return r;
}

double __cdecl _hypot(double x, double y)
{
    double r;
    x = crt_fabs(x);
    y = crt_fabs(y);
    if (x < y) {
        double t = x;
        x = y;
        y = t;
    }
    if (x == 0)
        return 0.0;
    y /= x;
    r = x * crt_fsqrt(1 + y * y);
    if (crt_classify(r) == 1)
        crt_errno = ERANGE;
    return r;
}

struct complex_ { double x, y; };

double __cdecl _cabs(struct complex_ z)
{
    return _hypot(z.x, z.y);
}

/* ---- float.h ---- */

int __cdecl _isnan(double x)
{
    return isnan_(x);
}

int __cdecl _finite(double x)
{
    return ((HI(x) >> 20) & 0x7FF) != 0x7FF;
}

double __cdecl _copysign(double x, double y)
{
    HI(x) = (HI(x) & 0x7FFFFFFFUL) | (HI(y) & 0x80000000UL);
    return x;
}

double __cdecl _chgsign(double x)
{
    HI(x) ^= 0x80000000UL;
    return x;
}

double __cdecl _logb(double x)
{
    int e;
    if (x == 0)
        return range(-HUGE);
    crt_fxtract(x, &e);
    return (double)e;
}

double __cdecl _scalb(double x, long e)
{
    return ldexp(x, (int)e);
}

double __cdecl _nextafter(double x, double y)
{
    if (isnan_(x) || isnan_(y))
        return x + y;
    if (x == y)
        return x;
    if (x == 0) {
        HI(x) = HI(y) & 0x80000000UL;
        LO(x) = 1;
        return x;
    }
    if ((x < y) == (x > 0)) {
        /* away from zero: the magnitude up one */
        if (++LO(x) == 0)
            HI(x)++;
    } else {
        if (LO(x)-- == 0)
            HI(x)--;
    }
    return x;
}

int __cdecl _fpclass(double x)
{
    int neg = (HI(x) & 0x80000000UL) != 0, ex = (int)((HI(x) >> 20) & 0x7FF);
    int frac = (HI(x) & 0xFFFFF) || LO(x);
    if (ex == 0x7FF) {
        if (!frac)
            return neg ? 0x0004 : 0x0200;               /* _FPCLASS_NINF, _FPCLASS_PINF */
        return (HI(x) & 0x80000) ? 0x0002 : 0x0001;     /* _FPCLASS_QNAN, _FPCLASS_SNAN */
    }
    if (!ex)
        return !frac ? (neg ? 0x0020 : 0x0040) : (neg ? 0x0010 : 0x0080);  /* zeros, denormals */
    return neg ? 0x0008 : 0x0100;                       /* _FPCLASS_NN, _FPCLASS_PN */
}

/* the control word in Microsoft's bit order (_EM_*, _RC_*, _PC_*, _IC_*)
   from and to the x87's */
static unsigned cw_from87(unsigned w)
{
    unsigned r = 0;
    if (w & 0x01) r |= 0x10;            /* _EM_INVALID */
    if (w & 0x02) r |= 0x80000;         /* _EM_DENORMAL */
    if (w & 0x04) r |= 0x08;            /* _EM_ZERODIVIDE */
    if (w & 0x08) r |= 0x04;            /* _EM_OVERFLOW */
    if (w & 0x10) r |= 0x02;            /* _EM_UNDERFLOW */
    if (w & 0x20) r |= 0x01;            /* _EM_INEXACT */
    switch (w & 0xC00) {
    case 0x400: r |= 0x100; break;      /* _RC_DOWN */
    case 0x800: r |= 0x200; break;      /* _RC_UP */
    case 0xC00: r |= 0x300; break;      /* _RC_CHOP */
    }
    switch (w & 0x300) {
    case 0x000: r |= 0x20000; break;    /* _PC_24 */
    case 0x200: r |= 0x10000; break;    /* _PC_53 */
    }
    if (w & 0x1000)
        r |= 0x40000;                   /* _IC_AFFINE */
    return r;
}

static unsigned cw_to87(unsigned r)
{
    unsigned w = 0;
    if (r & 0x10) w |= 0x01;
    if (r & 0x80000) w |= 0x02;
    if (r & 0x08) w |= 0x04;
    if (r & 0x04) w |= 0x08;
    if (r & 0x02) w |= 0x10;
    if (r & 0x01) w |= 0x20;
    switch (r & 0x300) {
    case 0x100: w |= 0x400; break;
    case 0x200: w |= 0x800; break;
    case 0x300: w |= 0xC00; break;
    }
    switch (r & 0x30000) {
    case 0x20000: break;
    case 0x10000: w |= 0x200; break;
    default: w |= 0x300; break;
    }
    if (r & 0x40000)
        w |= 0x1000;
    return w;
}

unsigned __cdecl _control87(unsigned v, unsigned mask)
{
    unsigned cur = cw_from87(crt_getcw());
    if (mask) {
        cur = (cur & ~mask) | (v & mask);
        crt_setcw(cw_to87(cur) | 0x40);  /* (bit 6, reserved, as set) */
    }
    return cur;
}

unsigned __cdecl _controlfp(unsigned v, unsigned mask)
{
    return _control87(v, mask & ~0x80000UL);   /* (_EM_DENORMAL left alone) */
}

static unsigned sw_from87(unsigned s)
{
    unsigned r = 0;
    if (s & 0x01) r |= 0x10;            /* _SW_INVALID */
    if (s & 0x02) r |= 0x80000;         /* _SW_DENORMAL */
    if (s & 0x04) r |= 0x08;            /* _SW_ZERODIVIDE */
    if (s & 0x08) r |= 0x04;            /* _SW_OVERFLOW */
    if (s & 0x10) r |= 0x02;            /* _SW_UNDERFLOW */
    if (s & 0x20) r |= 0x01;            /* _SW_INEXACT */
    return r;
}

unsigned __cdecl _statusfp(void)
{
    return sw_from87(crt_getsw());
}

unsigned __cdecl _clearfp(void)
{
    return sw_from87(crt_clearsw());
}

void __cdecl _fpreset(void)
{
    crt_finit();
    crt_setcw(0x27F);                   /* (53-bit precision, all masked: Win32's default) */
}

/* the _matherr hook: the program's own, if it has one, is not reached
   from a DLL; CRTDLL's says "not handled" */
int __cdecl _matherr(void *e)
{
    (void)e;
    return 0;
}

typedef int (__cdecl *MATHERR)(void *);
void __cdecl __setusermatherr(MATHERR f)
{
    (void)f;
}

/* ---- Bessel functions (the usual polynomial approximations) ---- */

static double j0p(double x, int which, double *pz, double *qz)
{
    double y = 64 / (x * x);
    (void)which;
    *pz = 1 + y * (-0.1098628627e-2 + y * (0.2734510407e-4 + y * (-0.2073370639e-5 + y * 0.2093887211e-6)));
    *qz = -0.1562499995e-1 + y * (0.1430488765e-3 + y * (-0.6911147651e-5 + y * (0.7621095161e-6 - y * 0.934935152e-7)));
    return y;
}

double __cdecl _j0(double x)
{
    double ax = crt_fabs(x);
    if (ax < 8.0) {
        double y = x * x;
        double a = 57568490574.0 + y * (-13362590354.0 + y * (651619640.7 + y * (-11214424.18 + y * (77392.33017 + y * (-184.9052456)))));
        double b = 57568490411.0 + y * (1029532985.0 + y * (9494680.718 + y * (59272.64853 + y * (267.8532712 + y))));
        return a / b;
    } else {
        double p, q, z = 8.0 / ax, xx = ax - 0.785398164;
        j0p(ax, 0, &p, &q);
        return crt_fsqrt(0.636619772 / ax) * (crt_fcos(xx) * p - z * crt_fsin(xx) * q);
    }
}

double __cdecl _j1(double x)
{
    double ax = crt_fabs(x);
    if (ax < 8.0) {
        double y = x * x;
        double a = x * (72362614232.0 + y * (-7895059235.0 + y * (242396853.1 + y * (-2972611.439 + y * (15704.48260 + y * (-30.16036606))))));
        double b = 144725228442.0 + y * (2300535178.0 + y * (18583304.74 + y * (99447.43394 + y * (376.9991397 + y))));
        return a / b;
    } else {
        double z = 8.0 / ax, y = z * z, xx = ax - 2.356194491;
        double p = 1.0 + y * (0.183105e-2 + y * (-0.3516396496e-4 + y * (0.2457520174e-5 + y * (-0.240337019e-6))));
        double q = 0.04687499995 + y * (-0.2002690873e-3 + y * (0.8449199096e-5 + y * (-0.88228987e-6 + y * 0.105787412e-6)));
        double r = crt_fsqrt(0.636619772 / ax) * (crt_fcos(xx) * p - z * crt_fsin(xx) * q);
        return x < 0 ? -r : r;
    }
}

double __cdecl _jn(int n, double x)
{
    double a, b, c;
    int k;
    if (n < 0) {
        n = -n;
        x = -x;
    }
    if (n == 0)
        return _j0(x);
    if (n == 1)
        return _j1(x);
    if (x == 0)
        return 0.0;
    /* upward recurrence (adequate where x > n; else as good as it gets here) */
    a = _j0(x);
    b = _j1(x);
    for (k = 1; k < n; k++) {
        c = 2 * k / x * b - a;
        a = b;
        b = c;
    }
    return b;
}

double __cdecl _y0(double x)
{
    if (x <= 0)
        return domain();
    if (x < 8.0) {
        double y = x * x;
        double a = -2957821389.0 + y * (7062834065.0 + y * (-512359803.6 + y * (10879881.29 + y * (-86327.92757 + y * 228.4622733))));
        double b = 40076544269.0 + y * (745249964.8 + y * (7189466.438 + y * (47447.26470 + y * (226.1030244 + y))));
        return a / b + 0.636619772 * _j0(x) * crt_fln(x);
    } else {
        double p, q, z = 8.0 / x, xx = x - 0.785398164;
        j0p(x, 0, &p, &q);
        return crt_fsqrt(0.636619772 / x) * (crt_fsin(xx) * p + z * crt_fcos(xx) * q);
    }
}

double __cdecl _y1(double x)
{
    if (x <= 0)
        return domain();
    if (x < 8.0) {
        double y = x * x;
        double a = x * (-0.4900604943e13 + y * (0.1275274390e13 + y * (-0.5153438139e11 + y * (0.7349264551e9 + y * (-0.4237922726e7 + y * 0.8511937935e4)))));
        double b = 0.2499580570e14 + y * (0.4244419664e12 + y * (0.3733650367e10 + y * (0.2245904002e8 + y * (0.1020426050e6 + y * (0.3549632885e3 + y)))));
        return a / b + 0.636619772 * (_j1(x) * crt_fln(x) - 1 / x);
    } else {
        double z = 8.0 / x, y = z * z, xx = x - 2.356194491;
        double p = 1.0 + y * (0.183105e-2 + y * (-0.3516396496e-4 + y * (0.2457520174e-5 + y * (-0.240337019e-6))));
        double q = 0.04687499995 + y * (-0.2002690873e-3 + y * (0.8449199096e-5 + y * (-0.88228987e-6 + y * 0.105787412e-6)));
        return crt_fsqrt(0.636619772 / x) * (crt_fsin(xx) * p + z * crt_fcos(xx) * q);
    }
}

double __cdecl _yn(int n, double x)
{
    double a, b, c;
    int k;
    if (x <= 0)
        return domain();
    if (n < 0)
        n = -n;
    if (n == 0)
        return _y0(x);
    a = _y0(x);
    b = _y1(x);
    for (k = 1; k < n; k++) {
        c = 2 * k / x * b - a;
        a = b;
        b = c;
    }
    return b;
}
