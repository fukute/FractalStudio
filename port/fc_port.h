// 移植用の互換ヘッダ（MSVC 用）
//
// C コア（FractalStudio/Core/*.c）は macOS では C としてビルドされる。
// Windows 版ではこのヘッダを /FI でソースの先頭に差し込み、処理系ごとの差を埋める。
// 複素数の表記だけはコアの側を Core/fc_cplx.h の名前に直してある。
//
//   埋める差:
//     1. 複素数    Core/fc_cplx.h が受け持つ（C なら C99、C++ なら std::complex）
//     2. 原子操作  __atomic_* → MSVC の Interlocked 系
//     3. スレッド  pthread → Win32
//     4. その他    __thread・sysconf・M_PI・M_E
//
// 2〜4 は「言語」ではなく「OS と処理系」の差なので、ソースを書き換えずに
// ここで写すのが素直。計算の中身は何も変わらない。
//
#ifndef FC_PORT_H
#define FC_PORT_H

// ---------------------------------------------------------------- 算術の定数
#ifdef _MSC_VER
#  ifndef _USE_MATH_DEFINES
#    define _USE_MATH_DEFINES
#  endif
#  ifndef _CRT_SECURE_NO_WARNINGS
#    define _CRT_SECURE_NO_WARNINGS
#  endif
#endif

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#  define M_PI 3.14159265358979323846
#endif
#ifndef M_E
#  define M_E 2.71828182845904523536
#endif

#ifdef _MSC_VER

// ------------------------------------------------------------ スレッド局所
// formula.c の `static __thread bc R[MAXINS]`
#define __thread __declspec(thread)

// ------------------------------------------------------------ ビット演算
#include <intrin.h>

// fc_util.c：2 のべき乗の指数を取る（n != 0 のときだけ呼ばれる）
static __inline int fc_ctz(unsigned x) {
    unsigned long i;
    if (_BitScanForward(&i, (unsigned long)x)) return (int)i;
    return 32;
}
#define __builtin_ctz(x) fc_ctz((unsigned)(x))

// ---------------------------------------------------------------- 原子操作

#define __ATOMIC_RELAXED 0

// fc_util.c：仕事の割り当て番号を 1 つ進める
#define __atomic_fetch_add(p, v, m) \
    _InterlockedExchangeAdd((volatile long *)(p), (long)(v))

// formula.c：float を 32bit 整数として読み、比較交換で足し込む
#define __atomic_load_n(p, m) (*(volatile uint32_t *)(p))

static __inline int fc_cas32(volatile uint32_t *p, uint32_t *expected, uint32_t desired) {
    long prev = _InterlockedCompareExchange((volatile long *)p, (long)desired, (long)(*expected));
    if ((uint32_t)prev == *expected) return 1;
    *expected = (uint32_t)prev;   // 失敗したら今の値を返すのが GCC の約束
    return 0;
}
#define __atomic_compare_exchange_n(p, exp, des, weak, succ, fail) \
    fc_cas32((volatile uint32_t *)(p), (exp), (uint32_t)(des))

#endif  // _MSC_VER

// ---------------------------------------------------------------- スレッド
//
// コアが使うのは pthread_create / pthread_join / pthread_t の 3 つだけ。
// Win32 の生スレッドに写す（C としてビルドする構成でも動くように、
// C++ の std::thread は使わない）。
//
#ifdef _WIN32

// 使わないものまで読み込むと、rad2 のような短い名前まで定数にされてしまう
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <process.h>
#include <windows.h>

// windows.h は 16 ビット時代の名残で near と far を「何も無い」に置き換える。
// コアではふつうの変数名として使っているので、元に戻しておく
#undef near
#undef far
#undef small
#undef interface

typedef HANDLE pthread_t;

typedef struct {
    void *(*fn)(void *);
    void *arg;
} fc_thunk;

static unsigned __stdcall fc_thread_entry(void *p) {
    fc_thunk *t = (fc_thunk *)p;
    t->fn(t->arg);
    free(t);
    return 0;
}

static __inline int pthread_create(pthread_t *th, void *attr, void *(*fn)(void *), void *arg) {
    (void)attr;
    fc_thunk *t = (fc_thunk *)malloc(sizeof(fc_thunk));
    uintptr_t h;
    if (!t) return -1;
    t->fn = fn;
    t->arg = arg;
    h = _beginthreadex(NULL, 0, fc_thread_entry, t, 0, NULL);
    if (!h) {
        free(t);
        return -1;
    }
    *th = (HANDLE)h;
    return 0;
}

static __inline int pthread_join(pthread_t th, void **ret) {
    (void)ret;
    WaitForSingleObject(th, INFINITE);
    CloseHandle(th);
    return 0;
}

// sysconf(_SC_NPROCESSORS_ONLN) で論理コア数を取っている
#define _SC_NPROCESSORS_ONLN 1
static __inline long sysconf(int name) {
    SYSTEM_INFO si;
    (void)name;
    GetSystemInfo(&si);
    return (long)si.dwNumberOfProcessors;
}

// fc_util.c が #include <unistd.h> / <pthread.h> するので、空の物を置き換える。
// MSVC は山かっこの検索に /I を使うので、port/msvc_stubs をインクルードパスに入れる。

#endif  // _WIN32

#endif  // FC_PORT_H
