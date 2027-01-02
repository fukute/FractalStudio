// 数式フラクタル：パーサ・多倍長固定小数点・倍精度／4倍精度／摂動法の評価器
#include "fcore.h"
#include "fc_util.h"
#include <stdio.h>
#include <ctype.h>
#include "fc_cplx.h"

// ======================================================================
// 多倍長固定小数点（BigFixed）
//   値 = ±Σ d[i]·2^(32(i-n))   i = 0..n+1   （整数部 64bit, 小数部 n limb）
// ======================================================================
#define BF_MAX 72

typedef struct { int neg; int n; uint32_t d[BF_MAX + 2]; } bf;
typedef struct { bf re, im; } bc;

static void bf_zero(bf *r, int n) { r->neg = 0; r->n = n; memset(r->d, 0, sizeof(uint32_t) * (size_t)(n + 2)); }
static int bf_iszero(const bf *a) { for (int i = 0; i <= a->n + 1; i++) if (a->d[i]) return 0; return 1; }

/// M を off ビット（0〜31）だけ左へずらしたものを、limb 番目の桁から書き込む。
/// 128 ビット整数を使えば 1 行で済むが、Visual C++ には無いので 64 ビット 2 つで行う
static void bf_put_shifted(bf *r, uint64_t M, long limb, int off, int n) {
    const uint64_t lo = M << off, hi = off ? M >> (64 - off) : 0;
    const uint32_t w[3] = { (uint32_t)lo, (uint32_t)(lo >> 32), (uint32_t)hi };
    for (int k = 0; k < 3; k++)
        if (limb + k <= n + 1) r->d[limb + k] |= w[k];
}

static void bf_from_double(bf *r, double x, int n) {
    bf_zero(r, n);
    if (x == 0 || !isfinite(x)) return;
    r->neg = x < 0;
    x = fabs(x);
    int e;
    double f = frexp(x, &e);
    uint64_t M = (uint64_t)ldexp(f, 53);
    int sh = e - 53 + 32 * n;
    if (sh < 0) {
        if (-sh >= 64) { r->neg = 0; return; }
        M >>= -sh;
        sh = 0;
    }
    int limb = sh / 32, off = sh % 32;
    bf_put_shifted(r, M, limb, off, n);
    if (bf_iszero(r)) r->neg = 0;
}

static double bf_to_double(const bf *a) {
    double r = 0;
    int cnt = 0;
    for (int i = a->n + 1; i >= 0 && cnt < 4; i--) {
        if (a->d[i] || cnt) {
            r += ldexp((double)a->d[i], 32 * (i - a->n));
            cnt++;
        }
    }
    return a->neg ? -r : r;
}

static int cmpmag(const bf *a, const bf *b) {
    for (int i = a->n + 1; i >= 0; i--)
        if (a->d[i] != b->d[i]) return a->d[i] > b->d[i] ? 1 : -1;
    return 0;
}
static void addmag(bf *r, const bf *a, const bf *b) {
    uint64_t c = 0;
    for (int i = 0; i <= a->n + 1; i++) {
        c += (uint64_t)a->d[i] + b->d[i];
        r->d[i] = (uint32_t)c;
        c >>= 32;
    }
}
static void submag(bf *r, const bf *a, const bf *b) {
    int64_t br = 0;
    for (int i = 0; i <= a->n + 1; i++) {
        int64_t t = (int64_t)a->d[i] - (int64_t)b->d[i] - br;
        br = t < 0;
        r->d[i] = (uint32_t)(t + (br ? ((int64_t)1 << 32) : 0));
    }
}
static void bf_add(bf *r, const bf *a, const bf *b) {
    int n = a->n;
    if (a->neg == b->neg) {
        int s = a->neg;
        addmag(r, a, b);
        r->neg = s;
    } else if (cmpmag(a, b) >= 0) {
        int s = a->neg;
        submag(r, a, b);
        r->neg = s;
    } else {
        int s = b->neg;
        submag(r, b, a);
        r->neg = s;
    }
    r->n = n;
    if (bf_iszero(r)) r->neg = 0;
}
static void bf_neg(bf *r, const bf *a) { if (r != a) *r = *a; if (!bf_iszero(r)) r->neg = !r->neg; }
static void bf_sub(bf *r, const bf *a, const bf *b) { bf t = *b; bf_neg(&t, &t); bf_add(r, a, &t); }

static void bf_mul(bf *r, const bf *a, const bf *b) {
    int n = a->n, L = n + 2;
    uint64_t t[2 * (BF_MAX + 2) + 4];
    memset(t, 0, sizeof(uint64_t) * (size_t)(2 * L + 2));
    for (int i = 0; i < L; i++) {
        uint64_t ai = a->d[i];
        if (!ai) continue;
        uint64_t c = 0;
        for (int j = 0; j < L; j++) {
            uint64_t cur = t[i + j] + ai * b->d[j] + c;
            t[i + j] = (uint32_t)cur;
            c = cur >> 32;
        }
        int k = i + L;
        while (c && k < 2 * L + 2) {
            uint64_t cur = t[k] + c;
            t[k] = (uint32_t)cur;
            c = cur >> 32;
            k++;
        }
    }
    int neg = a->neg ^ b->neg;
    for (int k = 0; k < L; k++) r->d[k] = (uint32_t)t[k + n];
    r->neg = neg;
    r->n = n;
    if (bf_iszero(r)) r->neg = 0;
}

static void bf_mul_small(bf *r, const bf *a, uint32_t m) {
    uint64_t c = 0;
    for (int i = 0; i <= a->n + 1; i++) {
        c += (uint64_t)a->d[i] * m;
        r->d[i] = (uint32_t)c;
        c >>= 32;
    }
    r->neg = a->neg;
    r->n = a->n;
}
static void bf_div_small(bf *r, const bf *a, uint32_t m) {
    uint64_t rem = 0;
    for (int i = a->n + 1; i >= 0; i--) {
        uint64_t cur = (rem << 32) | a->d[i];
        r->d[i] = (uint32_t)(cur / m);
        rem = cur % m;
    }
    r->neg = a->neg;
    r->n = a->n;
    if (bf_iszero(r)) r->neg = 0;
}

static void bf_recip(bf *r, const bf *a) {
    int n = a->n;
    double ad = bf_to_double(a);
    if (ad == 0) { bf_zero(r, n); return; }
    bf y, t, two;
    bf_from_double(&y, 1.0 / ad, n);
    bf_from_double(&two, 2.0, n);
    int it = 2;
    for (int bits = 50; bits < 32 * n + 32; bits *= 2) it++;
    for (int k = 0; k < it; k++) {
        bf_mul(&t, a, &y);
        bf_sub(&t, &two, &t);
        bf_mul(&y, &y, &t);
    }
    *r = y;
}

static int bf_from_string(bf *r, const char *s, int n) {
    bf_zero(r, n);
    while (*s && isspace((unsigned char)*s)) s++;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    static const int MAXD = 4000;
    char digits[4000];
    int nd = 0, point = -1, any = 0;
    for (; *s; s++) {
        if (isdigit((unsigned char)*s)) { if (nd < MAXD) digits[nd++] = *s; else if (point < 0) { /* 整数部が長すぎ */ } any = 1; }
        else if (*s == '.' && point < 0) point = nd;
        else break;
    }
    if (!any) return 0;
    if (point < 0) point = nd;
    if (*s == 'e' || *s == 'E') point += (int)strtol(s + 1, NULL, 10);
    for (int k = 0; k < point && k < 40; k++) {
        int dg = k < nd ? digits[k] - '0' : 0;
        bf_mul_small(r, r, 10);
        uint64_t c = (uint64_t)r->d[n] + (uint64_t)dg;
        r->d[n] = (uint32_t)c;
        r->d[n + 1] += (uint32_t)(c >> 32);
    }
    bf fr;
    bf_zero(&fr, n);
    int start = point > 0 ? point : 0;
    for (int k = nd - 1; k >= start; k--) {
        fr.d[n] += (uint32_t)(digits[k] - '0');
        bf_div_small(&fr, &fr, 10);
    }
    for (int k = 0; k < -point; k++) bf_div_small(&fr, &fr, 10);
    addmag(r, r, &fr);
    r->neg = neg;
    if (bf_iszero(r)) r->neg = 0;
    return 1;
}

static void bf_to_string(const bf *a, char *out, int len, int digits) {
    int n = a->n;
    uint64_t ip = ((uint64_t)a->d[n + 1] << 32) | a->d[n];
    bf fr = *a;
    fr.d[n] = fr.d[n + 1] = 0;
    fr.neg = 0;
    int p = snprintf(out, (size_t)len, "%s%llu.", a->neg ? "-" : "", (unsigned long long)ip);
    if (p < 0 || p >= len) { if (len > 0) out[0] = 0; return; }
    int maxd = (int)(32.0 * n * 0.30103) + 2;
    if (digits > maxd) digits = maxd;
    for (int k = 0; k < digits && p < len - 1; k++) {
        bf_mul_small(&fr, &fr, 10);
        out[p++] = (char)('0' + fr.d[n]);
        fr.d[n] = 0;
    }
    out[p] = 0;
    while (p > 2 && out[p - 1] == '0' && out[p - 2] != '.') out[--p] = 0;
}

static int limbs_for_digits(int digits) {
    int n = (int)(digits * 3.3219 / 32.0) + 2;
    if (n < 3) n = 3;
    if (n > BF_MAX) n = BF_MAX;
    return n;
}

int fc_bf_offset(const char *x, double delta, int digits, char *out, int outlen) {
    int n = limbs_for_digits(digits);
    bf a, d;
    if (!bf_from_string(&a, x, n)) bf_zero(&a, n);
    bf_from_double(&d, delta, n);
    bf_add(&a, &a, &d);
    bf_to_string(&a, out, outlen, digits);
    return 1;
}

int fc_bf_lerp(const char *as, const char *bs, double w, int digits, char *out, int outlen) {
    int n = limbs_for_digits(digits);
    bf a, b, t, wb;
    if (!bf_from_string(&a, as, n)) bf_zero(&a, n);
    if (!bf_from_string(&b, bs, n)) bf_zero(&b, n);
    bf_sub(&t, &b, &a);
    bf_from_double(&wb, w, n);
    bf_mul(&t, &t, &wb);
    bf_add(&a, &a, &t);
    bf_to_string(&a, out, outlen, digits);
    return 1;
}

double fc_bf_diff(const char *as, const char *bs) {
    int n = limbs_for_digits(120);
    bf a, b;
    if (!bf_from_string(&a, as, n)) bf_zero(&a, n);
    if (!bf_from_string(&b, bs, n)) bf_zero(&b, n);
    bf_sub(&a, &a, &b);
    return bf_to_double(&a);
}

// --- 多倍長複素数 ---
static void bc_add(bc *r, const bc *a, const bc *b) { bf_add(&r->re, &a->re, &b->re); bf_add(&r->im, &a->im, &b->im); }
static void bc_sub(bc *r, const bc *a, const bc *b) { bf_sub(&r->re, &a->re, &b->re); bf_sub(&r->im, &a->im, &b->im); }
static void bc_mul(bc *r, const bc *a, const bc *b) {
    bf t1, t2, t3, t4;
    bf_mul(&t1, &a->re, &b->re);
    bf_mul(&t2, &a->im, &b->im);
    bf_mul(&t3, &a->re, &b->im);
    bf_mul(&t4, &a->im, &b->re);
    bf_sub(&r->re, &t1, &t2);
    bf_add(&r->im, &t3, &t4);
}
static void bc_sqr(bc *r, const bc *a) {
    bf s, d, p;
    bf_add(&s, &a->re, &a->im);
    bf_sub(&d, &a->re, &a->im);
    bf_mul(&p, &a->re, &a->im);
    bf_mul(&r->re, &s, &d);
    bf_add(&r->im, &p, &p);
}
static void bc_div(bc *r, const bc *a, const bc *b) {
    bf m, t, inv;
    bf_mul(&m, &b->re, &b->re);
    bf_mul(&t, &b->im, &b->im);
    bf_add(&m, &m, &t);
    bf_recip(&inv, &m);
    bc cb = *b;
    bf_neg(&cb.im, &cb.im);
    bc num;
    bc_mul(&num, a, &cb);
    bf_mul(&r->re, &num.re, &inv);
    bf_mul(&r->im, &num.im, &inv);
}
static void bc_from(bc *r, double re, double im, int n) { bf_from_double(&r->re, re, n); bf_from_double(&r->im, im, n); }
static dcplx bc_to(const bc *a) { return bf_to_double(&a->re) + I * bf_to_double(&a->im); }

// ======================================================================
// 4倍精度（double-double）
// ======================================================================
typedef struct { double hi, lo; } dd;
typedef struct { dd re, im; } cdd;

static inline dd dd_d(double x) { dd r = {x, 0}; return r; }
static inline dd two_sum(double a, double b) { double s = a + b, bb = s - a; dd r = {s, (a - (s - bb)) + (b - bb)}; return r; }
static inline dd qts(double a, double b) { double s = a + b; dd r = {s, b - (s - a)}; return r; }
static inline dd dd_add(dd a, dd b) {
    dd s = two_sum(a.hi, b.hi), t = two_sum(a.lo, b.lo);
    s.lo += t.hi; s = qts(s.hi, s.lo); s.lo += t.lo;
    return qts(s.hi, s.lo);
}
static inline dd dd_neg(dd a) { dd r = {-a.hi, -a.lo}; return r; }
static inline dd dd_sub(dd a, dd b) { return dd_add(a, dd_neg(b)); }
static inline dd dd_mul(dd a, dd b) {
    double p = a.hi * b.hi;
    double e = fma(a.hi, b.hi, -p);
    e += a.hi * b.lo + a.lo * b.hi;
    return qts(p, e);
}
static inline dd dd_muld(dd a, double b) {
    double p = a.hi * b;
    double e = fma(a.hi, b, -p) + a.lo * b;
    return qts(p, e);
}
static inline dd dd_div(dd a, dd b) {
    double q1 = a.hi / b.hi;
    dd r = dd_sub(a, dd_muld(b, q1));
    double q2 = r.hi / b.hi;
    r = dd_sub(r, dd_muld(b, q2));
    double q3 = r.hi / b.hi;
    return dd_add(qts(q1, q2), dd_d(q3));
}
static inline dd dd_ldexp(dd a, int e) { dd r = {ldexp(a.hi, e), ldexp(a.lo, e)}; return r; }
static dd dd_sqrt(dd a) {
    if (a.hi <= 0) return dd_d(0);
    double x = sqrt(a.hi);
    dd y = dd_d(x);
    return dd_add(y, dd_muld(dd_sub(a, dd_mul(y, y)), 0.5 / x));
}
static const dd DD_LN2 = {6.931471805599452862e-01, 2.319046813846299558e-17};
static const dd DD_2PI = {6.283185307179586232e+00, 2.449293598294706414e-16};
static const dd DD_PI2 = {1.570796326794896558e+00, 6.123233995736766036e-17};

static dd dd_exp(dd a) {
    if (a.hi > 709) return dd_d(INFINITY);
    if (a.hi < -745) return dd_d(0);
    double k = floor(a.hi / DD_LN2.hi + 0.5);
    dd r = dd_sub(a, dd_muld(DD_LN2, k));
    r = dd_ldexp(r, -10);
    dd s = dd_d(1), term = dd_d(1);
    for (int i = 1; i < 14; i++) {
        term = dd_muld(dd_mul(term, r), 1.0 / i);
        s = dd_add(s, term);
    }
    for (int i = 0; i < 10; i++) s = dd_mul(s, s);
    return dd_ldexp(s, (int)k);
}
static void dd_sincos(dd a, dd *s, dd *c) {
    double k = floor(a.hi / DD_2PI.hi + 0.5);
    dd r = dd_sub(a, dd_muld(DD_2PI, k));
    double j = floor(r.hi / DD_PI2.hi + 0.5);
    dd t = dd_sub(r, dd_muld(DD_PI2, j));
    dd t2 = dd_mul(t, t);
    dd sn = t, cs = dd_d(1), term = t, termc = dd_d(1);
    for (int i = 1; i < 16; i++) {
        term = dd_muld(dd_mul(term, t2), -1.0 / ((2.0 * i) * (2.0 * i + 1)));
        sn = dd_add(sn, term);
        termc = dd_muld(dd_mul(termc, t2), -1.0 / ((2.0 * i - 1) * (2.0 * i)));
        cs = dd_add(cs, termc);
    }
    int q = ((int)j % 4 + 4) % 4;
    switch (q) {
        case 0: *s = sn; *c = cs; break;
        case 1: *s = cs; *c = dd_neg(sn); break;
        case 2: *s = dd_neg(sn); *c = dd_neg(cs); break;
        default: *s = dd_neg(cs); *c = sn; break;
    }
}
static dd dd_log(dd a) {
    if (a.hi <= 0) return dd_d(-INFINITY);
    dd y = dd_d(log(a.hi));
    for (int i = 0; i < 2; i++) y = dd_add(y, dd_sub(dd_mul(a, dd_exp(dd_neg(y))), dd_d(1)));
    return y;
}
static dd dd_atan2(dd y, dd x) {
    double th = atan2(y.hi, x.hi);
    if (x.hi == 0 && y.hi == 0) return dd_d(0);
    dd t = dd_d(th), s, c;
    dd_sincos(t, &s, &c);
    dd num = dd_sub(dd_mul(y, c), dd_mul(x, s));
    dd den = dd_add(dd_mul(x, c), dd_mul(y, s));
    return dd_add(t, dd_div(num, den));
}

static inline cdd cdd_make(dd r, dd i) { cdd z = {r, i}; return z; }
static inline cdd cdd_add(cdd a, cdd b) { return cdd_make(dd_add(a.re, b.re), dd_add(a.im, b.im)); }
static inline cdd cdd_sub(cdd a, cdd b) { return cdd_make(dd_sub(a.re, b.re), dd_sub(a.im, b.im)); }
static inline cdd cdd_mul(cdd a, cdd b) {
    return cdd_make(dd_sub(dd_mul(a.re, b.re), dd_mul(a.im, b.im)), dd_add(dd_mul(a.re, b.im), dd_mul(a.im, b.re)));
}
static inline cdd cdd_sqr(cdd a) {
    dd p = dd_mul(a.re, a.im);
    return cdd_make(dd_mul(dd_add(a.re, a.im), dd_sub(a.re, a.im)), dd_add(p, p));
}
static cdd cdd_div(cdd a, cdd b) {
    dd m = dd_add(dd_mul(b.re, b.re), dd_mul(b.im, b.im));
    cdd num = cdd_mul(a, cdd_make(b.re, dd_neg(b.im)));
    return cdd_make(dd_div(num.re, m), dd_div(num.im, m));
}
static inline dd cdd_abs2(cdd a) { return dd_add(dd_mul(a.re, a.re), dd_mul(a.im, a.im)); }
static cdd cdd_exp(cdd a) {
    dd e = dd_exp(a.re), s, c;
    dd_sincos(a.im, &s, &c);
    return cdd_make(dd_mul(e, c), dd_mul(e, s));
}
static cdd cdd_log(cdd a) {
    dd r = dd_sqrt(cdd_abs2(a));
    return cdd_make(dd_log(r), dd_atan2(a.im, a.re));
}
static cdd cdd_sqrt(cdd a) {
    dd r = dd_sqrt(cdd_abs2(a));
    if (r.hi == 0) return a;
    if (a.re.hi >= 0) {
        dd x = dd_sqrt(dd_muld(dd_add(r, a.re), 0.5));
        return cdd_make(x, dd_div(a.im, dd_muld(x, 2)));
    } else {
        dd y = dd_sqrt(dd_muld(dd_sub(r, a.re), 0.5));
        if (a.im.hi < 0) y = dd_neg(y);
        return cdd_make(dd_div(a.im, dd_muld(y, 2)), y);
    }
}
static void dd_sinhcosh(dd x, dd *sh, dd *ch) {
    dd e = dd_exp(x), ei = dd_div(dd_d(1), e);
    *sh = dd_muld(dd_sub(e, ei), 0.5);
    *ch = dd_muld(dd_add(e, ei), 0.5);
}
static cdd cdd_sin(cdd a) {
    dd s, c, sh, ch;
    dd_sincos(a.re, &s, &c);
    dd_sinhcosh(a.im, &sh, &ch);
    return cdd_make(dd_mul(s, ch), dd_mul(c, sh));
}
static cdd cdd_cos(cdd a) {
    dd s, c, sh, ch;
    dd_sincos(a.re, &s, &c);
    dd_sinhcosh(a.im, &sh, &ch);
    return cdd_make(dd_mul(c, ch), dd_neg(dd_mul(s, sh)));
}
static cdd cdd_sinh(cdd a) {
    dd s, c, sh, ch;
    dd_sincos(a.im, &s, &c);
    dd_sinhcosh(a.re, &sh, &ch);
    return cdd_make(dd_mul(sh, c), dd_mul(ch, s));
}
static cdd cdd_cosh(cdd a) {
    dd s, c, sh, ch;
    dd_sincos(a.im, &s, &c);
    dd_sinhcosh(a.re, &sh, &ch);
    return cdd_make(dd_mul(ch, c), dd_mul(sh, s));
}

// ======================================================================
// 数式のパースとバイトコード
// ======================================================================
enum {
    OP_CONST, OP_Z, OP_C, OP_ZP, OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_NEG, OP_SQR, OP_POWI, OP_POW,
    OP_CONJ, OP_RE, OP_IM, OP_FOLD, OP_ABS, OP_ARG, OP_SIN, OP_COS, OP_TAN, OP_SINH, OP_COSH, OP_TANH,
    OP_EXP, OP_LOG, OP_SQRT
};

typedef struct { int op, a, b, n; double cr, ci; } ins;
#define MAXINS 160
typedef struct { ins code[MAXINS]; int len; int maxpow; int perturbable; } prog;

struct fc_formula {
    prog main, z0;
    int fast;          // 0: 汎用, 2..: z^n + c
    int usesZP;
};

typedef struct {
    const char *s;
    int pos;
    prog *pr;
    char err[160];
    int allowZ;
} parser;

static dcplx eval_op(int op, dcplx A, dcplx B, int n) {
    switch (op) {
        case OP_ADD: return A + B;
        case OP_SUB: return A - B;
        case OP_MUL: return A * B;
        case OP_DIV: return A / B;
        case OP_NEG: return -A;
        case OP_SQR: return A * A;
        case OP_POWI: { dcplx r = 1, b = A; int e = n; while (e) { if (e & 1) r *= b; b *= b; e >>= 1; } return r; }
        case OP_POW: return (A == 0) ? 0 : cexp(B * clog(A));
        case OP_CONJ: return conj(A);
        case OP_RE: return creal(A);
        case OP_IM: return cimag(A);
        case OP_FOLD: return fabs(creal(A)) + I * fabs(cimag(A));
        case OP_ABS: return cabs(A);
        case OP_ARG: return carg(A);
        case OP_SIN: return csin(A);
        case OP_COS: return ccos(A);
        case OP_TAN: return ctan(A);
        case OP_SINH: return csinh(A);
        case OP_COSH: return ccosh(A);
        case OP_TANH: return ctanh(A);
        case OP_EXP: return cexp(A);
        case OP_LOG: return clog(A);
        case OP_SQRT: return csqrt(A);
    }
    return 0;
}

static int emit(parser *p, int op, int a, int b, int n, dcplx k) {
    prog *pr = p->pr;
    // 定数畳み込み
    int unary = (op >= OP_NEG && op != OP_POW);
    if (op >= OP_ADD) {
        int ca = a >= 0 && pr->code[a].op == OP_CONST;
        int cb = unary || (b >= 0 && pr->code[b].op == OP_CONST);
        if (ca && cb) {
            dcplx A = pr->code[a].cr + I * pr->code[a].ci;
            dcplx B = unary ? 0 : pr->code[b].cr + I * pr->code[b].ci;
            k = eval_op(op, A, B, n);
            op = OP_CONST; a = b = -1;
        }
    }
    // 変数は1つにまとめる
    if (op == OP_Z || op == OP_C || op == OP_ZP) {
        for (int i = 0; i < pr->len; i++) if (pr->code[i].op == op) return i;
    }
    if (pr->len >= MAXINS) { snprintf(p->err, sizeof p->err, "式が長すぎます"); return -1; }
    ins *in = &pr->code[pr->len];
    in->op = op; in->a = a; in->b = b; in->n = n; in->cr = creal(k); in->ci = cimag(k);
    if (op == OP_POWI && n > pr->maxpow) pr->maxpow = n;
    if (op == OP_SQR && pr->maxpow < 2) pr->maxpow = 2;
    return pr->len++;
}

static void skip(parser *p) { while (p->s[p->pos] && isspace((unsigned char)p->s[p->pos])) p->pos++; }
static int peek(parser *p) { skip(p); return p->s[p->pos]; }

static int parse_expr(parser *p);
static int parse_unary(parser *p);

static int starts_primary(int ch) { return isalnum(ch) || ch == '(' || ch == '.' || ch == '_'; }

static int parse_primary(parser *p) {
    int ch = peek(p);
    if (isdigit(ch) || ch == '.') {
        char *end;
        double v = strtod(p->s + p->pos, &end);
        if (end == p->s + p->pos) { snprintf(p->err, sizeof p->err, "数値が読めません"); return -1; }
        p->pos = (int)(end - p->s);
        return emit(p, OP_CONST, -1, -1, 0, v);
    }
    if (ch == '(') {
        p->pos++;
        int r = parse_expr(p);
        if (r < 0) return -1;
        if (peek(p) != ')') { snprintf(p->err, sizeof p->err, "')' がありません（位置 %d）", p->pos + 1); return -1; }
        p->pos++;
        return r;
    }
    if (isalpha(ch) || ch == '_') {
        char id[32];
        int k = 0;
        while ((isalnum((unsigned char)p->s[p->pos]) || p->s[p->pos] == '_') && k < 31) id[k++] = p->s[p->pos++];
        id[k] = 0;
        for (int i = 0; id[i]; i++) id[i] = (char)tolower((unsigned char)id[i]);
        static const struct { const char *name; int op; } fns[] = {
            {"sin", OP_SIN}, {"cos", OP_COS}, {"tan", OP_TAN}, {"sinh", OP_SINH}, {"cosh", OP_COSH},
            {"tanh", OP_TANH}, {"exp", OP_EXP}, {"log", OP_LOG}, {"ln", OP_LOG}, {"sqrt", OP_SQRT},
            {"abs", OP_ABS}, {"arg", OP_ARG}, {"conj", OP_CONJ}, {"re", OP_RE}, {"real", OP_RE},
            {"im", OP_IM}, {"imag", OP_IM}, {"fold", OP_FOLD}, {"absc", OP_FOLD}};
        for (size_t f = 0; f < sizeof fns / sizeof fns[0]; f++) {
            if (strcmp(id, fns[f].name) == 0) {
                if (peek(p) != '(') { snprintf(p->err, sizeof p->err, "%s の後に '(' が必要です", id); return -1; }
                p->pos++;
                int a = parse_expr(p);
                if (a < 0) return -1;
                if (peek(p) != ')') { snprintf(p->err, sizeof p->err, "')' がありません"); return -1; }
                p->pos++;
                return emit(p, fns[f].op, a, -1, 0, 0);
            }
        }
        if (strcmp(id, "z") == 0) {
            if (!p->allowZ) { snprintf(p->err, sizeof p->err, "初期値の式では z は使えません"); return -1; }
            return emit(p, OP_Z, -1, -1, 0, 0);
        }
        if (strcmp(id, "c") == 0) return emit(p, OP_C, -1, -1, 0, 0);
        if (strcmp(id, "zp") == 0 || strcmp(id, "z_prev") == 0 || strcmp(id, "p") == 0) {
            if (!p->allowZ) { snprintf(p->err, sizeof p->err, "初期値の式では zp は使えません"); return -1; }
            return emit(p, OP_ZP, -1, -1, 0, 0);
        }
        if (strcmp(id, "i") == 0) return emit(p, OP_CONST, -1, -1, 0, I);
        if (strcmp(id, "pi") == 0) return emit(p, OP_CONST, -1, -1, 0, M_PI);
        if (strcmp(id, "e") == 0) return emit(p, OP_CONST, -1, -1, 0, M_E);
        snprintf(p->err, sizeof p->err, "不明な名前「%s」", id);
        return -1;
    }
    if (ch == 0) snprintf(p->err, sizeof p->err, "式が途中で終わっています");
    else snprintf(p->err, sizeof p->err, "予期しない文字「%c」（位置 %d）", ch, p->pos + 1);
    return -1;
}

static int parse_power(parser *p) {
    int base = parse_primary(p);
    if (base < 0) return -1;
    if (peek(p) == '^') {
        p->pos++;
        int ex = parse_unary(p);
        if (ex < 0) return -1;
        ins *e = &p->pr->code[ex];
        if (e->op == OP_CONST && e->ci == 0 && e->cr == floor(e->cr) && fabs(e->cr) <= 64) {
            int k = (int)e->cr;
            p->pr->len--;   // 指数の定数命令を除去（直前に追加されたもの）
            if (ex != p->pr->len) p->pr->len++;   // 共有されていた場合は戻す
            if (k == 0) return emit(p, OP_CONST, -1, -1, 0, 1);
            if (k == 1) return base;
            int ak = abs(k);
            int r = ak == 2 ? emit(p, OP_SQR, base, -1, 0, 0) : emit(p, OP_POWI, base, -1, ak, 0);
            if (r < 0) return -1;
            if (k < 0) {
                int one = emit(p, OP_CONST, -1, -1, 0, 1);
                return emit(p, OP_DIV, one, r, 0, 0);
            }
            return r;
        }
        return emit(p, OP_POW, base, ex, 0, 0);
    }
    return base;
}

static int parse_unary(parser *p) {
    int ch = peek(p);
    if (ch == '-') {
        p->pos++;
        int a = parse_unary(p);
        if (a < 0) return -1;
        return emit(p, OP_NEG, a, -1, 0, 0);
    }
    if (ch == '+') { p->pos++; return parse_unary(p); }
    return parse_power(p);
}

static int parse_term(parser *p) {
    int l = parse_unary(p);
    if (l < 0) return -1;
    for (;;) {
        int ch = peek(p);
        if (ch == '*' || ch == '/') {
            p->pos++;
            int r = parse_unary(p);
            if (r < 0) return -1;
            l = emit(p, ch == '*' ? OP_MUL : OP_DIV, l, r, 0, 0);
            if (l < 0) return -1;
        } else if (ch && starts_primary(ch)) {
            int r = parse_unary(p);   // 暗黙の掛け算（例: 2z, 3i）
            if (r < 0) return -1;
            l = emit(p, OP_MUL, l, r, 0, 0);
            if (l < 0) return -1;
        } else break;
    }
    return l;
}

static int parse_expr(parser *p) {
    int l = parse_term(p);
    if (l < 0) return -1;
    for (;;) {
        int ch = peek(p);
        if (ch == '+' || ch == '-') {
            p->pos++;
            int r = parse_term(p);
            if (r < 0) return -1;
            l = emit(p, ch == '+' ? OP_ADD : OP_SUB, l, r, 0, 0);
            if (l < 0) return -1;
        } else break;
    }
    return l;
}

/// 結果を最後の命令にして、使われない命令を取り除く
static void finalize(prog *pr, int result) {
    int used[MAXINS] = {0};
    used[result] = 1;
    for (int i = result; i >= 0; i--) {
        if (!used[i]) continue;
        if (pr->code[i].a >= 0) used[pr->code[i].a] = 1;
        if (pr->code[i].b >= 0) used[pr->code[i].b] = 1;
    }
    int map[MAXINS];
    prog out = *pr;
    out.len = 0;
    for (int i = 0; i <= result; i++) {
        if (!used[i]) continue;
        ins in = pr->code[i];
        if (in.a >= 0) in.a = map[in.a];
        if (in.b >= 0) in.b = map[in.b];
        map[i] = out.len;
        out.code[out.len++] = in;
    }
    out.perturbable = 1;
    for (int i = 0; i < out.len; i++) {
        int op = out.code[i].op;
        if (!(op <= OP_POWI || op == OP_CONJ || op == OP_RE || op == OP_IM || op == OP_FOLD)) out.perturbable = 0;
    }
    *pr = out;
}

static int compile_prog(prog *pr, const char *s, int allowZ, char *err, int errlen) {
    memset(pr, 0, sizeof *pr);
    parser p = {s, 0, pr, {0}, allowZ};
    int r = parse_expr(&p);
    if (r >= 0 && peek(&p) != 0) {
        snprintf(p.err, sizeof p.err, "余分な文字「%c」（位置 %d）", p.s[p.pos], p.pos + 1);
        r = -1;
    }
    if (r < 0) {
        if (err && errlen > 0) snprintf(err, (size_t)errlen, "%s", p.err[0] ? p.err : "式が不正です");
        return 0;
    }
    finalize(pr, r);
    return 1;
}

fc_formula *fc_formula_compile(const char *expr, const char *z0expr, char *err, int errlen) {
    fc_formula *f = (fc_formula *)calloc(1, sizeof(fc_formula));
    if (!compile_prog(&f->main, expr, 1, err, errlen)) { free(f); return NULL; }
    const char *z0 = (z0expr && *z0expr) ? z0expr : "0";
    char e2[200];
    if (!compile_prog(&f->z0, z0, 0, e2, sizeof e2)) {
        if (err && errlen > 0) snprintf(err, (size_t)errlen, "初期値 z₀: %s", e2);
        free(f);
        return NULL;
    }
    for (int i = 0; i < f->main.len; i++) if (f->main.code[i].op == OP_ZP) f->usesZP = 1;
    // 高速パス z^n + c の検出
    const prog *m = &f->main;
    if (m->len >= 3) {
        const ins *r = &m->code[m->len - 1];
        if (r->op == OP_ADD) {
            const ins *A = &m->code[r->a], *B = &m->code[r->b];
            const ins *pw = NULL, *cc = NULL;
            if (B->op == OP_C) { pw = A; cc = B; } else if (A->op == OP_C) { pw = B; cc = A; }
            if (pw && cc && (pw->op == OP_SQR || pw->op == OP_POWI) && m->code[pw->a].op == OP_Z)
                f->fast = pw->op == OP_SQR ? 2 : pw->n;
        }
    }
    return f;
}

void fc_formula_free(fc_formula *f) { free(f); }
int fc_formula_perturbable(const fc_formula *f) { return f && f->main.perturbable && f->z0.perturbable; }

// ======================================================================
// 評価器
// ======================================================================
static dcplx run_double(const prog *pr, dcplx z, dcplx c, dcplx zp) {
    dcplx R[MAXINS];
    for (int i = 0; i < pr->len; i++) {
        const ins *in = &pr->code[i];
        switch (in->op) {
            case OP_CONST: R[i] = in->cr + I * in->ci; break;
            case OP_Z: R[i] = z; break;
            case OP_C: R[i] = c; break;
            case OP_ZP: R[i] = zp; break;
            default: R[i] = eval_op(in->op, R[in->a], in->b >= 0 ? R[in->b] : 0, in->n); break;
        }
    }
    return R[pr->len - 1];
}

static cdd run_dd(const prog *pr, cdd z, cdd c, cdd zp) {
    cdd R[MAXINS];
    for (int i = 0; i < pr->len; i++) {
        const ins *in = &pr->code[i];
        cdd A = in->a >= 0 ? R[in->a] : z;
        cdd B = in->b >= 0 ? R[in->b] : z;
        cdd r;
        switch (in->op) {
            case OP_CONST: r = cdd_make(dd_d(in->cr), dd_d(in->ci)); break;
            case OP_Z: r = z; break;
            case OP_C: r = c; break;
            case OP_ZP: r = zp; break;
            case OP_ADD: r = cdd_add(A, B); break;
            case OP_SUB: r = cdd_sub(A, B); break;
            case OP_MUL: r = cdd_mul(A, B); break;
            case OP_DIV: r = cdd_div(A, B); break;
            case OP_NEG: r = cdd_make(dd_neg(A.re), dd_neg(A.im)); break;
            case OP_SQR: r = cdd_sqr(A); break;
            case OP_POWI: {
                cdd acc = cdd_make(dd_d(1), dd_d(0)), b = A;
                int e = in->n;
                while (e) { if (e & 1) acc = cdd_mul(acc, b); b = cdd_sqr(b); e >>= 1; }
                r = acc;
                break;
            }
            case OP_POW:
                if (A.re.hi == 0 && A.im.hi == 0) r = A;
                else r = cdd_exp(cdd_mul(B, cdd_log(A)));
                break;
            case OP_CONJ: r = cdd_make(A.re, dd_neg(A.im)); break;
            case OP_RE: r = cdd_make(A.re, dd_d(0)); break;
            case OP_IM: r = cdd_make(A.im, dd_d(0)); break;
            case OP_FOLD:
                r = cdd_make(A.re.hi < 0 ? dd_neg(A.re) : A.re, A.im.hi < 0 ? dd_neg(A.im) : A.im);
                break;
            case OP_ABS: r = cdd_make(dd_sqrt(cdd_abs2(A)), dd_d(0)); break;
            case OP_ARG: r = cdd_make(dd_atan2(A.im, A.re), dd_d(0)); break;
            case OP_SIN: r = cdd_sin(A); break;
            case OP_COS: r = cdd_cos(A); break;
            case OP_TAN: r = cdd_div(cdd_sin(A), cdd_cos(A)); break;
            case OP_SINH: r = cdd_sinh(A); break;
            case OP_COSH: r = cdd_cosh(A); break;
            case OP_TANH: r = cdd_div(cdd_sinh(A), cdd_cosh(A)); break;
            case OP_EXP: r = cdd_exp(A); break;
            case OP_LOG: r = cdd_log(A); break;
            case OP_SQRT: r = cdd_sqrt(A); break;
            default: r = A; break;
        }
        R[i] = r;
    }
    return R[pr->len - 1];
}

/// 多倍長で1回評価。refOut に各命令の値（倍精度）を書き出す
static void run_big(const prog *pr, const bc *z, const bc *c, const bc *zp, int n, bc *out, dcplx *refOut) {
    static __thread bc R[MAXINS];
    for (int i = 0; i < pr->len; i++) {
        const ins *in = &pr->code[i];
        const bc *A = in->a >= 0 ? &R[in->a] : z;
        const bc *B = in->b >= 0 ? &R[in->b] : z;
        bc *r = &R[i];
        switch (in->op) {
            case OP_CONST: bc_from(r, in->cr, in->ci, n); break;
            case OP_Z: *r = *z; break;
            case OP_C: *r = *c; break;
            case OP_ZP: *r = *zp; break;
            case OP_ADD: bc_add(r, A, B); break;
            case OP_SUB: bc_sub(r, A, B); break;
            case OP_MUL: { bc t; bc_mul(&t, A, B); *r = t; break; }
            case OP_DIV: { bc t; bc_div(&t, A, B); *r = t; break; }
            case OP_NEG: r->re = A->re; r->im = A->im; bf_neg(&r->re, &r->re); bf_neg(&r->im, &r->im); break;
            case OP_SQR: { bc t; bc_sqr(&t, A); *r = t; break; }
            case OP_POWI: {
                bc acc, b = *A, t;
                bc_from(&acc, 1, 0, n);
                int e = in->n;
                while (e) {
                    if (e & 1) { bc_mul(&t, &acc, &b); acc = t; }
                    e >>= 1;
                    if (e) { bc_sqr(&t, &b); b = t; }
                }
                *r = acc;
                break;
            }
            case OP_CONJ: r->re = A->re; bf_neg(&r->im, &A->im); break;
            case OP_RE: r->re = A->re; bf_zero(&r->im, n); break;
            case OP_IM: r->re = A->im; bf_zero(&r->im, n); break;
            case OP_FOLD: r->re = A->re; r->re.neg = 0; r->im = A->im; r->im.neg = 0; break;
            default: *r = *A; break;
        }
        if (refOut) refOut[i] = bc_to(r);
    }
    *out = R[pr->len - 1];
}

static inline double diffabs(double c, double d) {
    // |c+d| - |c| を桁落ちなく
    if (c >= 0) return (c + d >= 0) ? d : -(2 * c + d);
    return (c + d > 0) ? (2 * c + d) : -d;
}

/// 摂動：参照値 R（各命令）と変数の微小量から、各命令の微小量を求める
static dcplx run_delta(const prog *pr, const dcplx *Rv, dcplx dz, dcplx dc,
                                dcplx dzp, dcplx *D) {
    for (int i = 0; i < pr->len; i++) {
        const ins *in = &pr->code[i];
        dcplx r;
        switch (in->op) {
            case OP_CONST: r = 0; break;
            case OP_Z: r = dz; break;
            case OP_C: r = dc; break;
            case OP_ZP: r = dzp; break;
            case OP_ADD: r = D[in->a] + D[in->b]; break;
            case OP_SUB: r = D[in->a] - D[in->b]; break;
            case OP_MUL: { dcplx A = Rv[in->a], B = Rv[in->b], a = D[in->a], b = D[in->b]; r = A * b + a * B + a * b; break; }
            case OP_DIV: {
                dcplx A = Rv[in->a], B = Rv[in->b], a = D[in->a], b = D[in->b];
                r = (a * B - A * b) / (B * (B + b));
                break;
            }
            case OP_NEG: r = -D[in->a]; break;
            case OP_SQR: { dcplx A = Rv[in->a], a = D[in->a]; r = (2 * A + a) * a; break; }
            case OP_POWI: {
                dcplx A = Rv[in->a], a = D[in->a], Pp = A + a, S = 1, Aj = 1;
                for (int j = 1; j < in->n; j++) { Aj *= A; S = Pp * S + Aj; }
                r = a * S;
                break;
            }
            case OP_CONJ: r = conj(D[in->a]); break;
            case OP_RE: r = creal(D[in->a]); break;
            case OP_IM: r = cimag(D[in->a]); break;
            case OP_FOLD: {
                dcplx A = Rv[in->a], a = D[in->a];
                r = diffabs(creal(A), creal(a)) + I * diffabs(cimag(A), cimag(a));
                break;
            }
            default: r = 0; break;
        }
        D[i] = r;
    }
    return D[pr->len - 1];
}

// ======================================================================
// ジョブ
// ======================================================================
struct fc_job {
    const fc_formula *f;
    fc_params p;
    int w, h;
    double scale;
    int method;
    int digits;
    // 倍精度・4倍精度の中心
    double cxd, cyd;
    dd cxdd, cydd;
    // 摂動法
    int M;                    // 参照軌道の長さ
    dcplx *zref;     // M+1
    dcplx *refv;     // M * main.len
    dcplx *z0ref;    // z0.len
    dcplx cref;      // 参照点の c（倍精度近似）
};

static dd bf_to_dd(const bf *a) {
    double hi = bf_to_double(a);
    bf t, h;
    bf_from_double(&h, hi, a->n);
    bf_sub(&t, a, &h);
    dd r = {hi, bf_to_double(&t)};
    return r;
}

fc_job *fc_job_create(const fc_formula *f, const fc_params *pin, const char *cx, const char *cy,
                      double scale, int width, int height, const volatile int *cancel) {
    if (!f || width <= 0 || height <= 0) return NULL;
    fc_job *j = (fc_job *)calloc(1, sizeof(fc_job));
    j->f = f;
    j->p = *pin;
    if (j->p.bailout <= 0) j->p.bailout = 1000;
    if (j->p.epsilon <= 0) j->p.epsilon = 1e-12;
    if (j->p.maxIter < 1) j->p.maxIter = 1;
    j->w = width; j->h = height; j->scale = scale;
    double pixel = scale / width;
    int digits = (int)(-log10(pixel)) + 20;
    if (digits < 20) digits = 20;
    j->digits = digits;
    int n = limbs_for_digits(digits);
    bf bx, by;
    if (!bf_from_string(&bx, cx, n)) bf_zero(&bx, n);
    if (!bf_from_string(&by, cy, n)) bf_zero(&by, n);
    j->cxd = bf_to_double(&bx);
    j->cyd = bf_to_double(&by);
    j->cxdd = bf_to_dd(&bx);
    j->cydd = bf_to_dd(&by);
    double mag = fmax(1.0, fmax(fabs(j->cxd), fabs(j->cyd)));
    int pert = fc_formula_perturbable(f);
    int method = j->p.precision;
    if (method == 0) {
        if (pixel > mag * 4e-14) method = 1;
        else if (pert && (!j->p.julia || pixel < mag * 1e-29)) method = 3;
        else method = 2;
    }
    if (method == 3 && !pert) method = 2;
    j->method = method;
    if (method != 3) return j;

    // ---- 参照軌道（多倍長） ----
    const prog *pm = &f->main;
    int maxIt = j->p.maxIter;
    j->zref = (dcplx *)malloc(sizeof(dcplx) * (size_t)(maxIt + 2));
    j->refv = (dcplx *)malloc(sizeof(dcplx) * (size_t)(maxIt + 1) * (size_t)pm->len);
    j->z0ref = (dcplx *)malloc(sizeof(dcplx) * (size_t)f->z0.len);
    bc c, z, zp, nz;
    bc center;
    center.re = bx; center.im = by;
    if (j->p.julia) {
        bc_from(&c, j->p.cRe, j->p.cIm, n);
        z = center;
        for (int i = 0; i < f->z0.len; i++) j->z0ref[i] = 0;
    } else {
        c = center;
        run_big(&f->z0, &c, &c, &c, n, &z, j->z0ref);
    }
    j->cref = bc_to(&c);
    bc_from(&zp, 0, 0, n);
    int maxpow = pm->maxpow > 1 ? pm->maxpow : 2;
    double refR = pow(10.0, 17.0 / maxpow);
    double refB2 = fmin(j->p.bailout * j->p.bailout, refR * refR);
    if (j->p.convergence) refB2 = 1e30;
    int m = 0;
    j->zref[0] = bc_to(&z);
    for (m = 0; m < maxIt; m++) {
        if ((m & 255) == 0 && cancel && *cancel) break;
        run_big(pm, &z, &c, &zp, n, &nz, j->refv + (size_t)m * pm->len);
        zp = z;
        z = nz;
        dcplx zd = bc_to(&z);
        j->zref[m + 1] = zd;
        double r2 = creal(zd) * creal(zd) + cimag(zd) * cimag(zd);
        if (!(r2 <= refB2)) { m++; break; }
        if (j->p.convergence) {
            dcplx dlt = zd - j->zref[m];
            if (creal(dlt) * creal(dlt) + cimag(dlt) * cimag(dlt) < j->p.epsilon * 1e-6) { m++; break; }
        }
    }
    j->M = m < 1 ? 1 : m;
    return j;
}

void fc_job_free(fc_job *j) {
    if (!j) return;
    free(j->zref);
    free(j->refv);
    free(j->z0ref);
    free(j);
}
int fc_job_method(const fc_job *j) { return j ? j->method : 0; }
int fc_job_digits(const fc_job *j) { return j ? (j->method == 3 ? j->digits : (j->method == 2 ? 31 : 16)) : 0; }
int fc_job_ref_length(const fc_job *j) { return j ? j->M : 0; }

static inline double cabs2(dcplx z) { return creal(z) * creal(z) + cimag(z) * cimag(z); }

// ---------- 周期判定（Brent 方式） ----------
//   集合の内部の点は、何度も写像すると必ず周期軌道に吸い込まれる。
//   そこで「少し前の z」と比べて、ほとんど同じ位置に戻ったら内部と判断して打ち切る。
//   比較する相手を 8, 16, 32 … 回ごとに取り直すので、どんな周期でも見つかる。
typedef struct { dcplx zc; int cnt, check; double eps2; } percheck;
static inline void per_init(percheck *q, dcplx z, double eps2) {
    q->zc = z; q->cnt = 0; q->check = 8; q->eps2 = eps2;
}
static inline int per_step(percheck *q, dcplx z) {
    if (cabs2(z - q->zc) < q->eps2) return 1;
    if (++q->cnt >= q->check) { q->cnt = 0; q->check <<= 1; q->zc = z; }
    return 0;
}
#define PER_EPS2 1e-26

/// 脱出時の平滑化値
static inline float smooth_escape(int it, double r2, double prevR2, double logB, int fastPow) {
    double lz = 0.5 * log(r2);
    double d;
    if (fastPow >= 2) d = fastPow;
    else {
        double lp = 0.5 * log(fmax(prevR2, 1.0000001));
        d = lp > 1e-3 ? lz / lp : 2.0;
        if (!(d > 1.05)) d = 1.05;
        if (d > 64) d = 64;
    }
    double v = it + 1 - log(fmax(lz / logB, 1e-12)) / log(d);
    if (!(v > 0)) v = 0;
    return (float)v;
}


// ---------- 軌道統計（着色用） ----------
typedef struct {
    int m, conv;
    double tx, ty, tr, k, absc;
    double best, sum, sumPrev;
    int n, steps;
    double pr, pi_, ppr, ppi;
} ostat;

static inline void os_init(ostat *s, const fc_job *j, double cr, double ci, double z0r, double z0i) {
    s->m = j->p.orbitStat;
    s->conv = j->p.convergence;
    s->tx = j->p.trapX; s->ty = j->p.trapY; s->tr = j->p.trapR;
    s->k = j->p.stripe > 0 ? j->p.stripe : 5;
    s->absc = sqrt(cr * cr + ci * ci);
    s->best = 1e300; s->sum = 0; s->sumPrev = 0; s->n = 0; s->steps = 0;
    s->pr = z0r; s->pi_ = z0i; s->ppr = z0r; s->ppi = z0i;
}

static inline void os_step(ostat *s, double zr, double zi) {
    double d, t;
    switch (s->m) {
        case 1: d = (zr - s->tx) * (zr - s->tx) + (zi - s->ty) * (zi - s->ty); if (d < s->best) s->best = d; break;
        case 2: d = fmin(fabs(zr - s->tx), fabs(zi - s->ty)); if (d < s->best) s->best = d; break;
        case 3: d = fabs(sqrt((zr - s->tx) * (zr - s->tx) + (zi - s->ty) * (zi - s->ty)) - s->tr); if (d < s->best) s->best = d; break;
        case 4: { double a = zr - nearbyint(zr), b = zi - nearbyint(zi); d = a * a + b * b; if (d < s->best) s->best = d; } break;
        case 5:
            if (s->steps >= 1) {
                t = 0.5 + 0.5 * sin(s->k * atan2(zi, zr));
                s->sumPrev = s->sum; s->sum += t; s->n++;
            }
            break;
        case 6:
            if (s->steps >= 1) {
                double zp2 = s->pr * s->pr + s->pi_ * s->pi_;      // |z_{n-1}^2|
                double lo = fabs(zp2 - s->absc), hi = zp2 + s->absc;
                double r = sqrt(zr * zr + zi * zi);
                t = hi - lo > 1e-300 ? (r - lo) / (hi - lo) : 0;
                s->sumPrev = s->sum; s->sum += t; s->n++;
            }
            break;
        case 7:
            if (s->steps >= 2) {
                double ar = zr - s->pr, ai = zi - s->pi_, br = s->pr - s->ppr, bi = s->pi_ - s->ppi;
                // arg(a / b) = arg(a * conj(b))
                t = fabs(atan2(ai * br - ar * bi, ar * br + ai * bi)) / M_PI;
                s->sumPrev = s->sum; s->sum += t; s->n++;
            }
            break;
        case 8:
            if (s->conv) {
                double dr = zr - s->pr, di = zi - s->pi_;
                s->sum += exp(-1.0 / fmax(1e-300, sqrt(dr * dr + di * di)));
            } else s->sum += exp(-sqrt(zr * zr + zi * zi));
            break;
        case 11: { double dr = zr - s->pr, di = zi - s->pi_; d = sqrt(dr * dr + di * di); if (d < 1e6) s->sum += d; } break;
        default: break;
    }
    s->ppr = s->pr; s->ppi = s->pi_;
    s->pr = zr; s->pi_ = zi;
    s->steps++;
}

static inline float os_final(const ostat *s, double zr, double zi, float v) {
    switch (s->m) {
        case 1: case 2: case 3: case 4: return (float)sqrt(s->best < 1e299 ? (s->m == 1 || s->m == 4 ? sqrt(s->best) : s->best) : 4);
        case 5: case 6: case 7: {
            if (s->n < 1) return 0;
            double avg = s->sum / s->n;
            if (v < 0 || s->n < 2) return (float)avg;
            double prev = s->sumPrev / (s->n - 1);
            double w = v - floor(v);
            return (float)(prev + (avg - prev) * w);
        }
        case 8: return (float)s->sum;
        case 9: return zi > 0 ? 1.f : 0.f;
        case 10: { double a = atan2(zi, zr) / (2 * M_PI); if (a < 0) a += 1; return (float)a; }
        case 11: return (float)s->sum;
        default: return 0;
    }
}

static void pixel_offsets(const fc_job *j, int x, int y, double *ox, double *oy) {
    *ox = ((x + 0.5) / j->w - 0.5) * j->scale;
    *oy = (0.5 - (y + 0.5) / j->h) * j->scale * j->h / j->w;
}

static inline dcplx cpow_int_fast(dcplx b, int e) {
    dcplx r = 1;
    while (e) { if (e & 1) r *= b; b *= b; e >>= 1; }
    return r;
}

// ---------------------------------------------------------------
//  1画素ずつの計算。行単位（row_*）と、画素を選んで計算する
//  fc_job_pixels（適応的なアンチエイリアス用）の両方から使う
// ---------------------------------------------------------------
typedef struct {
    double B2, logB, eps;
    dcplx jc;
    cdd jcdd, zero;
    int om, per;
    double pe2;
} pxc;

static void pxc_init(const fc_job *j, pxc *k, int wantFeat) {
    k->B2 = j->p.bailout * j->p.bailout;
    k->logB = log(j->p.bailout);
    k->eps = j->p.epsilon;
    k->jc = j->p.cRe + I * j->p.cIm;
    k->jcdd = cdd_make(dd_d(j->p.cRe), dd_d(j->p.cIm));
    k->zero = cdd_make(dd_d(0), dd_d(0));
    k->om = wantFeat ? j->p.orbitStat : 0;
    k->per = j->p.periodicity && !j->p.convergence;
    k->pe2 = j->p.periodEps2 > 0 ? j->p.periodEps2 : PER_EPS2;
}

static void px_double(const fc_job *j, const pxc *k, int x, int y, float *vo, float *ao, float *fo) {
    const fc_formula *f = j->f;
    const prog *pm = &f->main;
    int maxIt = j->p.maxIter;
    double ox, oy;
    pixel_offsets(j, x, y, &ox, &oy);
    dcplx pix = (j->cxd + ox) + I * (j->cyd + oy);
    dcplx c, z, zp = 0;
    if (j->p.julia) { c = k->jc; z = pix; }
    else { c = pix; z = run_double(&f->z0, 0, c, 0); }
    float v = -1, a = 0;
    double prev = cabs2(z);
    const int om = k->om;
    ostat st;
    if (om) os_init(&st, j, creal(c), cimag(c), creal(z), cimag(z));
    percheck pq;
    if (k->per) per_init(&pq, z, k->pe2);
    if (f->fast == 2 && !j->p.convergence && !om) {
        double zr = creal(z), zi = cimag(z), cr = creal(c), ci = cimag(c);
        for (int it = 0; it < maxIt; it++) {
            double zr2 = zr * zr, zi2 = zi * zi;
            double nzi = 2 * zr * zi + ci;
            zr = zr2 - zi2 + cr;
            zi = nzi;
            double r2 = zr * zr + zi * zi;
            if (r2 > k->B2) { v = smooth_escape(it, r2, prev, k->logB, 2); break; }
            if (k->per && per_step(&pq, zr + I * zi)) break;      // 内部（v = -1 のまま）
            prev = r2;
        }
        z = zr + I * zi;
    } else {
        for (int it = 0; it < maxIt; it++) {
            dcplx nz = (f->fast == 2) ? z * z + c : (f->fast >= 3) ? cpow_int_fast(z, f->fast) + c : run_double(pm, z, c, zp);
            zp = z;
            z = nz;
            double r2 = cabs2(z);
            if (om) os_step(&st, creal(z), cimag(z));
            if (!isfinite(r2)) { v = (float)it; break; }
            if (j->p.convergence) {
                if (cabs2(z - zp) < k->eps) {
                    v = (float)it + (float)(1.0 - fmin(1.0, log(fmax(cabs2(z - zp), 1e-300)) / log(k->eps)));
                    a = (float)(carg(z) / (2 * M_PI));
                    if (a < 0) a += 1;
                    break;
                }
            } else if (r2 > k->B2) { v = smooth_escape(it, r2, prev, k->logB, f->fast); break; }
            if (k->per && per_step(&pq, z)) break;
            prev = r2;
        }
    }
    *vo = v;
    if (ao) *ao = a;
    if (om && fo) *fo = os_final(&st, creal(z), cimag(z), v);
}

static void px_dd(const fc_job *j, const pxc *k, int x, int y, float *vo, float *ao, float *fo) {
    const fc_formula *f = j->f;
    const prog *pm = &f->main;
    int maxIt = j->p.maxIter;
    double ox, oy;
    pixel_offsets(j, x, y, &ox, &oy);
    cdd pix = cdd_make(dd_add(j->cxdd, dd_d(ox)), dd_add(j->cydd, dd_d(oy)));
    cdd c, z, zp = k->zero;
    if (j->p.julia) { c = k->jcdd; z = pix; }
    else { c = pix; z = run_dd(&f->z0, k->zero, c, k->zero); }
    float v = -1, a = 0;
    double prev = z.re.hi * z.re.hi + z.im.hi * z.im.hi;
    const int om = k->om;
    ostat st;
    if (om) os_init(&st, j, c.re.hi, c.im.hi, z.re.hi, z.im.hi);
    percheck pq;
    if (k->per) per_init(&pq, z.re.hi + I * z.im.hi, k->pe2);
    for (int it = 0; it < maxIt; it++) {
        cdd nz;
        if (f->fast == 2) nz = cdd_add(cdd_sqr(z), c);
        else nz = run_dd(pm, z, c, zp);
        zp = z;
        z = nz;
        double r2 = z.re.hi * z.re.hi + z.im.hi * z.im.hi;
        if (om) os_step(&st, z.re.hi, z.im.hi);
        if (!isfinite(r2)) { v = (float)it; break; }
        if (j->p.convergence) {
            cdd d = cdd_sub(z, zp);
            double d2 = d.re.hi * d.re.hi + d.im.hi * d.im.hi;
            if (d2 < k->eps) {
                v = (float)it;
                a = (float)(atan2(z.im.hi, z.re.hi) / (2 * M_PI));
                if (a < 0) a += 1;
                break;
            }
        } else if (r2 > k->B2) { v = smooth_escape(it, r2, prev, k->logB, f->fast); break; }
        if (k->per && per_step(&pq, z.re.hi + I * z.im.hi)) break;
        prev = r2;
    }
    *vo = v;
    if (ao) *ao = a;
    if (om && fo) *fo = os_final(&st, z.re.hi, z.im.hi, v);
}

static void px_perturb(const fc_job *j, const pxc *k, int x, int y, float *vo, float *ao, float *fo) {
    const fc_formula *f = j->f;
    const prog *pm = &f->main;
    int L = pm->len;
    int maxIt = j->p.maxIter;
    dcplx D[MAXINS], Dz0[MAXINS];
    const dcplx *zref = j->zref;
    int M = j->M, fast = f->fast;
    double ox, oy;
    pixel_offsets(j, x, y, &ox, &oy);
    dcplx off = ox + I * oy;
    dcplx dc, dz, dzp = 0;
    if (j->p.julia) { dc = 0; dz = off; }
    else { dc = off; dz = run_delta(&f->z0, j->z0ref, 0, dc, 0, Dz0); }
    int m = 0;
    float v = -1, a = 0;
    double prev = cabs2(zref[0] + dz);
    const int om = k->om;
    ostat st;
    dcplx zlast = zref[0] + dz;
    if (om) {
        dcplx cf = j->p.julia ? k->jc : (j->cxd + ox) + I * (j->cyd + oy);
        os_init(&st, j, creal(cf), cimag(cf), creal(zlast), cimag(zlast));
    }
    percheck pq;
    if (k->per) per_init(&pq, zref[0] + dz, j->p.periodEps2 > 0 ? j->p.periodEps2 : 1e-30);
    for (int it = 0; it < maxIt; it++) {
        dcplx ndz;
        if (fast == 2) {
            // (2Z + dz)·dz + dc を実数演算で（複素乗算の例外処理を避けて高速化）
            double Zr = creal(zref[m]), Zi = cimag(zref[m]);
            double dr = creal(dz), di = cimag(dz);
            double ar = 2 * Zr + dr, ai = 2 * Zi + di;
            ndz = (ar * dr - ai * di + creal(dc)) + I * (ar * di + ai * dr + cimag(dc));
        } else if (fast >= 3) {
            dcplx A = zref[m], Pp = A + dz, S = 1, Aj = 1;
            for (int kk = 1; kk < fast; kk++) { Aj *= A; S = Pp * S + Aj; }
            ndz = dz * S + dc;
        } else {
            ndz = run_delta(pm, j->refv + (size_t)m * L, dz, dc, dzp, D);
        }
        dcplx oldFull = zref[m] + dz;
        dzp = dz;
        dz = ndz;
        m++;
        dcplx zf = zref[m] + dz;
        double r2 = cabs2(zf);
        if (om) { os_step(&st, creal(zf), cimag(zf)); zlast = zf; }
        if (!isfinite(r2)) { v = (float)it; break; }
        if (j->p.convergence) {
            dcplx d = zf - oldFull;
            if (cabs2(d) < k->eps) {
                v = (float)it;
                a = (float)(carg(zf) / (2 * M_PI));
                if (a < 0) a += 1;
                break;
            }
        } else if (r2 > k->B2) { v = smooth_escape(it, r2, prev, k->logB, fast); break; }
        if (k->per && per_step(&pq, zf)) break;
        prev = r2;
        // リベース（Zhuoran 法）：参照軌道の終端、または |z| < |dz| になったら先頭に戻る
        if (m >= M || r2 < cabs2(dz)) {
            dz = zf - zref[0];
            dzp = oldFull;   // 参照の zp(0) = 0
            m = 0;
        }
    }
    *vo = v;
    if (ao) *ao = a;
    if (om && fo) *fo = os_final(&st, creal(zlast), cimag(zlast), v);
}

static void row_double(const fc_job *j, int y, float *vals, float *aux, float *feat) {
    pxc k; pxc_init(j, &k, feat != NULL);
    for (int x = 0; x < j->w; x++) px_double(j, &k, x, y, vals + x, aux ? aux + x : NULL, feat ? feat + x : NULL);
}
static void row_dd(const fc_job *j, int y, float *vals, float *aux, float *feat) {
    pxc k; pxc_init(j, &k, feat != NULL);
    for (int x = 0; x < j->w; x++) px_dd(j, &k, x, y, vals + x, aux ? aux + x : NULL, feat ? feat + x : NULL);
}
static void row_perturb(const fc_job *j, int y, float *vals, float *aux, float *feat) {
    pxc k; pxc_init(j, &k, feat != NULL);
    for (int x = 0; x < j->w; x++) px_perturb(j, &k, x, y, vals + x, aux ? aux + x : NULL, feat ? feat + x : NULL);
}

/// 指定した画素だけ計算する（適応的なアンチエイリアスで、模様の境目だけ細かく計算するのに使う）
void fc_job_pixels(const fc_job *j, const int *xs, const int *ys, int count,
                   float *vals, float *aux, float *feat) {
    if (!j || !xs || !ys || count <= 0) return;
    pxc k; pxc_init(j, &k, feat != NULL);
    for (int i = 0; i < count; i++) {
        int x = xs[i], y = ys[i];
        if (x < 0 || y < 0 || x >= j->w || y >= j->h) { vals[i] = -1; continue; }
        switch (j->method) {
            case 3: px_perturb(j, &k, x, y, vals + i, aux ? aux + i : NULL, feat ? feat + i : NULL); break;
            case 2: px_dd(j, &k, x, y, vals + i, aux ? aux + i : NULL, feat ? feat + i : NULL); break;
            default: px_double(j, &k, x, y, vals + i, aux ? aux + i : NULL, feat ? feat + i : NULL); break;
        }
    }
}

void fc_job_row(const fc_job *j, int y, float *vals, float *aux) { fc_job_row2(j, y, vals, aux, NULL); }

void fc_job_row2(const fc_job *j, int y, float *vals, float *aux, float *feat) {
    if (!j || y < 0 || y >= j->h) return;
    switch (j->method) {
        case 3: row_perturb(j, y, vals, aux, feat); break;
        case 2: row_dd(j, y, vals, aux, feat); break;
        default: row_double(j, y, vals, aux, feat); break;
    }
}

// =====================================================================
// ブッダブロ（Buddhabrot）
//   発散する点 c の軌道 z1..zn が通った位置を数えて濃淡にする（Melinda Green, 1993）。
//   拡大時はメトロポリス・ヘイスティングス法で、画面に寄与する c の周りを重点的に調べる
//   （Alexander Boswell, 2007 の方法）。
// =====================================================================
#include "fc_util.h"

#define BB_TASKS 64

typedef struct { uint64_t s; } bbrng;
static inline uint64_t bb_next(bbrng *r) {
    uint64_t x = r->s;
    x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
    r->s = x;
    return x * 0x2545F4914F6CDD1DULL;
}
static inline double bb_u(bbrng *r) { return (bb_next(r) >> 11) * (1.0 / 9007199254740992.0); }
static inline double bb_gauss(bbrng *r) {
    double u1 = bb_u(r) + 1e-300, u2 = bb_u(r);
    return sqrt(-2 * log(u1)) * cos(2 * M_PI * u2);
}

/// 画面に入った軌道点：何番目の点か、どの画素か
typedef struct { int i; uint32_t px; } bbhit;

typedef struct {
    bbrng rng;
    int hasState;
    double cr, ci;          // 現在の状態
    double F;               // 寄与（画面内の軌道点の数）
    dcplx *orb, *orb2;
    int n, n2;              // 軌道長
    int esc, esc2;          // 脱出した反復回数（-1 = 脱出せず）
    bbhit *hit, *hit2;      // 軌道のうち画面に入った点（hit が現在の状態、hit2 が次の候補）
    int nh, nh2;
} bbchain;

struct fc_bb {
    const fc_formula *f;
    fc_bb_params p;
    int W, H, maxAll;
    float *acc;             // layers × W × H
    long long samples;
    int method;
    double sx0, sx1, sy0, sy1;
    bbchain ch[BB_TASKS];
    long long quota[BB_TASKS];
    const volatile int *cancel;
};

static inline void bb_atomic_add(float *p, float v) {
    uint32_t *u = (uint32_t *)p;
    uint32_t old = __atomic_load_n(u, __ATOMIC_RELAXED), nw;
    do {
        float f;
        memcpy(&f, &old, 4);
        f += v;
        memcpy(&nw, &f, 4);
    } while (!__atomic_compare_exchange_n(u, &old, nw, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
}

/// 軌道を計算する。戻り値：脱出した反復回数（脱出しなければ -1）。orb に z1.. を入れ、*len に長さ
static int bb_orbit(const fc_bb *bb, double cr, double ci, dcplx *orb, int *len) {
    const fc_formula *f = bb->f;
    int maxIt = bb->maxAll;
    double B2 = bb->p.bailout * bb->p.bailout;
    dcplx c, z, zp = 0;
    if (bb->p.julia) { c = bb->p.cRe + I * bb->p.cIm; z = cr + I * ci; }
    else {
        c = cr + I * ci;
        z = run_double(&f->z0, 0, c, 0);
        // 主カージオイドと周期2の円板は発散しないので省く（z^2+c のとき）
        if (f->fast == 2 && !bb->p.anti) {
            double q = (cr - 0.25) * (cr - 0.25) + ci * ci;
            if (q * (q + (cr - 0.25)) < 0.25 * ci * ci) { *len = 0; return -1; }
            if ((cr + 1) * (cr + 1) + ci * ci < 0.0625) { *len = 0; return -1; }
        }
    }
    if (f->fast == 2) {
        double zr = creal(z), zi = cimag(z), cr2 = creal(c), ci2 = cimag(c);
        // 前と 1 ビットも違わない値に戻ったら、あとは同じ所を回り続けるだけで発散しない。
        // 残りの反復を省いても結果は変わらない（軌道そのものを描くアンチブッダブロでは省けない）
        const int cyc = !bb->p.anti;
        double kr = zr, ki = zi;
        int next = 32;
        for (int it = 0; it < maxIt; it++) {
            double nzr = zr * zr - zi * zi + cr2;
            zi = 2 * zr * zi + ci2;
            zr = nzr;
            orb[it] = zr + I * zi;
            if (zr * zr + zi * zi > B2) { *len = it + 1; return it + 1; }
            if (cyc) {
                if (zr == kr && zi == ki) { *len = it + 1; return -1; }
                if (it == next) { kr = zr; ki = zi; next *= 2; }
            }
        }
        *len = maxIt;
        return -1;
    }
    for (int it = 0; it < maxIt; it++) {
        dcplx nz = (f->fast >= 3) ? cpow_int_fast(z, f->fast) + c : run_double(&f->main, z, c, zp);
        zp = z;
        z = nz;
        orb[it] = z;
        double r2 = cabs2(z);
        if (!isfinite(r2) || r2 > B2) { *len = it + 1; return it + 1; }
    }
    *len = maxIt;
    return -1;
}

/// 層 L にこの軌道が入るか（入るなら使う点の数を返す）
static inline int bb_layer_len(const fc_bb *bb, int L, int esc, int len) {
    if (bb->p.anti) {
        if (esc >= 0 && esc <= bb->p.maxIter[L]) return 0;
        return len < bb->p.maxIter[L] ? len : bb->p.maxIter[L];
    }
    if (esc < 0) return 0;
    if (esc < bb->p.minIter[L] || esc > bb->p.maxIter[L]) return 0;
    return len;
}

static inline int bb_pix(const fc_bb *bb, dcplx z, int *px, int *py) {
    double x = ((creal(z) - bb->p.cx) / bb->p.scale + 0.5) * bb->W;
    double y = (0.5 - (cimag(z) - bb->p.cy) / (bb->p.scale * bb->H / bb->W)) * bb->H;
    if (!(x >= 0 && x < bb->W && y >= 0 && y < bb->H)) return 0;
    *px = (int)x; *py = (int)y;
    return 1;
}

/// 画面に入る軌道点を hit に書き出し、その数（寄与）を返す
static int bb_collect(const fc_bb *bb, int esc, const dcplx *orb, int len, bbhit *hit) {
    int best = 0;
    for (int L = 0; L < bb->p.layers; L++) {
        int n = bb_layer_len(bb, L, esc, len);
        if (n > best) best = n;
    }
    // ほとんどの点は画面の外なので、割り算をする前に、少し広めの枠でふるい落とす
    const double hw = bb->p.scale * 0.5000001, hh = hw * bb->H / bb->W, cx = bb->p.cx, cy = bb->p.cy;
    int cnt = 0, px, py;
    for (int i = 0; i < best; i++) {
        if (fabs(creal(orb[i]) - cx) > hw || fabs(cimag(orb[i]) - cy) > hh) continue;
        if (!bb_pix(bb, orb[i], &px, &py)) continue;
        hit[cnt].i = i;
        hit[cnt].px = (uint32_t)py * (uint32_t)bb->W + (uint32_t)px;
        cnt++;
    }
    return cnt;
}

/// 書き出しておいた点だけを足す（同じ軌道を何度も足すときに、軌道をたどり直さずに済む）
static void bb_splat_hits(fc_bb *bb, int esc, int len, const bbhit *hit, int nh, float w) {
    for (int L = 0; L < bb->p.layers; L++) {
        int n = bb_layer_len(bb, L, esc, len);
        float *a = bb->acc + (size_t)L * bb->W * bb->H;
        for (int k = 0; k < nh && hit[k].i < n; k++) bb_atomic_add(&a[hit[k].px], w);
    }
}

static void bb_splat(fc_bb *bb, int esc, const dcplx *orb, int len, float w) {
    for (int L = 0; L < bb->p.layers; L++) {
        int n = bb_layer_len(bb, L, esc, len);
        float *a = bb->acc + (size_t)L * bb->W * bb->H;
        int px, py;
        for (int i = 0; i < n; i++)
            if (bb_pix(bb, orb[i], &px, &py)) bb_atomic_add(&a[(size_t)py * bb->W + px], w);
    }
}

static void bb_random_point(fc_bb *bb, bbrng *r, double *cr, double *ci) {
    *cr = bb->sx0 + (bb->sx1 - bb->sx0) * bb_u(r);
    *ci = bb->sy0 + (bb->sy1 - bb->sy0) * bb_u(r);
}

static void bb_task(void *ctx, int t) {
    fc_bb *bb = (fc_bb *)ctx;
    bbchain *ch = &bb->ch[t];
    long long n = bb->quota[t];
    if (!ch->orb) {
        ch->orb = (dcplx *)malloc(sizeof(dcplx) * (size_t)bb->maxAll);
        ch->orb2 = (dcplx *)malloc(sizeof(dcplx) * (size_t)bb->maxAll);
    }
    if (bb->method == 1) {
        for (long long k = 0; k < n; k++) {
            if (bb->cancel && *bb->cancel) return;
            double cr, ci;
            bb_random_point(bb, &ch->rng, &cr, &ci);
            int len, esc = bb_orbit(bb, cr, ci, ch->orb, &len);
            if (len > 0) bb_splat(bb, esc, ch->orb, len, 1.f);
            // 実軸対称（z^2+c の c 平面）なら共役も
            if (!bb->p.julia && bb->f->fast >= 2 && len > 0) {
                for (int i = 0; i < len; i++) ch->orb2[i] = conj(ch->orb[i]);
                bb_splat(bb, esc, ch->orb2, len, 1.f);
            }
        }
        return;
    }
    // ---- メトロポリス・ヘイスティングス ----
    if (!ch->hit) {
        ch->hit = (bbhit *)malloc(sizeof(bbhit) * (size_t)bb->maxAll);
        ch->hit2 = (bbhit *)malloc(sizeof(bbhit) * (size_t)bb->maxAll);
    }
    if (!ch->hasState) {
        for (int tries = 0; tries < 400000; tries++) {
            if (bb->cancel && *bb->cancel) return;
            double cr, ci;
            bb_random_point(bb, &ch->rng, &cr, &ci);
            int len, esc = bb_orbit(bb, cr, ci, ch->orb, &len);
            double F = ch->nh = bb_collect(bb, esc, ch->orb, len, ch->hit);
            if (F > 0) { ch->cr = cr; ch->ci = ci; ch->F = F; ch->n = len; ch->esc = esc; ch->hasState = 1; break; }
        }
        if (!ch->hasState) return;
    }
    double sig0 = bb->p.scale * 0.15;
    for (long long k = 0; k < n; k++) {
        if (bb->cancel && *bb->cancel) return;
        double cr, ci;
        if (bb_u(&ch->rng) < 0.15) bb_random_point(bb, &ch->rng, &cr, &ci);
        else {
            double s = sig0 * exp(-4.0 * bb_u(&ch->rng));
            cr = ch->cr + bb_gauss(&ch->rng) * s;
            ci = ch->ci + bb_gauss(&ch->rng) * s;
        }
        int len, esc = bb_orbit(bb, cr, ci, ch->orb2, &len);
        double F = ch->nh2 = bb_collect(bb, esc, ch->orb2, len, ch->hit2);
        if (F > 0 && bb_u(&ch->rng) < F / ch->F) {
            dcplx *tmp = ch->orb; ch->orb = ch->orb2; ch->orb2 = tmp;
            bbhit *th = ch->hit; ch->hit = ch->hit2; ch->hit2 = th;
            ch->nh = ch->nh2;
            ch->cr = cr; ch->ci = ci; ch->F = F; ch->n = len; ch->esc = esc;
        }
        bb_splat_hits(bb, ch->esc, ch->n, ch->hit, ch->nh, (float)(1.0 / ch->F));
    }
}

fc_bb *fc_bb_create(const fc_formula *f, const fc_bb_params *p, unsigned seed) {
    if (!f || !p || p->width < 1 || p->height < 1) return NULL;
    fc_bb *bb = (fc_bb *)calloc(1, sizeof(fc_bb));
    bb->f = f;
    bb->p = *p;
    if (bb->p.layers != 3) bb->p.layers = 1;
    if (bb->p.bailout < 2) bb->p.bailout = 4;
    bb->W = p->width; bb->H = p->height;
    bb->maxAll = 1;
    for (int L = 0; L < bb->p.layers; L++) {
        if (bb->p.maxIter[L] < 2) bb->p.maxIter[L] = 2;
        if (bb->p.maxIter[L] > bb->maxAll) bb->maxAll = bb->p.maxIter[L];
    }
    bb->acc = (float *)calloc((size_t)bb->p.layers * bb->W * bb->H, sizeof(float));
    double R = p->sampleRadius > 0 ? p->sampleRadius : 2.2;
    bb->sx0 = -R; bb->sx1 = R; bb->sy0 = -R; bb->sy1 = R;
    if (!p->julia && f->fast == 2) { bb->sx0 = -2.1; bb->sx1 = 0.8; bb->sy0 = -1.25; bb->sy1 = 1.25; }
    double area = (bb->sx1 - bb->sx0) * (bb->sy1 - bb->sy0);
    double view = p->scale * p->scale * p->height / p->width;
    bb->method = p->sampling == 1 ? 1 : p->sampling == 2 ? 2 : (view < area * 0.15 ? 2 : 1);
    for (int t = 0; t < BB_TASKS; t++) bb->ch[t].rng.s = 0x9E3779B97F4A7C15ULL * (seed + 1) + (uint64_t)t * 0xD1B54A32D192ED03ULL + 1;
    return bb;
}

void fc_bb_run(fc_bb *bb, long long samples, const volatile int *cancel) {
    if (!bb) return;
    bb->cancel = cancel;
    long long per = samples / BB_TASKS + 1;
    // 一様サンプリングで対称性を使うときは半分でよい
    for (int t = 0; t < BB_TASKS; t++) bb->quota[t] = per;
    fc_parallel_for(BB_TASKS, bb_task, bb);
    bb->samples += per * BB_TASKS;
}

long long fc_bb_samples(const fc_bb *bb) { return bb ? bb->samples : 0; }
int fc_bb_method(const fc_bb *bb) { return bb ? bb->method : 0; }

static int bb_cmpf(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

/// 3 層のグラデーションに使う、明るさをそろえた色の表（r, g, b を n 組）。
/// 暗い色をそのまま使うと、濃い所が黒く抜けて形が分からなくなる。色あいだけを残し、
/// 黒に近くて色あいの無い所は、両隣の色でつなぐ
static float *bb_hues(const uint32_t *lut, int n) {
    float *c = (float *)malloc(sizeof(float) * 3 * (size_t)n);
    int prev = -1;                                   // 直前の、色あいのある所
    for (int k = 0; k <= n; k++) {
        float mx = 0;
        if (k < n) {
            for (int q = 0; q < 3; q++) {
                c[3 * k + q] = ((lut[k] >> (8 * q)) & 0xFF) / 255.f;
                mx = fmaxf(mx, c[3 * k + q]);
            }
            if (mx < 0.3f) continue;
            for (int q = 0; q < 3; q++) c[3 * k + q] /= mx;
        }
        for (int j = prev + 1; j < k; j++) {         // 飛ばした所を埋める
            float u = (float)(j - prev) / (float)(k - prev);
            for (int q = 0; q < 3; q++) {
                float b = k < n ? c[3 * k + q] : prev >= 0 ? c[3 * prev + q] : 1.f;
                float a = prev >= 0 ? c[3 * prev + q] : b;
                c[3 * j + q] = a + (b - a) * u;
            }
        }
        prev = k;
    }
    return c;
}

/// 圧縮した 3 層の濃さ。返すのは平均で、mix には長い軌道の層の割合（0..1）を入れる
static inline float bb_tones(const fc_bb *bb, size_t i, size_t N, const float *low, const float *norm, float ex, float g, float *mix) {
    float t[3];
    for (int L = 0; L < 3; L++) t[L] = powf(fmaxf(0.f, bb->acc[(size_t)L * N + i] - low[L]) / (norm[L] - low[L]) * ex, g);
    float sum = t[0] + t[1] + t[2];
    *mix = sum > 1e-6f ? (t[0] + 0.5f * t[1]) / sum : 0.f;
    return sum / 3.f;
}

void fc_bb_render(const fc_bb *bb, const fc_bb_look *lk, uint32_t *out) {
    if (!bb || !lk || !out) return;
    size_t N = (size_t)bb->W * bb->H;
    float norm[3] = {1, 1, 1}, low[3] = {0, 0, 0};
    for (int L = 0; L < bb->p.layers; L++) {
        const float *a = bb->acc + (size_t)L * N;
        size_t step = N / 200000 + 1, m = 0;
        float *s = (float *)malloc(sizeof(float) * (N / step + 1));
        for (size_t i = 0; i < N; i += step) if (a[i] > 0) s[m++] = a[i];
        if (m > 0) {
            qsort(s, m, sizeof(float), bb_cmpf);
            norm[L] = s[(size_t)(m * 0.9995)] > 0 ? s[(size_t)(m * 0.9995)] : s[m - 1];
            low[L] = s[(size_t)(m * 0.08)] * lk->blackPoint;
            if (low[L] >= norm[L]) low[L] = 0;
        }
        free(s);
    }
    float g = lk->gamma > 0.05f ? lk->gamma : 0.5f;
    float ex = lk->exposure > 0 ? lk->exposure : 1;
    float *hue = NULL, m0 = 0, m1 = 1;
    if (bb->p.layers == 3 && lk->lut && lk->lutN > 1) {
        hue = bb_hues(lk->lut, lk->lutN);
        // 層の割合は狭い範囲に固まっているので、実際の幅に合わせて広げる
        size_t step = N / 200000 + 1, m = 0;
        float *s = (float *)malloc(sizeof(float) * (N / step + 1)), mix;
        for (size_t i = 0; i < N; i += step) if (bb_tones(bb, i, N, low, norm, ex, g, &mix) > 0.15f) s[m++] = mix;
        if (m > 10) {
            qsort(s, m, sizeof(float), bb_cmpf);
            m0 = s[(size_t)(m * 0.02)];
            m1 = fmaxf(m0 + 0.02f, s[(size_t)(m * 0.98)]);
        }
        free(s);
    }
    for (size_t i = 0; i < N; i++) {
        float r = lk->bg[0], gg = lk->bg[1], b = lk->bg[2];
        if (bb->p.layers == 1 && lk->lut && lk->lutN > 0) {
            // 0..1 に圧縮してグラデーションを引く
            float t = fminf(1.f, powf(fmaxf(0.f, bb->acc[i] - low[0]) / (norm[0] - low[0]) * ex, g));
            int idx = (int)(t * (lk->lutN - 1));
            uint32_t pc = lk->lut[idx];
            float cr = (pc & 0xFF) / 255.f, cg = ((pc >> 8) & 0xFF) / 255.f, cb = ((pc >> 16) & 0xFF) / 255.f;
            // 背景と混ぜる（薄いところは背景色）
            float a = fminf(1.f, t * 3.f);
            r = r + (cr - r) * a; gg = gg + (cg - gg) * a; b = b + (cb - b) * a;
        } else {
            if (hue) {
                // 色あいは濃さを主に、層の割合を少し混ぜて選ぶ（割合だけだと、薄い所のざらつきが色に出る）
                float mix, v = bb_tones(bb, i, N, low, norm, ex, g, &mix);
                float pos = 0.75f * fminf(1.f, v) + 0.25f * fminf(1.f, fmaxf(0.f, (mix - m0) / (m1 - m0)));
                const float *c = hue + 3 * (int)(pos * (lk->lutN - 1));
                v *= 1.35f;
                float over = 0.8f * fmaxf(0.f, v - 0.85f);     // あふれた明るさは白へ
                r += v * c[0] + over; gg += v * c[1] + over; b += v * c[2] + over;
            } else for (int L = 0; L < bb->p.layers; L++) {
                float t = powf(fmaxf(0.f, bb->acc[(size_t)L * N + i] - low[L]) / (norm[L] - low[L]) * ex, g);
                r += t * lk->color[L][0]; gg += t * lk->color[L][1]; b += t * lk->color[L][2];
            }
            // 1 を超えた分はやわらかく飽和
            r = r < 0.8f ? r : 0.8f + 0.2f * (1.f - expf(-(r - 0.8f) * 5.f));
            gg = gg < 0.8f ? gg : 0.8f + 0.2f * (1.f - expf(-(gg - 0.8f) * 5.f));
            b = b < 0.8f ? b : 0.8f + 0.2f * (1.f - expf(-(b - 0.8f) * 5.f));
        }
        rgb col = RGB3(r, gg, b);
        out[i] = pack_srgb(col);
    }
    free(hue);
}

void fc_bb_free(fc_bb *bb) {
    if (!bb) return;
    for (int t = 0; t < BB_TASKS; t++) { free(bb->ch[t].orb); free(bb->ch[t].orb2); free(bb->ch[t].hit); free(bb->ch[t].hit2); }
    free(bb->acc);
    free(bb);
}

// ======================================================================
// 核探索（ミニマンデルブロの中心をニュートン法で求める）  z^d + c 用
//   1. 箱の4隅を反復し、像の四角形が原点を囲む最初の回数 = 箱の中の核の最小周期
//   2. f(c) = z_p(c) = 0 をニュートン法で解く（z は多倍長、導関数は指数つき倍精度）
//   3. 核のまわりのミニ集合の大きさを見積もる（Heiland-Allen の方法）
// ======================================================================
typedef struct { dcplx m; long e; } cfe;      // m · 2^e
static cfe cfe_norm(cfe a) {
    double mag = fmax(fabs(creal(a.m)), fabs(cimag(a.m)));
    if (mag == 0 || !isfinite(mag)) return a;
    int ex;
    frexp(mag, &ex);
    a.m = ldexp(creal(a.m), -ex) + I * ldexp(cimag(a.m), -ex);
    a.e += ex;
    return a;
}
static cfe cfe_mul(cfe a, cfe b) { cfe r = { a.m * b.m, a.e + b.e }; return cfe_norm(r); }
static cfe cfe_add(cfe a, cfe b) {
    if (a.m == 0) return b;
    if (b.m == 0) return a;
    if (a.e < b.e) { cfe t = a; a = b; b = t; }
    long d = a.e - b.e;
    cfe r = a;
    if (d < 200) r.m = a.m + (ldexp(creal(b.m), (int)-d) + I * ldexp(cimag(b.m), (int)-d));
    return cfe_norm(r);
}
static cfe cfe_from(dcplx z) { cfe r = { z, 0 }; return cfe_norm(r); }
static cfe cfe_inv(cfe a) { cfe r = { 1.0 / a.m, -a.e }; return cfe_norm(r); }
static double cfe_log10abs(cfe a) { return a.m == 0 ? -1e30 : log10(cabs(a.m)) + a.e * 0.30102999566398120; }

// 多倍長 → 指数つき倍精度（とても小さい値でも有効桁を保つ）
static void bf_to_fe(const bf *a, double *m, long *e) {
    int top = -1;
    for (int i = a->n + 1; i >= 0; i--) if (a->d[i]) { top = i; break; }
    if (top < 0) { *m = 0; *e = 0; return; }
    double r = 0;
    for (int k = 0; k < 3 && top - k >= 0; k++) r += ldexp((double)a->d[top - k], -32 * k);
    *m = a->neg ? -r : r;
    *e = 32L * (top - a->n);
}
static cfe bc_to_fe(const bc *a) {
    double mr, mi; long er, ei;
    bf_to_fe(&a->re, &mr, &er);
    bf_to_fe(&a->im, &mi, &ei);
    cfe x = { mr, er }, y = { I * mi, ei };
    return cfe_add(cfe_norm(x), cfe_norm(y));
}
// 指数つき倍精度 → 多倍長
static void bf_from_fe(bf *r, double m, long e, int n) {
    bf_zero(r, n);
    if (m == 0 || !isfinite(m)) return;
    r->neg = m < 0;
    int ex;
    double f = frexp(fabs(m), &ex);
    uint64_t M = (uint64_t)ldexp(f, 53);
    long sh = (long)ex + e - 53 + 32L * n;
    if (sh < 0) {
        if (-sh >= 64) { r->neg = 0; return; }
        M >>= -sh;
        sh = 0;
    }
    long limb = sh / 32; int off = (int)(sh % 32);
    bf_put_shifted(r, M, limb, off, n);
    if (bf_iszero(r)) r->neg = 0;
}
static void bc_pow_int(bc *r, const bc *z, int d) {
    bc acc;
    bc_sqr(&acc, z);
    for (int k = 2; k < d; k++) { bc t; bc_mul(&t, &acc, z); acc = t; }
    *r = acc;
}
// 四角形 p[0..3] が原点を囲むか（交差数）
static int surrounds_origin(const dcplx *p) {
    int odd = 0;
    for (int i = 0; i < 4; i++) {
        double ax = creal(p[i]), ay = cimag(p[i]);
        double bx = creal(p[(i + 1) & 3]), by = cimag(p[(i + 1) & 3]);
        if ((ay > 0) != (by > 0)) {
            // 辺と正の実軸の交点の符号だけを見る（大きさの違う数でも桁落ちしにくい形）
            double s = ax * (by - ay) - ay * (bx - ax);
            if ((s > 0) == (by > ay)) odd ^= 1;
        }
    }
    return odd;
}

int fc_nucleus_find(const char *cxs, const char *cys, double radius, int power, int maxPeriod,
                    char *outX, char *outY, int outlen, double *sizeLog10, double *sizeAngle,
                    const volatile int *cancel) {
    if (power < 2) power = 2;
    if (power > 8) power = 8;
    if (!(radius > 0)) return 0;
    int digits = (int)(-log10(radius) * 3.0) + 45;
    if (digits < 60) digits = 60;
    int n = limbs_for_digits(digits);
    bc c0;
    if (!bf_from_string(&c0.re, cxs, n)) bf_zero(&c0.re, n);
    if (!bf_from_string(&c0.im, cys, n)) bf_zero(&c0.im, n);

    // --- 1. 箱の周期 ---
    bc cc[4], zz[4];
    static const double sx[4] = { -1, 1, 1, -1 }, sy[4] = { -1, -1, 1, 1 };
    for (int k = 0; k < 4; k++) {
        bc off;
        bc_from(&off, sx[k] * radius, sy[k] * radius, n);
        bc_add(&cc[k], &c0, &off);
        zz[k] = cc[k];                       // z_1 = c
    }
    int period = 0;
    for (int p = 1; p <= maxPeriod; p++) {
        if (cancel && *cancel) return 0;
        dcplx q[4];
        int big = 0;
        for (int k = 0; k < 4; k++) {
            // とても小さい値でも符号と比が正しく出るよう、共通の指数でそろえる
            q[k] = bc_to(&zz[k]);
            if (cabs(q[k]) > 1e6) big = 1;
        }
        if (big) return 0;                   // 発散：箱の中に核は無い
        double mx = 0;
        for (int k = 0; k < 4; k++) mx = fmax(mx, cabs(q[k]));
        if (mx < 1e-250) {                   // 倍精度の下限に近いときは指数つきで取り直す
            cfe f[4]; long emax = -1000000000L;
            for (int k = 0; k < 4; k++) { f[k] = bc_to_fe(&zz[k]); if (f[k].m != 0 && f[k].e > emax) emax = f[k].e; }
            for (int k = 0; k < 4; k++) {
                long d = emax - f[k].e;
                q[k] = (f[k].m == 0 || d > 1000) ? 0 : ldexp(creal(f[k].m), (int)-d) + I * ldexp(cimag(f[k].m), (int)-d);
            }
        }
        if (surrounds_origin(q)) { period = p; break; }
        for (int k = 0; k < 4; k++) {
            bc t;
            bc_pow_int(&t, &zz[k], power);
            bc_add(&zz[k], &t, &cc[k]);
        }
    }
    if (!period) return 0;

    // --- 2. ニュートン法 ---
    bc c = c0;
    double tolLog = -(double)(n * 32 - 48) * 0.30103;      // これより小さい修正は精度の限界
    int ok = 0;
    for (int it = 0; it < 80; it++) {
        if (cancel && *cancel) return 0;
        bc z = c;                                          // z_1
        cfe dz = cfe_from(1.0);                            // dz_1/dc
        for (int i = 1; i < period; i++) {
            dcplx zd = bc_to(&z);
            dcplx zp = 1;
            for (int k = 1; k < power; k++) zp *= zd;      // z^(d-1)
            dz = cfe_add(cfe_mul(cfe_from(power * zp), dz), cfe_from(1.0));
            bc t;
            bc_pow_int(&t, &z, power);
            bc_add(&z, &t, &c);
        }
        cfe zf = bc_to_fe(&z);
        if (zf.m == 0) { ok = 1; break; }
        if (dz.m == 0) return 0;
        cfe step = cfe_mul(zf, cfe_inv(dz));
        double sl = cfe_log10abs(step);
        if (sl > log10(radius) + 1.5) return 0;            // 箱の外へ飛ぶ：失敗
        bc d;
        bf_from_fe(&d.re, creal(step.m), step.e, n);
        bf_from_fe(&d.im, cimag(step.m), step.e, n);
        bc_sub(&c, &c, &d);
        if (sl < tolLog || sl < log10(radius) * 2.6 - 12) { ok = 1; break; }
    }
    if (!ok) return 0;
    // 箱から大きく外れていないか
    {
        bc dd; bc_sub(&dd, &c, &c0);
        if (cabs(bc_to(&dd)) > radius * 3.0) return 0;
    }

    // --- 3. ミニ集合の大きさ ---
    {
        bc z = c;
        cfe l = cfe_from(1.0), b = cfe_from(1.0);
        for (int i = 1; i < period; i++) {
            dcplx zd = bc_to(&z);
            dcplx zp = 1;
            for (int k = 1; k < power; k++) zp *= zd;
            l = cfe_mul(l, cfe_from(power * zp));
            if (l.m != 0) b = cfe_add(b, cfe_inv(l));
            bc t;
            bc_pow_int(&t, &z, power);
            bc_add(&z, &t, &c);
        }
        // size = 1 / (b · l^(d/(d-1)))
        double ex = (double)power / (double)(power - 1);
        double ll = cfe_log10abs(l), lb = cfe_log10abs(b);
        double sz = -(lb + ex * ll);
        // 大きさが倍精度で表せる範囲（10^-290 〜 10^-1）に無ければ使えない。
        // 周期が大きいミニ集合は本当に 10^-5000 のような大きさになり、
        // そのまま返すと pow(10, sz) が 0 になって「倍率が無限大」の経路ができてしまう
        if (!isfinite(sz) || sz > -0.3 || sz < -290) return 0;
        if (sizeLog10) *sizeLog10 = sz;
        if (sizeAngle) *sizeAngle = -(carg(b.m) + ex * carg(l.m));
    }
    bf_to_string(&c.re, outX, outlen, digits);
    bf_to_string(&c.im, outY, outlen, digits);
    return period;
}

/// 参照軌道を単精度の (x, y) 並びで取り出す（GPU に渡す用）。戻り値は取り出した組数
int fc_job_ref_copy(const fc_job *j, float *out, int maxPairs) {
    if (!j || !out || maxPairs <= 0 || !j->zref) return 0;
    int n = j->M + 1;
    if (n > maxPairs) n = maxPairs;
    for (int i = 0; i < n; i++) {
        out[2 * i] = (float)creal(j->zref[i]);
        out[2 * i + 1] = (float)cimag(j->zref[i]);
    }
    return n;
}

/// 参照軌道を倍精度で取り出す（GPU へ hi/lo の2つの単精度に分けて渡すため）
int fc_job_ref_copy_double(const fc_job *j, double *out, int maxPairs) {
    if (!j || !out || maxPairs <= 0 || !j->zref) return 0;
    int n = j->M + 1;
    if (n > maxPairs) n = maxPairs;
    for (int i = 0; i < n; i++) {
        out[2 * i] = creal(j->zref[i]);
        out[2 * i + 1] = cimag(j->zref[i]);
    }
    return n;
}

/// この job を GPU（df32 摂動カーネル）で計算できるか。可能なら冪指数（2 以上）、不可なら 0
int fc_job_gpu_power(const fc_job *j) {
    if (!j || !j->zref || !j->f) return 0;
    if (j->method != 3) return 0;              /* 摂動法以外は参照軌道が無い */
    if (j->f->fast < 2) return 0;              /* z^p + c 形以外は非対応 */
    if (j->p.convergence) return 0;            /* 収束判定モードは非対応 */
    if (j->p.orbitStat) return 0;              /* 軌道統計の着色は非対応 */
    if (j->M < 1) return 0;
    if (!j->p.julia) {
        /* 初期値 z0 が c に依存する式（z0 = c など）は非対応 */
        dcplx D[MAXINS];
        dcplx d = run_delta(&j->f->z0, j->z0ref, 0, 1.0 + 0.0 * I, 0, D);
        if (creal(d) != 0 || cimag(d) != 0) return 0;
    }
    return j->f->fast;
}

/// 式そのものが GPU（df32 摂動）向きか。可能なら冪指数（2 以上）、不可なら 0。
/// job を作る前のふるい分け用（参照軌道の計算を無駄にしないため）
int fc_formula_gpu_power(const fc_formula *f) {
    if (!f) return 0;
    return f->fast >= 2 ? f->fast : 0;
}
