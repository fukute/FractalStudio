#include "fc_util.h"
#include "fcore.h"
#include <pthread.h>
#include <unistd.h>

// ---------------- ノイズ ----------------
void noise_init(fc_noise *n, uint32_t seed) {
    fc_rng r = rng_make(seed + 77);
    int perm[256];
    for (int i = 0; i < 256; i++) perm[i] = i;
    for (int i = 255; i > 0; i--) {
        int j = rng_int(&r, i + 1);
        int t = perm[i]; perm[i] = perm[j]; perm[j] = t;
    }
    for (int i = 0; i < 512; i++) n->p[i] = perm[i & 255];
    n->seed = seed;
}

static inline float fade(float t) { return t * t * t * (t * (t * 6.f - 15.f) + 10.f); }
static inline float grad3(int h, float x, float y, float z) {
    h &= 15;
    float u = h < 8 ? x : y;
    float v = h < 4 ? y : ((h == 12 || h == 14) ? x : z);
    return ((h & 1) ? -u : u) + ((h & 2) ? -v : v);
}

float noise3(const fc_noise *n, float x, float y, float z) {
    if (!(fabsf(x) < 1e7f && fabsf(y) < 1e7f && fabsf(z) < 1e7f)) return 0.f;
    float fx = floorf(x), fy = floorf(y), fz = floorf(z);
    int X = (int)fx & 255, Y = (int)fy & 255, Z = (int)fz & 255;
    x -= fx; y -= fy; z -= fz;
    float u = fade(x), v = fade(y), w = fade(z);
    const int *p = n->p;
    int A = p[X] + Y, AA = p[A] + Z, AB = p[A + 1] + Z;
    int B = p[X + 1] + Y, BA = p[B] + Z, BB = p[B + 1] + Z;
    float l1 = mixf(grad3(p[AA], x, y, z), grad3(p[BA], x - 1, y, z), u);
    float l2 = mixf(grad3(p[AB], x, y - 1, z), grad3(p[BB], x - 1, y - 1, z), u);
    float l3 = mixf(grad3(p[AA + 1], x, y, z - 1), grad3(p[BA + 1], x - 1, y, z - 1), u);
    float l4 = mixf(grad3(p[AB + 1], x, y - 1, z - 1), grad3(p[BB + 1], x - 1, y - 1, z - 1), u);
    return mixf(mixf(l1, l2, v), mixf(l3, l4, v), w);
}

float fc_g_fluct = 0;
/// 多重フラクタル：ゆるやかに変わるノイズで「粗さ」を変える（なめらかな所と荒れた所ができる）
static inline float fluct_gain(const fc_noise *n, float x, float y, float z, float gain) {
    float m = noise3(n, x * 0.37f + 31.7f, y * 0.37f - 12.3f, z * 0.37f + 5.1f) + 0.5f * noise3(n, x * 0.11f - 7.7f, y * 0.11f + 3.3f, z * 0.11f);
    return clampf(gain * (1.f + 0.3f * fc_g_fluct * m), 0.2f, 0.8f);
}

float fbm3(const fc_noise *n, float x, float y, float z, int oct, float gain) {
    float s = 0, a = 1, norm = 0;
    if (fc_g_fluct > 0) gain = fluct_gain(n, x, y, z, gain);
    for (int o = 0; o < oct; o++) {
        float off = o * 17.13f;
        s += a * noise3(n, x + off, y - off, z + off * 0.5f);
        norm += a; a *= gain;
        float nx = x * 1.6f - y * 1.2f, ny = x * 1.2f + y * 1.6f;   // 回転＋2倍
        x = nx; y = ny; z *= 2.f;
    }
    return s / norm * 1.4f;
}

float turb3(const fc_noise *n, float x, float y, float z, int oct, float gain) {
    float s = 0, a = 1, norm = 0;
    if (fc_g_fluct > 0) gain = fluct_gain(n, x, y, z, gain);
    for (int o = 0; o < oct; o++) {
        float off = o * 31.7f;
        s += a * fabsf(noise3(n, x + off, y + off, z));
        norm += a; a *= gain;
        float nx = x * 1.6f - y * 1.2f, ny = x * 1.2f + y * 1.6f;
        x = nx; y = ny; z *= 2.f;
    }
    return s / norm * 1.6f;
}

float ridged3(const fc_noise *n, float x, float y, float z, int oct, float gain) {
    float s = 0, a = 1, norm = 0, w = 1;
    if (fc_g_fluct > 0) gain = fluct_gain(n, x, y, z, gain);
    for (int o = 0; o < oct; o++) {
        float off = o * 23.1f;
        float v = 1.f - fabsf(noise3(n, x + off, y - off, z));
        v = v * v * w;
        w = clampf(v * 1.8f, 0, 1);
        s += v * a; norm += a; a *= gain;
        float nx = x * 1.6f - y * 1.2f, ny = x * 1.2f + y * 1.6f;
        x = nx; y = ny; z *= 2.f;
    }
    return s / norm;
}

static inline float lhash(const fc_noise *n, int x, int y) {
    return (float)n->p[(n->p[x & 255] + y) & 511] / 255.f;
}

float vnoise2d(const fc_noise *n, float x, float y, float *dx, float *dy) {
    float fx = floorf(x), fy = floorf(y);
    int ix = (int)fx, iy = (int)fy;
    float u = x - fx, v = y - fy;
    float du = 30.f * u * u * (u * (u - 2.f) + 1.f);
    float dv = 30.f * v * v * (v * (v - 2.f) + 1.f);
    u = fade(u); v = fade(v);
    float a = lhash(n, ix, iy), b = lhash(n, ix + 1, iy), c = lhash(n, ix, iy + 1), d = lhash(n, ix + 1, iy + 1);
    float k1 = b - a, k2 = c - a, k4 = a - b - c + d;
    if (dx) *dx = du * (k1 + k4 * v);
    if (dy) *dy = dv * (k2 + k4 * u);
    return a + k1 * u + k2 * v + k4 * u * v;
}

float erosion_fbm(const fc_noise *n, float x, float y, int oct, float gain) {
    float s = 0, a = 0.5f, ddx = 0, ddy = 0, norm = 0;
    for (int o = 0; o < oct; o++) {
        float gx, gy;
        float v = vnoise2d(n, x, y, &gx, &gy);
        ddx += gx; ddy += gy;
        s += a * v / (1.f + ddx * ddx + ddy * ddy);
        norm += a * 0.6f;
        a *= gain;
        float nx = x * 1.6f - y * 1.2f, ny = x * 1.2f + y * 1.6f;
        x = nx + 3.1f; y = ny + 1.7f;
    }
    return s / norm;
}

// ---------------- 並列 ----------------
FC_THREAD_LOCAL const volatile int *fc_stop_flag = NULL;
static int g_threads = 0;
void fc_set_threads(int n) { g_threads = n; }

typedef struct {
    fc_index_fn fn;
    void *ctx;
    int n;
    volatile int next;
    const volatile int *stop;
} pf_state;

static void *pf_worker(void *arg) {
    pf_state *s = (pf_state *)arg;
    for (;;) {
        if (s->stop && *s->stop) break;
        int i = __atomic_fetch_add(&s->next, 1, __ATOMIC_RELAXED);
        if (i >= s->n) break;
        s->fn(s->ctx, i);
    }
    return NULL;
}

void fc_parallel_for(int n, fc_index_fn fn, void *ctx) {
    if (n <= 0) return;
    int t = g_threads;
    if (t <= 0) {
        long c = sysconf(_SC_NPROCESSORS_ONLN);
        t = c > 0 ? (int)c : 4;
    }
    if (t > 64) t = 64;
    if (t > n) t = n;
    pf_state s = {fn, ctx, n, 0, fc_stop_flag};
    if (t <= 1) { pf_worker(&s); return; }
    pthread_t th[64];
    for (int i = 0; i < t - 1; i++) pthread_create(&th[i], NULL, pf_worker, &s);
    pf_worker(&s);
    for (int i = 0; i < t - 1; i++) pthread_join(th[i], NULL);
}

// ---------------- キャンバス ----------------
fc_canvas *canvas_new(int w, int h) {
    fc_canvas *c = (fc_canvas *)malloc(sizeof(fc_canvas));
    c->w = w; c->h = h;
    c->px = (float *)calloc((size_t)w * h * 3, sizeof(float));
    return c;
}
void canvas_free(fc_canvas *c) { if (!c) return; free(c->px); free(c); }

void canvas_to_rgbx(const fc_canvas *c, uint32_t *out) {
    size_t n = (size_t)c->w * c->h;
    for (size_t i = 0; i < n; i++) {
        // 軽いディザ
        float d = ((float)((i * 2654435761u) >> 24 & 255) / 255.f - 0.5f) / 255.f;
        rgb col = RGB3(c->px[3 * i] + d, c->px[3 * i + 1] + d, c->px[3 * i + 2] + d);
        out[i] = pack_srgb(col);
    }
}

void canvas_vgradient(fc_canvas *c, rgb top, rgb bottom, float gamma) {
    for (int y = 0; y < c->h; y++) {
        float t = powf((float)y / (float)(c->h - 1 > 0 ? c->h - 1 : 1), gamma);
        rgb col = rgb_mix(top, bottom, t);
        for (int x = 0; x < c->w; x++) canvas_set(c, x, y, col);
    }
}

void draw_capsule(fc_canvas *c, float ax, float ay, float bx, float by, float ra, float rb,
                  rgb col, float alpha, float shade) {
    if (fc_stopped()) return;
    float rmax = fmaxf(ra, rb);
    int x0 = (int)floorf(fminf(ax, bx) - rmax - 1), x1 = (int)ceilf(fmaxf(ax, bx) + rmax + 1);
    int y0 = (int)floorf(fminf(ay, by) - rmax - 1), y1 = (int)ceilf(fmaxf(ay, by) + rmax + 1);
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
    if (x1 >= c->w) x1 = c->w - 1; if (y1 >= c->h) y1 = c->h - 1;
    float dx = bx - ax, dy = by - ay;
    float l2 = dx * dx + dy * dy;
    float len = sqrtf(l2);
    float nx = len > 0 ? -dy / len : 0, ny = len > 0 ? dx / len : 1;
    // 光は左上から：法線のうち光側を明るく
    float lsign = (nx * -0.7f + ny * -0.7f) > 0 ? 1.f : -1.f;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float px = x + 0.5f - ax, py = y + 0.5f - ay;
            float t = l2 > 0 ? (px * dx + py * dy) / l2 : 0;
            t = clampf(t, 0, 1);
            float qx = px - dx * t, qy = py - dy * t;
            float d = sqrtf(qx * qx + qy * qy);
            float r = ra + (rb - ra) * t;
            float cov = clampf(r - d + 0.5f, 0, 1);
            if (r < 0.5f) cov *= r * 2.f;
            if (cov <= 0) continue;
            rgb cc = col;
            if (shade > 0 && r > 0.8f) {
                float s = (qx * nx + qy * ny) / r * lsign;    // -1..1
                float k = 1.f + shade * (0.45f * s - 0.15f * s * s);
                cc = rgb_scale(col, k);
            }
            canvas_blend(c, x, y, cc, cov * alpha);
        }
    }
}

void draw_ellipse(fc_canvas *c, float cx, float cy, float rx, float ry, float rot, rgb col, float alpha, float light) {
    if (fc_stopped()) return;
    float rm = fmaxf(rx, ry) + 1.5f;
    int x0 = (int)floorf(cx - rm), x1 = (int)ceilf(cx + rm);
    int y0 = (int)floorf(cy - rm), y1 = (int)ceilf(cy + rm);
    if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
    if (x1 >= c->w) x1 = c->w - 1; if (y1 >= c->h) y1 = c->h - 1;
    float cs = cosf(rot), sn = sinf(rot);
    float rmin = fminf(rx, ry);
    if (rx < 0.3f || ry < 0.3f) {
        // 極小は点として
        canvas_blend(c, (int)cx, (int)cy, col, alpha * fmaxf(rx, ry) * 2.f);
        return;
    }
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float px = x + 0.5f - cx, py = y + 0.5f - cy;
            float u = (px * cs + py * sn) / rx, v = (-px * sn + py * cs) / ry;
            float q = sqrtf(u * u + v * v);
            float edge = (1.f - q) * rmin;
            float cov = clampf(edge + 0.5f, 0, 1);
            if (cov <= 0) continue;
            rgb cc = col;
            if (light > 0) {
                float l = 1.f + light * (-0.35f * (u * 0.7f + v * 0.7f) - 0.25f * q * q);
                cc = rgb_scale(col, l);
            }
            canvas_blend(c, x, y, cc, cov * alpha);
        }
    }
}

typedef struct { float x; int dir; } xing;
static int cmp_x(const void *a, const void *b) {
    float fa = ((const xing *)a)->x, fb = ((const xing *)b)->x;
    return fa < fb ? -1 : (fa > fb ? 1 : 0);
}

void fill_polygon(fc_canvas *c, const float *xy, int n, rgb col, float alpha, fc_shader_fn shader, void *sctx) {
    if (n < 3 || fc_stopped()) return;
    float ymin = 1e30f, ymax = -1e30f, xmin = 1e30f, xmax = -1e30f;
    for (int i = 0; i < n; i++) {
        ymin = fminf(ymin, xy[2 * i + 1]); ymax = fmaxf(ymax, xy[2 * i + 1]);
        xmin = fminf(xmin, xy[2 * i]); xmax = fmaxf(xmax, xy[2 * i]);
    }
    int y0 = (int)floorf(ymin), y1 = (int)ceilf(ymax);
    if (y0 < 0) y0 = 0; if (y1 > c->h - 1) y1 = c->h - 1;
    int bx0 = (int)floorf(xmin); if (bx0 < 0) bx0 = 0;
    int bx1 = (int)ceilf(xmax); if (bx1 > c->w - 1) bx1 = c->w - 1;
    if (bx1 < bx0 || y1 < y0) return;
    int rw = bx1 - bx0 + 1;
    float *cov = (float *)calloc((size_t)rw, sizeof(float));
    xing *xs = (xing *)malloc(sizeof(xing) * (size_t)n);
    const int SS = 4;
    for (int y = y0; y <= y1; y++) {
        memset(cov, 0, sizeof(float) * (size_t)rw);
        int any = 0;
        for (int s = 0; s < SS; s++) {
            float sy = y + (s + 0.5f) / SS;
            int nx = 0;
            for (int i = 0; i < n; i++) {
                float ax = xy[2 * i], ay = xy[2 * i + 1];
                float bx = xy[2 * ((i + 1) % n)], by = xy[2 * ((i + 1) % n) + 1];
                if ((ay <= sy && by > sy) || (by <= sy && ay > sy)) {
                    float t = (sy - ay) / (by - ay);
                    xs[nx].x = ax + (bx - ax) * t;
                    xs[nx].dir = 1;
                    nx++;
                }
            }
            if (nx < 2) continue;
            qsort(xs, (size_t)nx, sizeof(xing), cmp_x);
            for (int k = 0; k + 1 < nx; k += 2) {
                float xa = xs[k].x - bx0, xb = xs[k + 1].x - bx0;
                if (xb <= 0 || xa >= rw) continue;
                if (xa < 0) xa = 0; if (xb > rw) xb = (float)rw;
                int ia = (int)floorf(xa), ib = (int)floorf(xb);
                if (ia == ib) { if (ia < rw) cov[ia] += (xb - xa) / SS; }
                else {
                    cov[ia] += (ia + 1 - xa) / SS;
                    for (int i = ia + 1; i < ib && i < rw; i++) cov[i] += 1.f / SS;
                    if (ib < rw) cov[ib] += (xb - ib) / SS;
                }
                any = 1;
            }
        }
        if (!any) continue;
        for (int i = 0; i < rw; i++) {
            float a = cov[i];
            if (a <= 0.001f) continue;
            if (a > 1) a = 1;
            int x = bx0 + i;
            if (shader) {
                float sa = 1.f;
                rgb cc = shader(sctx, x + 0.5f, y + 0.5f, &sa);
                canvas_blend(c, x, y, cc, a * alpha * sa);
            } else {
                canvas_blend(c, x, y, col, a * alpha);
            }
        }
    }
    free(cov);
    free(xs);
}

static void box_h(const float *src, float *dst, int w, int h, int r) {
    float inv = 1.f / (2 * r + 1);
    for (int y = 0; y < h; y++) {
        const float *s = src + (size_t)y * w * 3;
        float *d = dst + (size_t)y * w * 3;
        for (int ch = 0; ch < 3; ch++) {
            float acc = 0;
            for (int k = -r; k <= r; k++) { int xx = k < 0 ? 0 : (k >= w ? w - 1 : k); acc += s[xx * 3 + ch]; }
            for (int x = 0; x < w; x++) {
                d[x * 3 + ch] = acc * inv;
                int xo = x - r, xi = x + r + 1;
                if (xo < 0) xo = 0;
                if (xi >= w) xi = w - 1;
                acc += s[xi * 3 + ch] - s[xo * 3 + ch];
            }
        }
    }
}
static void box_v(const float *src, float *dst, int w, int h, int r) {
    float inv = 1.f / (2 * r + 1);
    for (int x = 0; x < w; x++) {
        for (int ch = 0; ch < 3; ch++) {
            float acc = 0;
            for (int k = -r; k <= r; k++) { int yy = k < 0 ? 0 : (k >= h ? h - 1 : k); acc += src[((size_t)yy * w + x) * 3 + ch]; }
            for (int y = 0; y < h; y++) {
                dst[((size_t)y * w + x) * 3 + ch] = acc * inv;
                int yo = y - r, yi = y + r + 1;
                if (yo < 0) yo = 0;
                if (yi >= h) yi = h - 1;
                acc += src[((size_t)yi * w + x) * 3 + ch] - src[((size_t)yo * w + x) * 3 + ch];
            }
        }
    }
}

void canvas_blur(fc_canvas *c, float radius) {
    int r = (int)(radius / 1.7f + 0.5f);
    if (r < 1 || fc_stopped()) return;
    float *tmp = (float *)malloc(sizeof(float) * (size_t)c->w * c->h * 3);
    for (int i = 0; i < 3; i++) {
        box_h(c->px, tmp, c->w, c->h, r);
        box_v(tmp, c->px, c->w, c->h, r);
    }
    free(tmp);
}

void canvas_bloom(fc_canvas *c, float threshold, float radius, float strength) {
    fc_canvas *b = canvas_new(c->w, c->h);
    size_t n = (size_t)c->w * c->h * 3;
    for (size_t i = 0; i < n; i++) b->px[i] = fmaxf(0.f, c->px[i] - threshold);
    canvas_blur(b, radius);
    for (size_t i = 0; i < n; i++) c->px[i] += b->px[i] * strength;
    canvas_free(b);
}

void canvas_vignette(fc_canvas *c, float amount) {
    for (int y = 0; y < c->h; y++)
        for (int x = 0; x < c->w; x++) {
            float u = (x + 0.5f) / c->w - 0.5f, v = (y + 0.5f) / c->h - 0.5f;
            float k = 1.f - amount * (u * u + v * v) * 1.6f;
            float *p = c->px + 3 * ((size_t)y * c->w + x);
            p[0] *= k; p[1] *= k; p[2] *= k;
        }
}

// ---------------- パラメータ ----------------
double P(const fc_nctx *c, const char *key, double def) {
    for (int i = 0; i < c->n; i++) if (strcmp(c->keys[i], key) == 0) return c->vals[i];
    return def;
}
rgb PAL(const fc_nctx *c, int i) {
    int np = c->npalBase > 0 ? c->npalBase : c->npal;
    if (np <= 0) return RGB3(1, 1, 1);
    i = ((i % np) + np) % np;
    return RGB3(c->pal[3 * i], c->pal[3 * i + 1], c->pal[3 * i + 2]);
}
rgb PALGRAD(const fc_nctx *c, float t) {
    int np = c->npalBase > 0 ? c->npalBase : c->npal;
    if (np < 2) return PAL(c, 0);
    float x = clampf(t, 0, 1) * (np - 1);
    int i = (int)x;
    if (i > np - 2) i = np - 2;
    return rgb_mix(PAL(c, i), PAL(c, i + 1), x - i);
}

// ---------------- 1/f ゆらぎ ----------------
void pink_init(fc_pink *p, uint64_t seed) {
    memset(p, 0, sizeof *p);
    p->r = rng_make(seed * 7919u + 17u);
    for (int i = 0; i < 16; i++) { p->rows[i] = rng_range(&p->r, -1, 1); p->sum += p->rows[i]; }
    p->n = 1;
}

float pink_next(fc_pink *p) {
    // n の末尾の 0 の数 k の行だけを更新すると、行 k は 2^k 回に1回変わる → 1/f スペクトル
    uint32_t n = p->n++;
    int k = n ? __builtin_ctz(n) : 0;
    if (k > 15) k = 15;
    p->sum -= p->rows[k];
    p->rows[k] = rng_range(&p->r, -1, 1);
    p->sum += p->rows[k];
    float white = rng_range(&p->r, -1, 1);
    return (p->sum + white) / 17.f * 2.6f;
}

// ---------------- 色のばらつき ----------------
static inline void rgb2hsv(rgb c, float *h, float *s, float *v) {
    float mx = fmaxf(c.r, fmaxf(c.g, c.b)), mn = fminf(c.r, fminf(c.g, c.b)), d = mx - mn;
    *v = mx; *s = mx > 1e-6f ? d / mx : 0;
    if (d < 1e-6f) { *h = 0; return; }
    float hh;
    if (mx == c.r) hh = (c.g - c.b) / d; else if (mx == c.g) hh = 2 + (c.b - c.r) / d; else hh = 4 + (c.r - c.g) / d;
    hh /= 6; if (hh < 0) hh += 1;
    *h = hh;
}
static inline rgb hsv2rgb(float h, float s, float v) {
    h = h - floorf(h);
    float f = h * 6; int i = (int)f; f -= i;
    float p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    switch (i % 6) {
        case 0: return RGB3(v, t, p); case 1: return RGB3(q, v, p); case 2: return RGB3(p, v, t);
        case 3: return RGB3(p, q, v); case 4: return RGB3(t, p, v); default: return RGB3(v, p, q);
    }
}
rgb rgb_vary(const fc_nctx *c, rgb col, fc_rng *r) {
    float cv = c->colorVar;
    // ユーザーが追加した色：一部の葉・花びらなどをその色に寄せる
    int extra = c->npalBase > 0 ? c->npal - c->npalBase : 0;
    if (extra > 0 && rng_f(r) < 0.45f) {
        int e = c->npalBase + rng_int(r, extra);
        float lum = (col.r + col.g + col.b) / 3.f + 0.05f;
        rgb ec = RGB3(c->pal[3 * e], c->pal[3 * e + 1], c->pal[3 * e + 2]);
        float el = (ec.r + ec.g + ec.b) / 3.f + 0.05f;
        col = rgb_mix(col, rgb_scale(ec, fminf(2.f, lum / el)), rng_range(r, 0.3f, 0.75f));   // 明るさは保つ
    }
    if (cv <= 0) return col;
    float h, s, v;
    rgb2hsv(col, &h, &s, &v);
    h += rng_range(r, -1, 1) * 0.035f * cv;
    s = clampf(s * (1 + rng_range(r, -1, 1) * 0.25f * cv), 0, 1);
    v = clampf(v * (1 + rng_range(r, -1, 1) * 0.22f * cv), 0, 1.2f);
    return hsv2rgb(h, s, v);
}
rgb PALV(const fc_nctx *c, int i, fc_rng *r) {
    rgb col = PAL(c, i);
    // 隣の色を少し混ぜて中間色を増やす
    if (c->npal > 1 && c->colorVar > 0) col = rgb_mix(col, PAL(c, i + (rng_f(r) < 0.5f ? 1 : -1)), rng_f(r) * 0.18f * c->colorVar);
    return rgb_vary(c, col, r);
}

typedef struct { const fc_nctx *c; uint32_t *out; fc_noise nz; float amt; int skyGuard; } enrichctx;
static void enrich_row(void *cp, int y) {
    enrichctx *k = (enrichctx *)cp;
    int W = k->c->w, H = k->c->h;
    float sc = 3.f / (W > H ? W : H);
    for (int x = 0; x < W; x++) {
        uint32_t p = k->out[(size_t)y * W + x];
        rgb col = RGB3((p & 255) / 255.f, ((p >> 8) & 255) / 255.f, ((p >> 16) & 255) / 255.f);
        float h, s, v;
        rgb2hsv(col, &h, &s, &v);
        if (v < 0.02f) continue;
        float n1 = fbm3(&k->nz, x * sc, y * sc, 0.5f, 4, 0.55f);
        float n2 = fbm3(&k->nz, x * sc * 1.7f, y * sc * 1.7f, 3.5f, 4, 0.55f);
        float n3 = fbm3(&k->nz, x * sc * 2.5f, y * sc * 2.5f, 7.5f, 3, 0.55f);
        h += n1 * 0.03f * k->amt;
        s = clampf(s * (1 + n2 * 0.3f * k->amt), 0, 1);
        v = clampf(v * (1 + n3 * 0.1f * k->amt), 0, 1);
        rgb o = hsv2rgb(h, s, v);
        int extra = k->c->npalBase > 0 ? k->c->npal - k->c->npalBase : 0;
        for (int e = 0; e < extra; e++) {
            // 追加した色ごとに、ゆるやかな斑（まだら）として混ぜる（明るさは元のまま）
            int idx = k->c->npalBase + e;
            float m = fbm3(&k->nz, x * sc * 1.3f + 13.f * e, y * sc * 1.3f - 9.f * e, 11.5f + e, 4, 0.55f);
            float a = smoothf(0.05f, 0.55f, m) * 0.55f;
            if (k->skyGuard) {
                // 風景：空（青が強い・白っぽい）には混ぜない
                float mx = fmaxf(o.r, fmaxf(o.g, o.b)), mn = fminf(o.r, fminf(o.g, o.b));
                float blue = smoothf(0.0f, 0.08f, o.b - fmaxf(o.r, o.g) + 0.02f);
                float pale = smoothf(0.75f, 0.92f, mn) + (1.f - smoothf(0.03f, 0.1f, mx - mn));
                a *= clampf(1.f - blue - pale, 0, 1);
            }
            if (a <= 0) continue;
            rgb ec = RGB3(k->c->pal[3 * idx], k->c->pal[3 * idx + 1], k->c->pal[3 * idx + 2]);
            float lum = (o.r + o.g + o.b) / 3.f + 0.03f, el = (ec.r + ec.g + ec.b) / 3.f + 0.03f;
            o = rgb_mix(o, rgb_scale(ec, fminf(2.5f, lum / el)), a);
        }
        k->out[(size_t)y * W + x] = pack_srgb(o);
    }
}
void color_enrich(const fc_nctx *c, uint32_t *out, int skyGuard) {
    if (c->colorVar <= 0.001f && !(c->npalBase > 0 && c->npal > c->npalBase)) return;
    enrichctx k;
    k.c = c; k.out = out; k.amt = c->colorVar; k.skyGuard = skyGuard;
    noise_init(&k.nz, c->seed + 4242);
    fc_parallel_for(c->h, enrich_row, &k);
}

typedef struct { const fc_nctx *c; const uint32_t *src; uint32_t *out; fc_noise nz; float amp; } warpctx;
static void warp_row(void *cp, int y) {
    warpctx *k = (warpctx *)cp;
    int W = k->c->w, H = k->c->h;
    float m = (float)(W < H ? W : H), sc = 2.2f / m;
    for (int x = 0; x < W; x++) {
        float dx = fbm3(&k->nz, x * sc, y * sc, 1.5f, 4, 0.5f) * k->amp * m;
        float dy = fbm3(&k->nz, x * sc + 7.3f, y * sc - 4.1f, 6.5f, 4, 0.5f) * k->amp * m;
        float sx = clampf(x + dx, 0, W - 1.001f), sy = clampf(y + dy, 0, H - 1.001f);
        int ix = (int)sx, iy = (int)sy;
        float fx = sx - ix, fy = sy - iy;
        float o[3];
        for (int ch = 0; ch < 3; ch++) {
            int sh = ch * 8;
            float a = (k->src[(size_t)iy * W + ix] >> sh) & 255, b = (k->src[(size_t)iy * W + ix + 1] >> sh) & 255;
            float c2 = (k->src[(size_t)(iy + 1) * W + ix] >> sh) & 255, d = (k->src[(size_t)(iy + 1) * W + ix + 1] >> sh) & 255;
            o[ch] = (a * (1 - fx) + b * fx) * (1 - fy) + (c2 * (1 - fx) + d * fx) * fy;
        }
        k->out[(size_t)y * W + x] = (uint32_t)(o[0] + 0.5f) | ((uint32_t)(o[1] + 0.5f) << 8) | ((uint32_t)(o[2] + 0.5f) << 16) | 0xFF000000u;
    }
}
void organic_warp(const fc_nctx *c, uint32_t *out, float amount) {
    if (amount <= 0) return;
    size_t n = (size_t)c->w * c->h;
    uint32_t *src = (uint32_t *)malloc(n * 4);
    if (!src) return;
    memcpy(src, out, n * 4);
    warpctx k;
    k.c = c; k.src = src; k.out = out; k.amp = amount;
    noise_init(&k.nz, c->seed + 808);
    float keep = fc_g_fluct; fc_g_fluct = 0;
    fc_parallel_for(c->h, warp_row, &k);
    fc_g_fluct = keep;
    free(src);
}
