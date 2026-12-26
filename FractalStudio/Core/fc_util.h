// 内部用ユーティリティ（乱数・ノイズ・並列処理・ラスタライザ）
#ifndef FC_UTIL_H
#define FC_UTIL_H

#include <stdint.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// ---------- 小物 ----------
static inline float clampf(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
static inline float mixf(float a, float b, float t) { return a + (b - a) * t; }
static inline float smoothf(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}
static inline float fractf_(float x) { return x - floorf(x); }

typedef struct { float r, g, b; } rgb;
static inline rgb RGB3(float r, float g, float b) { rgb c = {r, g, b}; return c; }
static inline rgb rgb_mix(rgb a, rgb b, float t) { return RGB3(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t); }
static inline rgb rgb_scale(rgb a, float s) { return RGB3(a.r * s, a.g * s, a.b * s); }
static inline rgb rgb_add(rgb a, rgb b) { return RGB3(a.r + b.r, a.g + b.g, a.b + b.b); }
static inline rgb rgb_mul(rgb a, rgb b) { return RGB3(a.r * b.r, a.g * b.g, a.b * b.b); }
static inline float srgb2lin(float c) { return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f); }
static inline float lin2srgb(float c) { c = clampf(c, 0.f, 1.f); return c <= 0.0031308f ? c * 12.92f : 1.055f * powf(c, 1.f / 2.4f) - 0.055f; }
static inline rgb rgb_lin(rgb c) { return RGB3(srgb2lin(c.r), srgb2lin(c.g), srgb2lin(c.b)); }
static inline rgb rgb_srgb(rgb c) { return RGB3(lin2srgb(c.r), lin2srgb(c.g), lin2srgb(c.b)); }
static inline uint32_t pack_srgb(rgb c) {
    uint32_t r = (uint32_t)(clampf(c.r, 0, 1) * 255.f + 0.5f);
    uint32_t g = (uint32_t)(clampf(c.g, 0, 1) * 255.f + 0.5f);
    uint32_t b = (uint32_t)(clampf(c.b, 0, 1) * 255.f + 0.5f);
    return r | (g << 8) | (b << 16) | 0xFF000000u;
}

// ---------- 乱数 ----------
typedef struct { uint64_t s; } fc_rng;
static inline uint64_t rng_next(fc_rng *r) {
    r->s += 0x9E3779B97F4A7C15ULL;
    uint64_t z = r->s;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}
static inline float rng_f(fc_rng *r) { return (float)(rng_next(r) >> 40) / 16777216.f; }
static inline float rng_range(fc_rng *r, float a, float b) { return a + (b - a) * rng_f(r); }
static inline int rng_int(fc_rng *r, int n) { return n <= 1 ? 0 : (int)(rng_next(r) % (uint64_t)n); }
static inline float rng_gauss(fc_rng *r) {
    float u1 = fmaxf(1e-7f, rng_f(r)), u2 = rng_f(r);
    return sqrtf(-2.f * logf(u1)) * cosf(6.2831853f * u2);
}
static inline fc_rng rng_make(uint64_t seed) { fc_rng r = {seed * 0x2545F4914F6CDD1DULL + 0x1234567ULL}; rng_next(&r); return r; }

static inline float hash2i(int x, int y, uint32_t seed) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFFF) / 16777216.f;
}
static inline float hash3i(int x, int y, int z, uint32_t seed) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)z * 2147483647u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFFF) / 16777216.f;
}

// ---------- ノイズ ----------
typedef struct { int p[512]; uint32_t seed; } fc_noise;
void noise_init(fc_noise *n, uint32_t seed);
float noise3(const fc_noise *n, float x, float y, float z);              // -1..1
float fbm3(const fc_noise *n, float x, float y, float z, int oct, float gain);
float turb3(const fc_noise *n, float x, float y, float z, int oct, float gain);
float ridged3(const fc_noise *n, float x, float y, float z, int oct, float gain);
/// 2D 値ノイズ＋解析的微分（0..1）
float vnoise2d(const fc_noise *n, float x, float y, float *dx, float *dy);
/// 侵食風 fBm（微分で減衰させる）
float erosion_fbm(const fc_noise *n, float x, float y, int oct, float gain);

// ---------- 並列 ----------
typedef void (*fc_index_fn)(void *ctx, int i);
/// fc_stop_flag が立ったら、残りの番号は飛ばして戻る
void fc_parallel_for(int n, fc_index_fn fn, void *ctx);

// ---------- 中断 ----------
// 自然物の描画では、時間のかかる処理（侵食・線や楕円の描画・並列の繰り返し）が
// それぞれ自分で中断を確かめる。引数で渡し回らずに済むよう、描画を始めたスレッドごとに覚えておく
// （プレビューと高解像度の書き出しが同時に動いても混ざらない）
#ifdef __cplusplus
#define FC_THREAD_LOCAL thread_local
#else
#define FC_THREAD_LOCAL _Thread_local
#endif
extern FC_THREAD_LOCAL const volatile int *fc_stop_flag;
/// 中断を頼まれたか。頼まれたら結果は捨てられるので、途中の値のまま抜けてよい
static inline int fc_stopped(void) { const volatile int *p = fc_stop_flag; return p && *p; }

// ---------- キャンバス（sRGB の float, y=0 が上） ----------
typedef struct { int w, h; float *px; } fc_canvas;
fc_canvas *canvas_new(int w, int h);
void canvas_free(fc_canvas *c);
void canvas_to_rgbx(const fc_canvas *c, uint32_t *out);
static inline void canvas_blend(fc_canvas *c, int x, int y, rgb col, float a) {
    if ((unsigned)x >= (unsigned)c->w || (unsigned)y >= (unsigned)c->h || a <= 0.f) return;
    float *p = c->px + 3 * ((size_t)y * c->w + x);
    if (a > 1.f) a = 1.f;
    p[0] += (col.r - p[0]) * a;
    p[1] += (col.g - p[1]) * a;
    p[2] += (col.b - p[2]) * a;
}
static inline rgb canvas_get(const fc_canvas *c, int x, int y) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= c->w) x = c->w - 1;
    if (y >= c->h) y = c->h - 1;
    const float *p = c->px + 3 * ((size_t)y * c->w + x);
    return RGB3(p[0], p[1], p[2]);
}
static inline void canvas_set(fc_canvas *c, int x, int y, rgb col) {
    float *p = c->px + 3 * ((size_t)y * c->w + x);
    p[0] = col.r; p[1] = col.g; p[2] = col.b;
}
void canvas_vgradient(fc_canvas *c, rgb top, rgb bottom, float gamma);
/// 先細りの線分（a〜b, 半径 ra〜rb）。shade>0 で円柱風の陰影（光は左上）
void draw_capsule(fc_canvas *c, float ax, float ay, float bx, float by, float ra, float rb,
                  rgb col, float alpha, float shade);
/// 楕円（回転, ソフトエッジ）。light>0 で球状の陰影
void draw_ellipse(fc_canvas *c, float cx, float cy, float rx, float ry, float rot, rgb col, float alpha, float light);
/// 多角形の塗り（偶奇規則, 4倍スーパーサンプル）
typedef rgb (*fc_shader_fn)(void *ctx, float x, float y, float *alpha);
void fill_polygon(fc_canvas *c, const float *xy, int n, rgb col, float alpha, fc_shader_fn shader, void *sctx);
/// ガウスぼかし（箱フィルタ3回）
void canvas_blur(fc_canvas *c, float radius);
/// 明るい部分の発光（ブルーム）
void canvas_bloom(fc_canvas *c, float threshold, float radius, float strength);
void canvas_vignette(fc_canvas *c, float amount);

// ---------- パラメータ ----------
typedef struct {
    int n;
    const char *const *keys;
    const double *vals;
    int npal;
    const float *pal;
    int mode;
    int w, h;
    uint32_t seed;
    const volatile int *cancel;
    int f1;            // 1/f ゆらぎを使う
    float fluct;       // ゆらぎの強さ 0..1
    float colorVar;    // 色の豊かさ 0..1
    int npalBase;      // 元のパレットの色数（それ以降はユーザーが追加した色）
} fc_nctx;
double P(const fc_nctx *c, const char *key, double def);
rgb PAL(const fc_nctx *c, int i);
rgb PALGRAD(const fc_nctx *c, float t);   // パレット全体をグラデーションとして
static inline int CANCELLED(const fc_nctx *c) { return c->cancel && *c->cancel; }

// ---------------- 1/f ゆらぎ（Voss-McCartney 法のピンクノイズ） ----------------
typedef struct { float rows[16]; uint32_t n; float sum; fc_rng r; } fc_pink;
void pink_init(fc_pink *p, uint64_t seed);
/// 1/f スペクトルの系列（おおよそ -1..1、標準偏差 0.5 程度）
float pink_next(fc_pink *p);
/// ゆらぎ：1/f が有効なら 1/f 系列、無効なら一様乱数（どちらも -1..1）
static inline float FLUCT(const fc_nctx *c, fc_pink *p, fc_rng *r) {
    return c->f1 ? clampf(pink_next(p) * 1.6f, -1.f, 1.f) : rng_range(r, -1.f, 1.f);
}
/// 色のばらつき：パレットの色 i を、色相・彩度・明度を少しずつ変えて返す（葉・花びら・石などの1つ1つ）
rgb PALV(const fc_nctx *c, int i, fc_rng *r);
rgb rgb_vary(const fc_nctx *c, rgb col, fc_rng *r);
/// 画像全体の色の豊かさ（ゆるやかな色相・彩度・明度のむら）
void color_enrich(const fc_nctx *c, uint32_t *out, int skyGuard);
/// 1/f ゆらぎ：ノイズの粗さそのものを場所によって変える強さ（0 = 無効）。描画の前に設定する
extern float fc_g_fluct;
/// 仕上げ：像全体をごくわずかに不規則にゆがめる（規則的すぎる形を崩す）
void organic_warp(const fc_nctx *c, uint32_t *out, float amount);

#endif
