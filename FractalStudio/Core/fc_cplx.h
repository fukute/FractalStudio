// 複素数型の互換ヘッダ
//
// formula.c は複素数を多用する。処理系によって扱いが違うので、ここで吸収する。
//
//   C（clang / gcc）     C99 の `double _Complex`。macOS / Xcode はこれ。
//   C++（MSVC 含む）     std::complex<double>。
//
// MSVC の C コンパイラは C99 の複素数演算に対応していないため、
// Windows 版は C コアを C++ としてビルドする。演算子はどちらでも同じに働くので、
// 必要なのは型名と関数名の差を埋めることだけ。計算の中身は変わらない。
//
#ifndef FC_CPLX_H
#define FC_CPLX_H

#ifdef __cplusplus

#include <complex>

typedef std::complex<double> dcplx;

static inline double carg_(const dcplx &z) { return std::arg(z); }

// C99 の名前を std:: に写す
static inline double creal(const dcplx &z) { return z.real(); }
static inline double cimag(const dcplx &z) { return z.imag(); }
static inline double cabs (const dcplx &z) { return std::abs(z); }
static inline double carg (const dcplx &z) { return std::arg(z); }
static inline dcplx  cexp (const dcplx &z) { return std::exp(z); }
static inline dcplx  clog (const dcplx &z) { return std::log(z); }
static inline dcplx  csqrt(const dcplx &z) { return std::sqrt(z); }
static inline dcplx  csin (const dcplx &z) { return std::sin(z); }
static inline dcplx  ccos (const dcplx &z) { return std::cos(z); }
static inline dcplx  ctan (const dcplx &z) { return std::tan(z); }
static inline dcplx  csinh(const dcplx &z) { return std::sinh(z); }
static inline dcplx  ccosh(const dcplx &z) { return std::cosh(z); }
static inline dcplx  ctanh(const dcplx &z) { return std::tanh(z); }
static inline dcplx  conj (const dcplx &z) { return std::conj(z); }

// 虚数単位。C の I に相当する
static const dcplx dcplx_I(0.0, 1.0);
#ifndef I
#  define I dcplx_I
#endif

// std::complex は complex<double> × int を定義していないので、
// 整数との積・和を書けるようにしておく（C ではそのまま書けた）
static inline dcplx operator*(const dcplx &a, int b) { return a * (double)b; }
static inline dcplx operator*(int a, const dcplx &b) { return (double)a * b; }
static inline dcplx operator+(const dcplx &a, int b) { return a + (double)b; }
static inline dcplx operator+(int a, const dcplx &b) { return (double)a + b; }
static inline dcplx operator-(const dcplx &a, int b) { return a - (double)b; }
static inline dcplx operator-(int a, const dcplx &b) { return (double)a - b; }
static inline dcplx operator/(const dcplx &a, int b) { return a / (double)b; }
static inline dcplx operator/(int a, const dcplx &b) { return (double)a / b; }
static inline bool  operator==(const dcplx &a, int b) { return a == (double)b; }
static inline bool  operator!=(const dcplx &a, int b) { return a != (double)b; }

#else   // ---------------- C（macOS / Linux / Android）

#include <complex.h>

typedef double _Complex dcplx;

#endif

#endif  // FC_CPLX_H
