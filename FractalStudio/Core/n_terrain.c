// 自然物：地形（3D・地図・山並み）
#include "fcore.h"
#include "fc_util.h"
#include "nature.h"

// ---------------- 水による侵食（液滴シミュレーション） ----------------
static void erode(float *h, int W, int H, int drops, uint32_t seed, float strength, int R) {
    int bn = 0;
    int bdx[64], bdy[64];
    float bw[64], wsum = 0;
    for (int y = -R; y <= R; y++)
        for (int x = -R; x <= R; x++) {
            float d = sqrtf((float)(x * x + y * y));
            if (d <= R) { bdx[bn] = x; bdy[bn] = y; bw[bn] = 1.f - d / R; wsum += bw[bn]; bn++; }
        }
    for (int i = 0; i < bn; i++) bw[i] /= wsum;
    fc_rng rng = rng_make(seed ^ 0xE40D);
    const float inertia = 0.05f, capF = 4.f, minCap = 0.01f, erodeR = 0.3f * strength, depR = 0.3f, evap = 0.02f, grav = 4.f;
    for (int d = 0; d < drops; d++) {
        if ((d & 1023) == 0 && fc_stopped()) break;
        float px = rng_f(&rng) * (W - 2) + 0.5f, py = rng_f(&rng) * (H - 2) + 0.5f;
        float dx = 0, dy = 0, speed = 1, water = 1, sed = 0;
        for (int life = 0; life < 40; life++) {
            int ix = (int)px, iy = (int)py;
            if (ix < 0 || iy < 0 || ix >= W - 1 || iy >= H - 1) break;
            float u = px - ix, v = py - iy;
            float a = h[iy * W + ix], b = h[iy * W + ix + 1], c = h[(iy + 1) * W + ix], e = h[(iy + 1) * W + ix + 1];
            float gx = (b - a) * (1 - v) + (e - c) * v;
            float gy = (c - a) * (1 - u) + (e - b) * u;
            float hh = a * (1 - u) * (1 - v) + b * u * (1 - v) + c * (1 - u) * v + e * u * v;
            dx = dx * inertia - gx * (1 - inertia);
            dy = dy * inertia - gy * (1 - inertia);
            float l = sqrtf(dx * dx + dy * dy);
            if (l < 1e-9f) { float an = rng_f(&rng) * 6.283f; dx = cosf(an); dy = sinf(an); l = 1; }
            dx /= l; dy /= l;
            float nx = px + dx, ny = py + dy;
            int jx = (int)nx, jy = (int)ny;
            if (jx < 0 || jy < 0 || jx >= W - 1 || jy >= H - 1) break;
            float u2 = nx - jx, v2 = ny - jy;
            float nh = h[jy * W + jx] * (1 - u2) * (1 - v2) + h[jy * W + jx + 1] * u2 * (1 - v2) +
                       h[(jy + 1) * W + jx] * (1 - u2) * v2 + h[(jy + 1) * W + jx + 1] * u2 * v2;
            float dh = nh - hh;
            float cap = fmaxf(-dh * speed * water * capF, minCap * 0.001f);
            if (sed > cap || dh > 0) {
                float amt = dh > 0 ? fminf(dh, sed) : (sed - cap) * depR;
                sed -= amt;
                h[iy * W + ix] += amt * (1 - u) * (1 - v);
                h[iy * W + ix + 1] += amt * u * (1 - v);
                h[(iy + 1) * W + ix] += amt * (1 - u) * v;
                h[(iy + 1) * W + ix + 1] += amt * u * v;
            } else {
                float amt = fminf((cap - sed) * erodeR, -dh);
                for (int k = 0; k < bn; k++) {
                    int xx = ix + bdx[k], yy = iy + bdy[k];
                    if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
                    float take = fminf(amt * bw[k], h[yy * W + xx] + 1.f);
                    h[yy * W + xx] -= take;
                    sed += take;
                }
            }
            speed = sqrtf(fmaxf(0.f, speed * speed + dh * grav));
            water *= 1 - evap;
            px = nx; py = ny;
        }
    }
}


/// 熱的侵食：隣との高低差が安息角を超えたら超過分を低い隣へ流す。
/// 崖の下に直線的なガレ場ができ、崖と斜面の折れ目がはっきりする
static void thermal(float *h, int W, int H, int iters, float maxDiff, float rate) {
    float *d = (float *)malloc(sizeof(float) * (size_t)W * H);
    if (!d) return;
    // 8近傍。4近傍だと縦横方向にすじが出る
    const int ox[8] = {1, -1, 0, 0, 1, 1, -1, -1}, oy[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    const float dl[8] = {1.f, 1.f, 1.f, 1.f, 1.41421f, 1.41421f, 1.41421f, 1.41421f};
    for (int it = 0; it < iters && !fc_stopped(); it++) {
        memset(d, 0, sizeof(float) * (size_t)W * H);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                size_t k = (size_t)y * W + x;
                float hk = h[k], tot = 0, mx = 0;
                float dif[8]; size_t idx[8]; int n = 0;
                for (int q = 0; q < 8; q++) {
                    int xx = x + ox[q], yy = y + oy[q];
                    if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
                    size_t kk = (size_t)yy * W + xx;
                    float dh = hk - h[kk];
                    float lim = maxDiff * dl[q];       // 斜め方向は距離が √2 倍
                    if (dh > lim) {
                        dif[n] = dh - lim; idx[n] = kk; tot += dif[n];
                        if (dif[n] > mx) mx = dif[n];
                        n++;
                    }
                }
                if (n == 0 || tot <= 0) continue;
                float move = rate * mx * 0.5f;      // 動かす総量
                d[k] -= move;
                for (int q = 0; q < n; q++) d[idx[q]] += move * dif[q] / tot;
            }
        for (size_t k = 0; k < (size_t)W * H; k++) h[k] += d[k];
    }
    free(d);
}

/// 稜線を立てる：ぼかした地形との差を足し戻す（アンシャープマスク）。
/// 高い所ほど強く掛け、麓は丸いままにする
static void sharpen_ridges(float *h, int W, int H, float amount) {
    if (amount <= 0.001f) return;
    size_t n = (size_t)W * H;
    float *b = (float *)malloc(sizeof(float) * n);
    float *t = (float *)malloc(sizeof(float) * n);
    if (!b || !t) { free(b); free(t); return; }
    // 半径2の分離型ぼかし
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float s = 0; int c = 0;
            for (int i = -2; i <= 2; i++) {
                int xx = x + i; if (xx < 0 || xx >= W) continue;
                s += h[(size_t)y * W + xx]; c++;
            }
            t[(size_t)y * W + x] = s / c;
        }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float s = 0; int c = 0;
            for (int i = -2; i <= 2; i++) {
                int yy = y + i; if (yy < 0 || yy >= H) continue;
                s += t[(size_t)yy * W + x]; c++;
            }
            b[(size_t)y * W + x] = s / c;
        }
    for (size_t k = 0; k < n; k++) {
        float w = clampf(h[k], 0, 1);          // 高い所ほど強く
        h[k] += (h[k] - b[k]) * amount * (0.35f + 0.65f * w * w);
    }
    free(b); free(t);
}

/// パイプモデルの水流侵食（Mei ら 2007）。格子で水量・流速・土砂を持ち、
/// 隣との水位差で流量を決める。水滴法と違って逐次依存が無いので GPU に載る
static void erode_pipe(float *h, int W, int H, int iters, float strength, uint32_t seed) {
    size_t n = (size_t)W * H;
    float *w = (float *)calloc(n, sizeof(float));
    float *sed = (float *)calloc(n, sizeof(float));
    float *s2 = (float *)calloc(n, sizeof(float));
    float *fL = (float *)calloc(n, sizeof(float)), *fR = (float *)calloc(n, sizeof(float));
    float *fT = (float *)calloc(n, sizeof(float)), *fB = (float *)calloc(n, sizeof(float));
    float *vx = (float *)calloc(n, sizeof(float)), *vy = (float *)calloc(n, sizeof(float));
    if (!w || !sed || !s2 || !fL || !fR || !fT || !fB || !vx || !vy) goto done;
    {
    const float dt = 0.06f, A = 1.f, gq = 9.81f, l = 1.f;
    const float Kr = 0.012f;                       // 雨量
    const float Ke = 0.015f;                       // 蒸発
    const float Kc = 0.03f * strength;             // 運搬能力（大きいと地面を削り切って塔が残る）
    const float Ks = 0.5f, Kd = 0.5f;              // 溶かす・積もる速さ
    const float cell = 1.f / (float)H;             // 1セルの実寸（高さは 0..1 相当）
    for (int it = 0; it < iters && !fc_stopped(); it++) {
        for (size_t k = 0; k < n; k++) w[k] += Kr * dt;
        // 流量
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                size_t k = (size_t)y * W + x;
                float hw = h[k] + w[k];
                float o = 0;
                #define FLUX(F, XX, YY) { \
                    if ((XX) < 0 || (YY) < 0 || (XX) >= W || (YY) >= H) F[k] = 0; \
                    else { size_t kk = (size_t)(YY) * W + (XX); \
                           float dh = hw - (h[kk] + w[kk]); \
                           F[k] = fmaxf(0.f, F[k] + dt * A * gq * dh / l); } \
                    o += F[k]; }
                FLUX(fL, x - 1, y) FLUX(fR, x + 1, y) FLUX(fT, x, y - 1) FLUX(fB, x, y + 1)
                #undef FLUX
                float out = o * dt;
                if (out > w[k] * l * l && out > 1e-12f) {
                    float sc = w[k] * l * l / out;
                    fL[k] *= sc; fR[k] *= sc; fT[k] *= sc; fB[k] *= sc;
                }
            }
        // 水位と流速
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                size_t k = (size_t)y * W + x;
                float in = 0;
                if (x > 0) in += fR[k - 1];
                if (x < W - 1) in += fL[k + 1];
                if (y > 0) in += fT[k - W] * 0 + fB[k - W];
                if (y < H - 1) in += fT[k + W];
                float out = fL[k] + fR[k] + fT[k] + fB[k];
                float w1 = w[k];
                w[k] = fmaxf(0.f, w1 + dt * (in - out) / (l * l));
                float wa = fmaxf(1e-6f, (w1 + w[k]) * 0.5f);
                float dxf = ((x > 0 ? fR[k - 1] : 0) - fL[k] + fR[k] - (x < W - 1 ? fL[k + 1] : 0)) * 0.5f;
                float dyf = ((y > 0 ? fB[k - W] : 0) - fT[k] + fB[k] - (y < H - 1 ? fT[k + W] : 0)) * 0.5f;
                // 水が浅いところで流速が発散しないように下限と上限を置く
                float wd = fmaxf(wa, 0.002f);
                vx[k] = clampf(dxf / (l * wd), -4.f, 4.f);
                vy[k] = clampf(dyf / (l * wd), -4.f, 4.f);
            }
        // 侵食と堆積
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                size_t k = (size_t)y * W + x;
                int xm = x > 0 ? x - 1 : x, xp = x < W - 1 ? x + 1 : x;
                int ym = y > 0 ? y - 1 : y, yp = y < H - 1 ? y + 1 : y;
                float gx = (h[(size_t)y * W + xp] - h[(size_t)y * W + xm]) / (2 * cell);
                float gy = (h[(size_t)yp * W + x] - h[(size_t)ym * W + x]) / (2 * cell);
                float slope = sqrtf(gx * gx + gy * gy);
                float tilt = slope / sqrtf(1 + slope * slope);         // sin(傾斜)
                float sp = sqrtf(vx[k] * vx[k] + vy[k] * vy[k]);
                float C = Kc * fmaxf(tilt, 0.02f) * sp * fminf(w[k] * 60.f, 1.f);
                if (C > sed[k]) {
                    float amt = fminf(Ks * (C - sed[k]), 0.004f);
                    h[k] -= amt; sed[k] += amt;
                } else {
                    float amt = Kd * (sed[k] - C);
                    h[k] += amt; sed[k] -= amt;
                }
            }
        // 土砂を流速に沿って運ぶ（半ラグランジュ移流）
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                size_t k = (size_t)y * W + x;
                float px = x - vx[k] * dt, py = y - vy[k] * dt;
                px = clampf(px, 0, (float)(W - 1.001f)); py = clampf(py, 0, (float)(H - 1.001f));
                int i0 = (int)px, j0 = (int)py;
                float u = px - i0, v = py - j0;
                int i1 = i0 < W - 1 ? i0 + 1 : i0, j1 = j0 < H - 1 ? j0 + 1 : j0;
                s2[k] = sed[(size_t)j0 * W + i0] * (1 - u) * (1 - v) + sed[(size_t)j0 * W + i1] * u * (1 - v) +
                        sed[(size_t)j1 * W + i0] * (1 - u) * v + sed[(size_t)j1 * W + i1] * u * v;
            }
        memcpy(sed, s2, sizeof(float) * n);
        for (size_t k = 0; k < n; k++) w[k] *= (1.f - Ke * dt);
    }
    // 残った土砂を置く
    for (size_t k = 0; k < n; k++) h[k] += sed[k];
    }
done:
    free(w); free(sed); free(s2); free(fL); free(fR); free(fT); free(fB); free(vx); free(vy);
    (void)seed;
}

/// 百分位で正規化する。最小・最大だと1点の外れ値で全体が潰れるため

/// 樹冠の場。セルごとに半球を置き、最も手前の球の高さ・中心からのずれ・個体番号を返す。
/// fbm だと紐状になるので、球を散りばめて丸い木の塊を作る
static float crown_field(float x, float z, float cs, uint32_t salt,
                         float *ox_, float *oz_, float *cid) {
    int gx = (int)floorf(x / cs), gz = (int)floorf(z / cs);
    float best = 0, bx = 0, bz = 0, bid = 0;
    for (int oz = -1; oz <= 1; oz++)
        for (int ox = -1; ox <= 1; ox++) {
            int ix = gx + ox, iz = gz + oz;
            float cx = (ix + 0.16f + 0.68f * hash2i(ix, iz, salt + 1)) * cs;
            float cz = (iz + 0.16f + 0.68f * hash2i(ix, iz, salt + 2)) * cs;
            float r = cs * (0.40f + 0.32f * hash2i(ix, iz, salt + 3));
            float dx = (x - cx) / r, dz = (z - cz) / r;
            float d2 = dx * dx + dz * dz;
            if (d2 < 1.f) {
                float v = sqrtf(1.f - d2);
                if (v > best) { best = v; bx = dx; bz = dz; bid = hash2i(ix, iz, salt + 4); }
            }
        }
    *ox_ = bx; *oz_ = bz; *cid = bid;
    return best;
}

/// 紅葉の色。u=0 で残る緑、1 で深紅
static rgb autumn_color(float u, rgb g, rgb y, rgb o, rgb r) {
    if (u < 0.34f) return rgb_mix(g, y, u / 0.34f);
    if (u < 0.67f) return rgb_mix(y, o, (u - 0.34f) / 0.33f);
    return rgb_mix(o, r, (u - 0.67f) / 0.33f);
}

/// パレットの i 番目。プリセットに枠が無ければ def を返す（古い配色を壊さない）
static rgb PALD(const fc_nctx *c, int i, rgb def) {
    int np = c->npalBase > 0 ? c->npalBase : c->npal;
    return (np > 0 && i < np) ? PAL(c, i) : def;
}

/// 点在する巨岩の場。セルごとに1個置き、中心からの距離で膨らみを返す（0..1）
static float boulder_field(float x, float z, float cs, float prob, uint32_t salt, float *rad) {
    int gx = (int)floorf(x / cs), gz = (int)floorf(z / cs);
    float best = 0; float br = 0;
    for (int oz = -1; oz <= 1; oz++)
        for (int ox = -1; ox <= 1; ox++) {
            int ix = gx + ox, iz = gz + oz;
            if (hash2i(ix, iz, salt) > prob) continue;
            float cx = (ix + 0.15f + 0.7f * hash2i(ix, iz, salt + 1)) * cs;
            float cz = (iz + 0.15f + 0.7f * hash2i(ix, iz, salt + 2)) * cs;
            float r = cs * (0.10f + 0.22f * hash2i(ix, iz, salt + 3));
            float dx = x - cx, dz = z - cz;
            float d = sqrtf(dx * dx + dz * dz) / r;
            if (d < 1) {
                float v = sqrtf(1.f - d * d);          // 半球
                if (v > best) { best = v; br = r; }
            }
        }
    if (rad) *rad = br;
    return best;
}

/// qsort 用の比較。ネスト関数は GCC 拡張で clang が通さないのでファイル先頭に置く
static int cmp_float(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static void normalize_pct(float *h, size_t n, float lo, float hi) {
    size_t step = n / 60000 + 1, m = 0;
    float *sm = (float *)malloc(sizeof(float) * (n / step + 2));
    if (!sm) return;
    for (size_t i = 0; i < n; i += step) sm[m++] = h[i];
    if (m == 0) { free(sm); return; }
    qsort(sm, m, sizeof(float), cmp_float);
    float a = sm[(size_t)(lo * (m - 1))], b = sm[(size_t)(hi * (m - 1))];
    free(sm);
    float sc = b > a ? 1.f / (b - a) : 1.f;
    for (size_t i = 0; i < n; i++) h[i] = clampf((h[i] - a) * sc, 0.f, 1.f);
}

static void normalize01(float *h, size_t n, float *mn, float *mx) {
    float a = 1e30f, b = -1e30f;
    for (size_t i = 0; i < n; i++) { if (h[i] < a) a = h[i]; if (h[i] > b) b = h[i]; }
    float s = b > a ? 1.f / (b - a) : 1.f;
    for (size_t i = 0; i < n; i++) h[i] = (h[i] - a) * s;
    if (mn) *mn = a;
    if (mx) *mx = b;
}

typedef struct {
    const fc_nctx *c;
    fc_noise *nz;
    float *h;
    int gw, gh;
    float freq, gain, warp;
    int oct, mode;
    float volX, volZ, volR;
    float massif, ridgeSharp;
    float valleyFlat, strataStep, glacial, valleyDepth;
} tgen;

static float terrace(float v, float k) {
    float s = v * k, fl = floorf(s);
    return (fl + smoothf(0.25f, 0.75f, s - fl)) / k;
}

static float crater_field(const fc_noise *nz, float x, float z, float cs, float prob, uint32_t salt) {
    int gx = (int)floorf(x / cs), gz = (int)floorf(z / cs);
    float s = 0;
    for (int oz = -1; oz <= 1; oz++)
        for (int ox = -1; ox <= 1; ox++) {
            int ix = gx + ox, iz = gz + oz;
            if (hash2i(ix, iz, salt) > prob) continue;
            float cx = (ix + 0.2f + 0.6f * hash2i(ix, iz, salt + 1)) * cs;
            float cz = (iz + 0.2f + 0.6f * hash2i(ix, iz, salt + 2)) * cs;
            float r = cs * (0.12f + 0.3f * hash2i(ix, iz, salt + 3));
            float d = sqrtf((x - cx) * (x - cx) + (z - cz) * (z - cz)) / r;
            float k = r / cs;
            if (d < 1) s += (d * d - 0.8f) * 0.5f * k;
            else if (d < 1.7f) { float q = 1 - (d - 1) / 0.7f; s += 0.18f * q * q * k; }
        }
    (void)nz;
    return s;
}

static void tgen_row(void *ctxp, int j) {
    tgen *g = (tgen *)ctxp;
    const fc_noise *nz = g->nz;
    for (int i = 0; i < g->gw; i++) {
        float x = (i + 0.5f) / g->gh * 2.f - (float)g->gw / g->gh;
        float z = (j + 0.5f) / g->gh * 2.f - 1.f;
        float fx = x * g->freq, fz = z * g->freq;
        float wx = fbm3(nz, fx * 0.5f + 5.2f, fz * 0.5f, 1.3f, 4, 0.5f) * g->warp;
        float wz = fbm3(nz, fx * 0.5f, fz * 0.5f + 9.7f, 2.1f, 4, 0.5f) * g->warp;
        float ux = fx + wx, uz = fz + wz;
        float hgt;
        switch (g->mode) {
            case 1: {  // アルプス型：山塊 × 稜線（冪乗で谷を落とす）＋麓の丸み
                // どこに山塊があるか（低周波）。これで主峰と広い谷ができる
                // 山塊のまとまり。0 なら掛けない（従来どおり一様な山脈）。
                // 強く掛けすぎると視野より大きい地形になり「一枚の斜面」に見えてしまう
                float M = 1.f;
                if (g->massif > 0.001f) {
                    float m = fbm3(nz, ux * 0.40f, uz * 0.40f, 1.7f, 3, 0.5f);
                    M = 1.f - g->massif * (1.f - smoothf(-0.55f, 0.45f, m));
                }
                // 稜線。そのままだと平均 0.57 で瘤だらけなので冪乗で谷を落とす
                float r = ridged3(nz, ux * 0.8f, uz * 0.8f, 0.4f, g->oct, g->gain);
                r = powf(r, 1.f + g->ridgeSharp * 1.2f);
                float e = (erosion_fbm(nz, ux * 1.3f, uz * 1.3f, g->oct, g->gain) - 0.13f) / 1.16f;
                float base = r * M;
                hgt = base * 0.78f + clampf(e, 0, 1) * 0.30f * (1.f - base * 0.4f);
                break;
            }
            case 2: {  // メサ：台地が生き残る範囲を決め、外は盆地まで一気に落とす
                float e = erosion_fbm(nz, ux * 0.9f, uz * 0.9f, g->oct, g->gain);
                float en = clampf((e - 0.13f) / 1.16f, 0, 1);
                // 生き残りマスク。遷移を狭くすると垂直な崖になり、小島が孤立したビュートになる
                float mk = fbm3(nz, ux * 0.5f, uz * 0.5f, 4.1f, 4, 0.5f);
                float a = mk + (en - 0.5f) * 0.22f;
                float surv = smoothf(-0.015f, 0.045f, a);
                float top = 0.88f + en * 0.10f;      // 台地面
                float basin = 0.10f + en * 0.16f;    // 盆地の床
                hgt = mixf(basin, top, surv);
                // 台地の肩（硬い帽岩の下の弱い層が崩れた段）
                hgt = fmaxf(hgt, mixf(basin, basin + 0.24f, smoothf(-0.11f, -0.02f, a)));
                break;
            }
            case 3: {  // 成層火山
                float dx = x - g->volX, dz = z - g->volZ;
                float r = sqrtf(dx * dx + dz * dz) / g->volR;
                float cone = expf(-r * r * 1.1f) * 0.75f + powf(fmaxf(0, 1 - r), 2.f) * 0.35f;
                float crater = 0.11f;
                if (r < crater) cone -= (crater - r) * 3.2f;
                float e = erosion_fbm(nz, ux * 1.5f, uz * 1.5f, g->oct, g->gain);
                float gully = ridged3(nz, atan2f(dz, dx) * 3.f, r * 3.f, 0.7f, 3, 0.5f);
                hgt = cone * (1.f + 0.06f * gully) + e * 0.12f;
                break;
            }
            case 4: {  // 砂丘
                float wv = fbm3(nz, fx * 0.4f, fz * 0.4f, 3.3f, 3, 0.5f);
                float d = fractf_((x * 0.3f + z) * g->freq * 1.6f + wv * 1.8f);
                float saw = d < 0.78f ? d / 0.78f : (1 - d) / 0.22f;
                saw = saw * saw * (3 - 2 * saw);
                float big = fbm3(nz, fx * 0.25f, fz * 0.25f, 7.f, 3, 0.5f);
                hgt = saw * (0.45f + 0.25f * big) + big * 0.35f + fbm3(nz, fx * 6, fz * 6, 1.f, 3, 0.5f) * 0.01f;
                break;
            }
            case 5: {  // 峡谷：台地から谷を彫る（掛け算だと漏斗になって垂直な崖が出ない）
                float e = erosion_fbm(nz, ux, uz, g->oct, g->gain);
                float en = clampf((e - 0.13f) / 1.16f, 0, 1);
                float plat = 0.88f + en * 0.12f;
                // 谷の網。本流は深く狭く、支流は浅く広い
                float d = 0;
                { float r = fabsf(fbm3(nz, fx * 0.30f + 3.f, fz * 0.30f, 0.2f, 4, 0.55f));
                  d = fmaxf(d, 1.f - smoothf(0.f, 0.075f, r)); }
                { float r = fabsf(fbm3(nz, fx * 0.72f + 7.f, fz * 0.72f, 1.3f, 4, 0.55f));
                  d = fmaxf(d, (1.f - smoothf(0.f, 0.055f, r)) * 0.62f); }
                { float r = fabsf(fbm3(nz, fx * 1.60f + 11.f, fz * 1.60f, 2.7f, 3, 0.55f));
                  d = fmaxf(d, (1.f - smoothf(0.f, 0.040f, r)) * 0.33f); }
                float vd = g->valleyDepth;
                hgt = plat - d * vd;
                // 平らな谷底（氾濫原）。峡谷では 0、緑の渓谷では大きくする
                if (g->valleyFlat > 0.001f)
                    hgt = fmaxf(hgt, plat - vd + g->valleyFlat * vd * 0.16f);
                // 絶対高度で段を切る。どの崖でも同じ高さに棚が並ぶ＝地層
                if (g->strataStep > 0.001f)
                    hgt = mixf(hgt, terrace(hgt, 9.f), g->strataStep);
                break;
            }
            case 6: {  // 海の波
                float s = g->freq;
                float h = 0;
                float dirs[6][3] = {{1, 0.3f, 1}, {0.8f, -0.6f, 1.7f}, {-0.3f, 1, 2.9f}, {0.6f, 0.9f, 4.3f}, {1, -0.2f, 6.1f}, {-0.7f, 0.5f, 8.7f}};
                for (int k = 0; k < 6; k++) {
                    float ph = (x * dirs[k][0] + z * dirs[k][1]) * s * dirs[k][2] * 3.f + k * 1.7f;
                    float a = 1.f / dirs[k][2];
                    h += a * (1.f - fabsf(sinf(ph))) ;  // とがった波頭
                }
                h += fbm3(nz, ux * 4, uz * 4, 2.f, 4, 0.5f) * 0.25f;
                hgt = h;
                break;
            }
            case 7: {  // クレーター
                float e = fbm3(nz, ux, uz, 0.4f, g->oct, g->gain) * 0.25f;
                e += crater_field(nz, x * g->freq, z * g->freq, 1.2f, 0.6f, 11u) * 0.6f;
                e += crater_field(nz, x * g->freq, z * g->freq, 0.45f, 0.5f, 23u) * 0.35f;
                e += crater_field(nz, x * g->freq, z * g->freq, 0.15f, 0.5f, 37u) * 0.15f;
                hgt = e;
                break;
            }
            default: {  // 丘陵・山地：山塊 × 稜線を弱めに効かせ、丸い麓を残す
                float M = 1.f;
                if (g->massif > 0.001f) {
                    float m = fbm3(nz, ux * 0.45f, uz * 0.45f, 1.7f, 3, 0.5f);
                    M = 1.f - g->massif * (1.f - smoothf(-0.55f, 0.50f, m));
                }
                float e = (erosion_fbm(nz, ux, uz, g->oct, g->gain) - 0.13f) / 1.16f;
                float r = ridged3(nz, ux * 0.6f, uz * 0.6f, 0.9f, 4, 0.5f);
                r = powf(r, 1.f + g->ridgeSharp * 0.8f);
                hgt = (clampf(e, 0, 1) * 0.78f + r * 0.22f) * M;
                break;
            }
        }
        g->h[(size_t)j * g->gw + i] = hgt;
    }
}

/// 地形用の空（グラデーション＋太陽＋雲）
typedef struct {
    float top[3], hor[3], sun[3], L[3];
    float clouds, cloudScale;
    fc_noise *nz;
    float glow;
} skyctx;

static void terrain_sky(void *cp, const float rd[3], float out[3]) {
    skyctx *s = (skyctx *)cp;
    float y = rd[1];
    float t = powf(clampf(y * 2.2f, 0, 1), 0.62f);   // 画面の上端で天頂色（濃い青）に届くように
    for (int k = 0; k < 3; k++) out[k] = s->hor[k] + (s->top[k] - s->hor[k]) * t;
    if (y < 0) for (int k = 0; k < 3; k++) out[k] = s->hor[k] * (1.f + y * 0.3f);
    float d = rd[0] * s->L[0] + rd[1] * s->L[1] + rd[2] * s->L[2];
    if (d > 0) {
        float g = powf(d, 6.f) * 0.12f * s->glow + powf(d, 80.f) * 0.6f * s->glow;
        if (d > 0.9995f) g += 12.f;
        for (int k = 0; k < 3; k++) out[k] += s->sun[k] * g;
    }
    if (s->clouds > 0 && y > 0.02f) {
        float px = rd[0] / y * s->cloudScale, pz = rd[2] / y * s->cloudScale;
        float n = fbm3(s->nz, px, pz, 3.3f, 5, 0.5f) * 0.5f + 0.5f;
        float n2 = fbm3(s->nz, px * 3.1f, pz * 3.1f, 7.7f, 4, 0.55f) * 0.5f + 0.5f;
        n = n * 0.72f + n2 * 0.28f;                       // 輪郭にもこもこした凹凸
        float a = smoothf(1.f - s->clouds, 1.f - s->clouds + 0.13f, n) * smoothf(0.02f, 0.16f, y);
        float lit = 0.72f + 0.38f * smoothf(1.f - s->clouds + 0.02f, 1.f - s->clouds + 0.3f, n);   // 厚い所ほど白く
        float cc[3];
        for (int k = 0; k < 3; k++) cc[k] = (0.95f * lit) * (0.62f + 0.3f * s->sun[k]) + s->top[k] * 0.12f * (1.1f - lit);
        for (int k = 0; k < 3; k++) out[k] = out[k] * (1 - a) + cc[k] * a;
    }
}

typedef struct { const fc_hf_params *p; int W, H; uint32_t *out; } hfjob;
static void hf_row(void *cp, int y) {
    hfjob *j = (hfjob *)cp;
    fc_hf_render_rows(j->p, j->W, j->H, y, y + 1, j->out + (size_t)y * j->W);
}

static void lookat(fc_hf_params *p, float px, float py, float pz, float tx, float ty, float tz, float fov) {
    float f[3] = {tx - px, ty - py, tz - pz};
    float l = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    for (int i = 0; i < 3; i++) f[i] /= l;
    float r[3] = {-f[2], 0, f[0]};
    l = sqrtf(r[0] * r[0] + r[2] * r[2]);
    r[0] /= l; r[2] /= l;
    float u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
    p->camPos[0] = px; p->camPos[1] = py; p->camPos[2] = pz;
    memcpy(p->camFwd, f, sizeof f);
    memcpy(p->camRight, r, sizeof r);
    memcpy(p->camUp, u, sizeof u);
    p->tanHalf = tanf(fov * (float)M_PI / 360.f);
}

static void set3(float *d, rgb c) { d[0] = c.r; d[1] = c.g; d[2] = c.b; }

int nature_terrain3d(const fc_nctx *c, uint32_t *out) {
    int mode = c->mode;
    int W = c->w, Hh = c->h;
    int gh = (int)clampf(fmaxf(W, Hh) * (float)P(c, "gridScale", 1.5), 320, 1700);
    int gw = (int)(gh * 1.6f);
    size_t n = (size_t)gw * gh;
    fc_noise nz;
    noise_init(&nz, c->seed);
    float D = (float)P(c, "dimension", 2.2);
    float gain = powf(2.f, -(3.f - D));    // H = 3 - D
    tgen g = {c, &nz, (float *)malloc(sizeof(float) * n), gw, gh,
              (float)(2.4 / P(c, "scale", 1.0)), gain, (float)P(c, "warp", 0.35),
              (int)P(c, "detail", 8), mode, 0.f, -0.25f, 0.55f,
              (float)P(c, "massif", 0.0), (float)P(c, "ridgeSharp", 0.25),
              (float)P(c, "valleyFlat", 0.0), (float)P(c, "strataStep", 0.0), (float)P(c, "glacial", 0.0),
              (float)P(c, "valleyDepth", 0.84)};
    if (mode == 6) g.warp = 0.15f;
    fc_parallel_for(gh, tgen_row, &g);
    float *h = g.h;
    normalize01(h, n, NULL, NULL);
    float erosion = (float)P(c, "erosion", (mode == 0 || mode == 1 || mode == 3 || mode == 5) ? 1.0 : 0.0);
    int landMode = (mode != 6);
    // 崖の限界傾斜（度）。これを超えた所は崩れてガレ場になる
    float talusDeg = (float)P(c, "talus", 42.0);
    float hs0 = 0.22f * (float)P(c, "height", 1.0);
    // セル幅あたりの許容高低差（高さは hs0 倍されて表示されるので、その比で換算）
    float cellW = 2.f / gh;
    float maxDiff = tanf((float)(talusDeg * M_PI / 180.0)) * cellW / fmaxf(0.02f, hs0);
    int pipeModel = (int)P(c, "erosionModel", 0.0);
    int tIter = (int)P(c, "talusIter", 12);
    if (landMode && talusDeg < 89 && !CANCELLED(c)) thermal(h, gw, gh, tIter, maxDiff, 0.55f);
    if (erosion > 0 && !CANCELLED(c)) {
        if (pipeModel) {
            erode_pipe(h, gw, gh, (int)(60 * erosion), 1.f, c->seed);
        } else {
            erode(h, gw, gh, (int)(n * 0.35f * erosion), c->seed, 1.f, (int)P(c, "brush", 2));
        }
    }
    // 高さを整えてから稜線を立て、最後にもう一度崩す。
    // 正規化を先にしないと、せっかく揃えた安息角が引き伸ばされて壊れる
    normalize01(h, n, NULL, NULL);
    if (landMode && !CANCELLED(c)) sharpen_ridges(h, gw, gh, (float)P(c, "sharpen", P(c, "ridgeSharp", 0.25)));
    if (landMode && talusDeg < 89 && !CANCELLED(c)) thermal(h, gw, gh, (int)P(c, "talusIter2", 4), maxDiff, 0.55f);
    // 氷食のU字谷（フィヨルド）。水や熱の侵食で埋められないよう、最後に彫る
    float glacialAmt = (float)P(c, "glacial", 0.0);
    if (landMode && glacialAmt > 0.001f && !CANCELLED(c)) {
        float gf = (float)P(c, "glacialScale", 2.5);
        for (int j = 0; j < gh && !fc_stopped(); j++)
            for (int i = 0; i < gw; i++) {
                float x = (float)i / gh, z = (float)j / gh;
                float rv = fabsf(fbm3(&nz, x * gf + 5.f, z * gf, 4.4f, 3, 0.55f));
                float w = smoothf(0.f, 0.17f, rv);
                float U = w * w * (3.f - 2.f * w);            // 断面を U 字にする
                size_t k = (size_t)j * gw + i;
                h[k] = mixf(0.f, h[k], mixf(1.f, U, glacialAmt));
            }
    }
    // 岩肌の細かな凹凸。侵食で平らになりすぎた面に質感を戻す
    float rough = (float)P(c, "roughness", 0.5);
    if (landMode && rough > 0.001f && !CANCELLED(c)) {
        for (int j = 0; j < gh && !fc_stopped(); j++)
            for (int i = 0; i < gw; i++) {
                size_t k = (size_t)j * gw + i;
                float x = (float)i / gh, z = (float)j / gh;
                float d1 = fbm3(&nz, x * 95.f, z * 95.f, 4.3f, 3, 0.5f);
                float d2 = fbm3(&nz, x * 240.f, z * 240.f, 8.1f, 2, 0.5f);
                h[k] = clampf(h[k] + (d1 * 0.016f + d2 * 0.007f) * rough * (0.4f + 0.6f * h[k]), 0.f, 1.f);
            }
    }
    // 点在する巨岩（ツンドラなど）。地面に半球を置く
    float boulders = (float)P(c, "boulders", 0.0);
    float bScale = (float)P(c, "boulderSize", 1.0);
    if (landMode && boulders > 0.001f && !CANCELLED(c)) {
        float cs = 0.035f * bScale;
        for (int j = 0; j < gh && !fc_stopped(); j++)
            for (int i = 0; i < gw; i++) {
                float x = (float)i / gh, z = (float)j / gh;
                float r = 0;
                float b = boulder_field(x, z, cs, boulders, 77u, &r);
                if (b > 0) h[(size_t)j * gw + i] += b * r * 2.2f;
            }
    }
    // 樹木を地形そのものに起伏として加える。
    // 表面に模様を描くだけだと のっぺり するので、実体にして影とシルエットを出す
    float treeAmp = (float)P(c, "treeHeight", 0.0);
    float leafTopH = (float)P(c, "leafTop", 0.70);
    float crownCS = 0.0042f / fmaxf(0.1f, (float)P(c, "leafScale", 1.0));
    float seaH = (float)P(c, "seaLevel", 0.0);
    float rockNyH = cosf((float)(P(c, "rockSlope", 52.0) * M_PI / 180.0));
    float hsH = 0.22f * (float)P(c, "height", 1.0);
    if (landMode && treeAmp > 0.0001f && !CANCELLED(c)) {
        float csH = 2.f / gh;
        float *hb = (float *)malloc(sizeof(float) * n);
        if (hb) {
            memcpy(hb, h, sizeof(float) * n);
            for (int j = 0; j < gh && !fc_stopped(); j++)
                for (int i = 0; i < gw; i++) {
                    size_t k = (size_t)j * gw + i;
                    float hv = hb[k];
                    float rel = seaH > 0 ? (hv - seaH) / fmaxf(0.05f, 1 - seaH) : hv;
                    if (rel < 0.01f) continue;                       // 水面下には生えない
                    float fade = 1.f - smoothf(leafTopH - 0.02f, leafTopH + 0.12f, rel);
                    if (fade <= 0.01f) continue;                     // 上限高度より上は木が無い
                    float hx = (hb[j * gw + (i < gw - 1 ? i + 1 : i)] - hb[j * gw + (i > 0 ? i - 1 : i)]) * hsH / (2 * csH);
                    float hz = (hb[(j < gh - 1 ? j + 1 : j) * gw + i] - hb[(j > 0 ? j - 1 : j) * gw + i]) * hsH / (2 * csH);
                    float ny = 1.f / sqrtf(1 + hx * hx + hz * hz);
                    float veg = smoothf(rockNyH - 0.13f, rockNyH + 0.13f, ny);   // 急斜面には生えない
                    if (veg <= 0.01f) continue;
                    float x = (float)i / gh, z = (float)j / gh;
                    float bx, bz, cid;
                    float dome = crown_field(x, z, crownCS, 613u, &bx, &bz, &cid);
                    if (dome <= 0) continue;
                    // 木ごとに背の高さが違う
                    h[k] += dome * treeAmp * fade * veg * (0.65f + 0.7f * cid);
                }
            free(hb);
        }
    }
    if (CANCELLED(c)) { free(h); return 0; }
    // ----- 色（材質） -----
    float hs = 0.22f * (float)P(c, "height", 1.0);
    float sea = (float)P(c, "seaLevel", 0.0);
    float snowLine = (float)P(c, "snowLine", 0.75);
    // 雪が積もる限界傾斜（度）。これより急な面は岩のまま
    float snowNy = cosf((float)(P(c, "snowSlope", 45.0) * M_PI / 180.0));
    // これより急な斜面では植生が付かず岩が出る。森に覆われた山は大きくする
    float rockNy = cosf((float)(P(c, "rockSlope", 52.0) * M_PI / 180.0));
    int waterOn = sea > 0.001f || mode == 6;
    rgb skyTop = PAL(c, 0), skyHor = PAL(c, 1), deep = PAL(c, 2), shallow = PAL(c, 3);
    rgb low = PAL(c, 4), mid = PAL(c, 5), rock = PAL(c, 6), snow = PAL(c, 7), sunC = PAL(c, 8);
    float *col = (float *)malloc(sizeof(float) * n * 3);
    float cs = 2.f / gh;
    float mottle = (float)P(c, "mottle", 0.0);
    float tundra = (float)P(c, "tundra", 0.0);
    float pools = (float)P(c, "pools", 0.0);
    // 追加色。枠を持たない古いプリセットは既定色になる
    rgb autR  = PALD(c,  9, RGB3(0.56f, 0.16f, 0.12f));   // 紅葉：深紅 ／ ツンドラ：苔の錆色
    rgb autO  = PALD(c, 10, RGB3(0.74f, 0.37f, 0.13f));   // 紅葉：橙   ／ ツンドラ：草地
    rgb autY  = PALD(c, 11, RGB3(0.78f, 0.62f, 0.22f));   // 紅葉：黄
    rgb autG  = PALD(c, 12, RGB3(0.31f, 0.40f, 0.17f));   // 紅葉：残る緑
    rgb conif = PALD(c, 13, RGB3(0.13f, 0.24f, 0.15f));   // 常緑樹
    rgb tunMoss = autR, tunGrass = autO, tunEarth = autY;
    // 地層の色（4枠）。枠が無いプリセットは岩と低地の色から作る
    rgb strata[4];
    strata[0] = PALD(c, 14, rgb_mix(rock, RGB3(0.55f, 0.24f, 0.16f), 0.55f));
    strata[1] = PALD(c, 15, rgb_mix(rock, RGB3(0.78f, 0.50f, 0.28f), 0.55f));
    strata[2] = PALD(c, 16, rgb_mix(rock, RGB3(0.45f, 0.42f, 0.36f), 0.55f));
    strata[3] = PALD(c, 17, rgb_mix(rock, RGB3(0.86f, 0.78f, 0.62f), 0.55f));
    float strataN = (float)P(c, "strataCount", 26.0);
    float mossAmt = (float)P(c, "moss", 0.35);
    float leafDab = (float)P(c, "leafDab", 0.8);      // スポンジ叩きの強さ
    float leafTop = (float)P(c, "leafTop", 0.70);     // 紅葉の上限高度
    // 太陽の水平方向（斜面がどちらを向いているかの判定用）
    float azr = (float)(P(c, "sunAzimuth", 200) * M_PI / 180.0);
    float sunLx = sinf(azr), sunLz = -cosf(azr);
    float elr = (float)(P(c, "sunElevation", 35.0) * M_PI / 180.0);
    float sunCos = cosf(elr), sunSin = sinf(elr);
    for (int j = 0; j < gh && !fc_stopped(); j++)
        for (int i = 0; i < gw; i++) {
            size_t k = (size_t)j * gw + i;
            float hv = h[k];
            float hx = (h[j * gw + (i < gw - 1 ? i + 1 : i)] - h[j * gw + (i > 0 ? i - 1 : i)]) * hs / (2 * cs);
            float hz = (h[(j < gh - 1 ? j + 1 : j) * gw + i] - h[(j > 0 ? j - 1 : j) * gw + i]) * hs / (2 * cs);
            float ny = 1.f / sqrtf(1 + hx * hx + hz * hz);   // 法線の y 成分（平坦=1）
            // 斜面が太陽の方を向いているか（-1..1）。紅葉の進み方に使う
            float sunFace = clampf(-(hx * sunLx + hz * sunLz) * 0.6f, -1.f, 1.f);
            float x = (float)i / gh, z = (float)j / gh;
            float nn = fbm3(&nz, x * 40, z * 40, 5.5f, 3, 0.5f);         // 細かい斑
            float patch = fbm3(&nz, x * 7, z * 7, 8.5f, 4, 0.5f);         // 植生のまとまり
            rgb cc;
            float rel = sea > 0 ? (hv - sea) / fmaxf(0.05f, 1 - sea) : hv;
            if (mode == 6) {
                cc = rgb_mix(deep, shallow, clampf(hv, 0, 1));
            } else if (mode == 2 || mode == 5) {
                // 地層：絶対高度で帯に分け、帯ごとに別の色を割り当てる。
                // どの崖でも同じ高さに同じ色の棚が並ぶのが、この地形の顔になる
                float wob = fbm3(&nz, x * 2.6f, z * 2.6f, 1.7f, 2, 0.5f) * 0.10f;
                float sv = (hv + wob) * strataN;
                int li = (int)floorf(sv);
                float fi = sv - (float)li;
                // 層の厚みを不等にする（同じ色が続く層と薄い層ができる）
                float th = 0.55f + 0.45f * hash2i(li, 7, 1234u);
                float e0 = clampf(th - 0.10f, 0.02f, 0.95f);
                rgb sc0 = strata[((li % 4) + 4) % 4], sc1 = strata[(((li + 1) % 4) + 4) % 4];
                cc = rgb_mix(sc0, sc1, smoothf(e0, e0 + 0.12f, fi));
                cc = rgb_scale(cc, 0.90f + 0.20f * nn);
                // 平らな頂面は風化して明るい（帽岩）
                float flat = smoothf(0.80f, 0.95f, ny);
                cc = rgb_mix(cc, rgb_mix(strata[3], snow, 0.25f), flat * 0.45f);
                // 崖の下の崩れた裾は砂の色
                float talusC = smoothf(0.62f, 0.86f, ny) * (1.f - smoothf(0.25f, 0.55f, hv));
                cc = rgb_mix(cc, low, talusC * 0.5f);
            } else if (mode == 4 || mode == 7) {
                cc = rgb_mix(low, mid, clampf(hv * 0.8f + nn * 0.15f, 0, 1));
                cc = rgb_mix(cc, rock, (1 - smoothf(0.75f, 0.95f, ny)) * 0.6f);
            } else {
                // 植生（低地の草地 → 森 → 岩 → 雪）
                rgb veg = rgb_mix(low, mid, smoothf(-0.15f, 0.35f, patch + rel * 0.6f));
                veg = rgb_scale(veg, 0.86f + 0.3f * nn);
                if (mottle > 0.001f) {
                    // 紅葉：木立のまとまりごとに色が違うモザイク。
                    // 低周波＝林の塊、中周波＝塊の中の揺らぎ、高周波＝樹冠の明暗
                    float s1 = fbm3(&nz, x * 9.f, z * 9.f, 2.5f, 3, 0.55f);
                    float s2 = fbm3(&nz, x * 26.f, z * 26.f, 6.5f, 3, 0.55f);
                    float t = s1 * 0.72f + s2 * 0.28f;
                    t += (rel - 0.50f) * 0.38f;          // 高い所ほど色が進む
                    t += sunFace * 0.14f;                // 日の当たる斜面から色づく
                    float u = clampf(t * 1.45f + 0.48f, 0.f, 1.f); // 0=残緑 1=深紅
                    // 木立ごとに色が切り替わるよう、段を付けて輪郭を立てる
                    float q = u * 4.f;
                    u = (floorf(q) + smoothf(0.32f, 0.68f, fractf_(q))) / 4.f;
                    // 木の塊（樹冠）。球を散りばめ、1本ごとに色と陰影を与える
                    float ccs = crownCS;                  // 樹冠1つの大きさ（起伏と同じ場を使う）
                    float bx, bz, cid;
                    float dome = crown_field(x, z, ccs, 613u, &bx, &bz, &cid);
                    float u2 = clampf(u + (cid - 0.5f) * 0.42f, 0.f, 1.f);   // 木ごとに色が違う
                    rgb au = autumn_color(u2, autG, autY, autO, autR);
                    // 起伏として実体化しているときは、陰影はレイトレーサ側が付ける。
                    // ここでは木の間の落ち込み（遮蔽）と個体差だけを足す
                    float lam = clampf((bx * sunLx + bz * sunLz) * sunCos + dome * sunSin, 0.f, 1.f);
                    float gap = smoothf(0.0f, 0.42f, dome);
                    float solid = treeAmp > 0.0001f ? 0.35f : 1.f;   // 実体がある分だけ控える
                    float shade = (0.30f + 0.70f * gap) * (0.42f + 0.95f * lam);
                    au = rgb_scale(au, mixf(1.f, shade, leafDab * solid));
                    // 紅葉には上限の高度がある。それより上は色づかず暗く沈む
                    float above = smoothf(leafTop, leafTop + 0.14f, rel);
                    au = rgb_scale(rgb_mix(au, conif, above * 0.65f), 1.f - above * 0.30f);
                    // 常緑樹を塊で混ぜる（写真でも濃緑が点在する）
                    float cf = fbm3(&nz, x * 17.f, z * 17.f, 9.5f, 3, 0.5f);
                    au = rgb_mix(au, conif, smoothf(0.10f, 0.30f, cf) * 0.8f);
                    veg = rgb_mix(veg, au, mottle);
                }
                if (tundra > 0.001f) {
                    // ツンドラ：背の低い草と乾いた大地。苔の赤みは控えめに
                    float m1 = fbm3(&nz, x * 10.f, z * 10.f, 3.5f, 3, 0.55f);
                    float m2 = fbm3(&nz, x * 34.f, z * 34.f, 7.5f, 2, 0.55f);
                    float t = clampf((m1 * 0.7f + m2 * 0.3f) * 1.6f + 0.5f, 0.f, 1.f);
                    rgb mat = rgb_mix(tunEarth, tunGrass, smoothf(0.22f, 0.78f, t));
                    // 苔は低く湿った所だけ
                    float mo = smoothf(0.55f, 0.18f, hv) * smoothf(0.35f, 0.80f, t);
                    mat = rgb_mix(mat, tunMoss, clampf(mo, 0, 1) * mossAmt);
                    // 背の低い草の細かな質感（乾いた地面が透ける）
                    float g1 = fbm3(&nz, x * 230.f, z * 230.f, 2.2f, 2, 0.5f);
                    float g2 = fbm3(&nz, x * 520.f, z * 520.f, 5.2f, 2, 0.5f);
                    mat = rgb_scale(mat, 0.90f + 0.22f * (g1 * 0.6f + g2 * 0.4f));
                    veg = rgb_mix(veg, mat, tundra);
                }
                float treeLine = 0.62f;
                float rocky = smoothf(treeLine - 0.10f, treeLine + 0.14f, rel + nn * 0.08f);
                // 急斜面には植生が付かない（岩が出る）。写真の黒い岩壁はこれで出る
                rocky = fmaxf(rocky, (1.f - smoothf(rockNy - 0.13f, rockNy + 0.13f, ny)) * 0.85f);
                cc = rgb_mix(veg, rgb_scale(rock, 0.9f + 0.25f * nn), rocky);
                float steep = 1.f - smoothf(rockNy - 0.10f, rockNy + 0.15f, ny);
                // 岩壁：高さ方向の層（横縞）と割れ目で、のっぺりした縦すじに見えないようにする
                float strata = fbm3(&nz, hv * 55.f, x * 5.f + z * 5.f, 1.5f, 3, 0.5f);
                float crack = fbm3(&nz, x * 150, z * 150, 3.5f, 2, 0.5f);
                cc = rgb_mix(cc, rgb_scale(rock, 0.78f + 0.3f * nn + 0.32f * strata + 0.18f * crack), steep * 0.9f);
                // 砂浜
                if (waterOn) {
                    float beach = 1.f - smoothf(0.0f, 0.03f, hv - sea);
                    cc = rgb_mix(cc, rgb_mix(low, RGB3(0.76f, 0.7f, 0.55f), 0.7f), beach);
                }
                // 地形の曲率（正=尾根 負=谷）。巨岩・水たまり・雪の吹きだまりに使う
                float cu = 0;
                {
                    int im = i > 0 ? i - 1 : i, ip = i < gw - 1 ? i + 1 : i;
                    int jm = j > 0 ? j - 1 : j, jp = j < gh - 1 ? j + 1 : j;
                    cu = 4.f * hv - h[(size_t)j * gw + im] - h[(size_t)j * gw + ip]
                         - h[(size_t)jm * gw + i] - h[(size_t)jp * gw + i];
                    cu = clampf(cu * 55.f, -1.f, 1.f);       // 正=尾根 負=谷
                }
                if (boulders > 0.001f) {
                    // 巨岩は灰色の岩肌。地被より明るく、丸い
                    float r2 = 0;
                    float b = boulder_field(x, z, 0.035f * bScale, boulders, 77u, &r2);
                    if (b > 0.05f) cc = rgb_mix(cc, rgb_scale(rock, 0.95f + 0.2f * nn), smoothf(0.05f, 0.35f, b));
                }
                if (pools > 0.001f) {
                    // 窪みにたまった水。1セルの凹凸ではなく、広い範囲の窪地を見る
                    float cuW;
                    {
                        int d = 5;
                        int im = i > d ? i - d : 0, ip = i < gw - 1 - d ? i + d : gw - 1;
                        int jm = j > d ? j - d : 0, jp = j < gh - 1 - d ? j + d : gh - 1;
                        cuW = 4.f * hv - h[(size_t)j * gw + im] - h[(size_t)j * gw + ip]
                              - h[(size_t)jm * gw + i] - h[(size_t)jp * gw + i];
                        cuW = clampf(cuW * 12.f, -1.f, 1.f);
                    }
                    float pw = smoothf(-0.10f, -0.40f, cuW) * smoothf(0.52f, 0.22f, hv);
                    cc = rgb_mix(cc, rgb_mix(shallow, deep, 0.55f), clampf(pw, 0, 1) * pools);
                }
                float sl = snowLine + nn * 0.05f + cu * 0.10f;
                float snHeight = smoothf(sl - 0.07f, sl + 0.07f, hv);
                float snSlope = smoothf(snowNy - 0.11f, snowNy + 0.11f, ny);
                cc = rgb_mix(cc, snow, snHeight * snSlope);
            }
            rgb L = rgb_lin(cc);
            col[3 * k] = L.r; col[3 * k + 1] = L.g; col[3 * k + 2] = L.b;
        }
    int bs = 16;
    float *bm = (float *)malloc(sizeof(float) * (size_t)fc_hf_block_count(gw, gh, bs));
    fc_hf_build_blocks(gw, gh, h, bs, bm);
    float *ao = (float *)malloc(sizeof(float) * n);
    fc_hf_compute_ao(gw, gh, h, hs, (float)P(c, "ao", 0.5), ao);

    fc_hf_params p;
    memset(&p, 0, sizeof p);
    p.gw = gw; p.gh = gh; p.height = h; p.color = col; p.ao = ao; p.blockMax = bm; p.blockSize = bs;
    p.heightScale = hs; p.columns = 0;
    float el = (float)(P(c, "sunElevation", 25) * M_PI / 180), az = (float)(P(c, "sunAzimuth", 200) * M_PI / 180);
    // 方位 0 = 正面奥（逆光）、180 = 背後（順光）
    p.light[0] = sinf(az) * cosf(el); p.light[1] = sinf(el); p.light[2] = -cosf(az) * cosf(el);
    rgb sunL = rgb_scale(rgb_lin(sunC), 1.6f);
    set3(p.sunColor, sunL);
    p.ambient = (float)P(c, "ambient", 0.42); p.diffuse = 1.0f;
    p.shadowFill = (float)P(c, "shadowFill", 0.50);
    // 地層は描画側で「当たった高さ」から付ける（崖面を横縞にするため）
    if (mode == 2 || mode == 5) {
        p.strataAmt = (float)P(c, "strataColor", 0.75);
        p.strataN = strataN;
        p.strataScale = 1.f / fmaxf(1e-4f, hs);
        for (int q = 0; q < 4; q++) {
            rgb L = rgb_lin(strata[q]);
            p.strataCol[3 * q] = L.r; p.strataCol[3 * q + 1] = L.g; p.strataCol[3 * q + 2] = L.b;
        }
    } p.specular = mode == 7 ? 0.0f : 0.05f; p.shininess = 20; p.shadows = 1;
    float fog = (float)P(c, "fog", 0.25);
    p.fogDensity = 0.02f + fog * 0.42f;      // 写真に合わせて霞を弱く（遠景だけがうっすら青くなる程度）
    p.heightFog = (float)P(c, "valleyFog", 0.0) * 0.55f;
    p.heightFogFalloff = 0;
    rgb horL = rgb_lin(skyHor);
    set3(p.fogColor, rgb_mix(horL, sunL, 0.08f));
    set3(p.bgTop, rgb_lin(skyTop));
    set3(p.bgBottom, horL);
    p.waterOn = waterOn;
    p.waterLevel = mode == 6 ? 0.55f : sea;
    set3(p.waterDeep, rgb_lin(deep));
    set3(p.waterShallow, rgb_lin(shallow));
    if (mode == 6) {
        // 海：海底は平らにして水面を波の法線で描く
        for (size_t q = 0; q < n; q++) h[q] = 0.f;
        fc_hf_build_blocks(gw, gh, h, bs, bm);
        p.waterOn = 1;
        p.waterLevel = 0.5f;
        p.heightScale = hs = 0.2f;
        p.waveAmp = 0.25f * (float)P(c, "height", 1.0);
        p.waveFreq = 18.f / (float)P(c, "scale", 1.0);
    }
    p.supersample = 1;
    skyctx sk;
    memset(&sk, 0, sizeof sk);
    set3(sk.top, rgb_lin(skyTop)); set3(sk.hor, horL); set3(sk.sun, sunL);
    memcpy(sk.L, p.light, sizeof sk.L);
    sk.clouds = (float)P(c, "clouds", 0.35);
    sk.cloudScale = 1.5f;
    sk.nz = &nz;
    sk.glow = mode == 7 ? 0.f : 1.f;
    p.sky = terrain_sky;
    p.skyCtx = &sk;
    // カメラ：手前の端から奥を見る
    float camH = (float)P(c, "cameraHeight", 0.3);
    float cz = 1.05f;
    int ci = gw / 2, cj = gh - 2;
    float groundHere = h[(size_t)cj * gw + ci] * hs;
    if (waterOn) groundHere = fmaxf(groundHere, p.waterLevel * p.heightScale);
    float py = groundHere + hs * (0.10f + camH * 1.1f) + 0.012f;
    float horizon = (float)P(c, "horizon", 0.45);
    float lookY = py - (0.5f - horizon) * 1.6f - 0.15f * hs;
    if (mode == 3) lookY += hs * 0.3f;
    lookat(&p, 0.f, py, cz, 0.f, lookY, -1.0f, 50.f);
    hfjob job = {&p, W, Hh, out};
    if (!CANCELLED(c)) fc_parallel_for(Hh, hf_row, &job);
    free(h); free(col); free(bm); free(ao);
    return !CANCELLED(c);
}

// ---------------- 上空から見た地形図 ----------------
int nature_heightmap(const fc_nctx *c, uint32_t *out) {
    int W = c->w, Hh = c->h;
    size_t n = (size_t)W * Hh;
    fc_noise nz;
    noise_init(&nz, c->seed);
    float D = (float)P(c, "dimension", 2.3);
    float gain = powf(2.f, -(3.f - D));
    float fq = (float)(2.2 / P(c, "scale", 1.2));
    int oct = (int)P(c, "detail", 9);
    float sea = (float)P(c, "seaLevel", 0.45);
    float fall = (float)P(c, "falloff", 0.6);
    float relief = (float)P(c, "relief", 1.0);
    float contour = (float)P(c, "contour", 0);
    float warp = (float)P(c, "warp", 0.4);
    int mode = c->mode;
    if (mode == 2) fq *= 1.7f;
    float *h = (float *)malloc(sizeof(float) * n);
    float mwh = (float)(W < Hh ? W : Hh);
    for (int y = 0; y < Hh; y++) {
        if (CANCELLED(c)) { free(h); return 0; }
        for (int x = 0; x < W; x++) {
            float u = (x - W * 0.5f) / mwh, v = (y - Hh * 0.5f) / mwh;
            float wx = fbm3(&nz, u * fq * 0.6f + 11, v * fq * 0.6f, 0.5f, 4, 0.5f) * warp;
            float wy = fbm3(&nz, u * fq * 0.6f, v * fq * 0.6f + 23, 0.5f, 4, 0.5f) * warp;
            float e = erosion_fbm(&nz, (u + wx) * fq + 50, (v + wy) * fq + 50, oct, gain);
            float r = sqrtf(u * u + v * v);
            float m;
            switch (mode) {
                case 1: m = 0.6f - fabsf(r - 0.3f) * 7.f; m = fmaxf(m, -0.6f); if (r < 0.3f) m = fmaxf(m, 0.1f); e = e * 0.18f + m * fall; break;
                case 5: m = expf(-r * r * 14.f) * 0.9f - fmaxf(0, 0.05f - r) * 4.f; e = e * 0.35f + m * fall + (0.2f - r * 0.7f) * fall; break;
                case 2: e = e * 1.0f + (0.25f - r * 0.6f) * fall; break;
                case 3: e = e + 0.25f - r * 0.2f * fall; break;
                default: e = e + (0.45f - r * 1.6f) * fall; break;
            }
            h[(size_t)y * W + x] = e;
        }
    }
    normalize01(h, n, NULL, NULL);
    if (P(c, "erosion", 1.0) > 0) {
        erode(h, W, Hh, (int)(n * 0.25f * P(c, "erosion", 1.0)), c->seed, 1.f, 2);
        normalize01(h, n, NULL, NULL);
    }
    float k = mwh * 0.9f * relief;
    for (int y = 0; y < Hh; y++)
        for (int x = 0; x < W; x++) {
            size_t i = (size_t)y * W + x;
            float e = h[i];
            float xl = h[y * W + (x > 0 ? x - 1 : x)], xr = h[y * W + (x < W - 1 ? x + 1 : x)];
            float yu = h[(y > 0 ? y - 1 : y) * W + x], yd = h[(y < Hh - 1 ? y + 1 : y) * W + x];
            float nx = -(xr - xl) * k, ny = -(yd - yu) * k;
            float nl = sqrtf(nx * nx + ny * ny + 1);
            float lit = (nx * -0.6f + ny * -0.6f + 0.53f) / nl;      // 北西からの光
            lit = clampf(lit, -0.2f, 1.f);
            rgb col;
            if (e < sea) {
                float t = clampf(e / fmaxf(sea, 1e-3f), 0, 1);
                col = rgb_mix(PAL(c, 0), PAL(c, 1), powf(t, 3.f));
                col = rgb_scale(col, 0.92f + 0.12f * lit);
            } else {
                float t = clampf((e - sea) / fmaxf(0.05f, 1 - sea), 0, 1);
                if (mode == 4 && contour > 0) t = floorf(t * contour) / contour;
                // 色段：砂浜 → 低地 → 森林 → 高地 → 岩 → 雪
                float stops[6] = {0.0f, 0.03f, 0.22f, 0.5f, 0.72f, 0.88f};
                int idx = 0;
                while (idx < 5 && t > stops[idx + 1]) idx++;
                float f = idx < 5 ? (t - stops[idx]) / (stops[idx + 1] - stops[idx]) : 1.f;
                col = rgb_mix(PAL(c, 2 + idx), PAL(c, 3 + (idx < 5 ? idx : 4)), clampf(f, 0, 1));
                float speck = hash2i(x, y, c->seed) * 0.06f - 0.03f;
                col = rgb_scale(col, 0.62f + 0.55f * lit + speck);
                if (contour > 0) {
                    float kk = contour * 1.2f;
                    if (floorf(e * kk) != floorf(xr * kk) || floorf(e * kk) != floorf(yd * kk))
                        col = rgb_mix(col, PAL(c, 8), mode == 4 ? 0.65f : 0.3f);
                }
            }
            out[i] = pack_srgb(col);
        }
    free(h);
    return 1;
}

// ---------------- 山並みのシルエット ----------------
typedef struct { const float *ridge; int n; float baseY, amp; rgb top, bot; float W; } ridgeshade;


int nature_ridges(const fc_nctx *c, uint32_t *out) {
    int W = c->w, H = c->h;
    fc_canvas *cv = canvas_new(W, H);
    fc_rng rng = rng_make(c->seed);
    float Hh = 2.f - (float)P(c, "dimension", 1.35);
    if (Hh < 0.05f) Hh = 0.05f;
    int layers = (int)P(c, "layers", 5);
    if (layers < 1) layers = 1;
    float rough = (float)P(c, "height", 0.45);
    float haze = (float)P(c, "haze", 0.55);
    float sunH = (float)P(c, "sunHeight", 0.5);
    float sunSize = (float)P(c, "sunSize", 0.05);
    float snow = (float)P(c, "snow", 0);
    int mode = c->mode;
    rgb top = PAL(c, 0), bot = PAL(c, 1);
    canvas_vgradient(cv, top, bot, 1.4f);
    float sx = W * 0.68f, sy = H * (0.62f - 0.5f * sunH);
    float sr = sunSize * fminf(W, H);
    rgb sunc = PAL(c, 4);
    if (mode == 2) {
        for (int i = 0; i < W * H / 700; i++) {
            float x = rng_f(&rng) * W, y = rng_f(&rng) * H * 0.65f;
            float b = rng_f(&rng);
            canvas_blend(cv, (int)x, (int)y, RGB3(1, 1, 1), b * b);
        }
    }
    // 太陽の輝き
    if (sr > 0.5f) {
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                float d = sqrtf((x - sx) * (x - sx) + (y - sy) * (y - sy));
                float g = expf(-d / (sr * (mode == 2 ? 3.f : 6.f))) * (mode == 1 ? 0.15f : 0.5f);
                canvas_blend(cv, x, y, sunc, g);
            }
        draw_ellipse(cv, sx, sy, sr, sr, 0, mode == 1 ? sunc : rgb_mix(sunc, RGB3(1, 1, 1), 0.5f), 1.f, 0);
    }
    int levels = (int)P(c, "detail", 10);
    if (levels > 12) levels = 12;
    if (levels < 4) levels = 4;
    int np = (1 << levels) + 1;
    float *pts = (float *)malloc(sizeof(float) * (size_t)np);
    float *poly = (float *)malloc(sizeof(float) * (size_t)(np + 2) * 2);
    for (int L = 0; L < layers; L++) {
        float t = layers == 1 ? 1.f : (float)L / (layers - 1);
        // 中点変位（D = 2 - H）
        pts[0] = rng_range(&rng, -0.5f, 0.5f);
        pts[np - 1] = rng_range(&rng, -0.5f, 0.5f);
        float sc = 1.f, g = powf(2.f, -Hh);
        for (int step = np - 1; step > 1; step /= 2) {
            int half = step / 2;
            for (int i = half; i < np; i += step) pts[i] = (pts[i - half] + pts[i + half]) * 0.5f + rng_range(&rng, -1, 1) * sc;
            sc *= g;
        }
        float mx = 1e-6f;
        for (int i = 0; i < np; i++) if (fabsf(pts[i]) > mx) mx = fabsf(pts[i]);
        float baseY = H * (0.42f + 0.42f * t);
        float amp = H * rough * (0.16f + 0.2f * t) * (mode == 3 ? 0.4f : 1.f);
        int k = 0;
        float peak = 1e9f;
        for (int i = 0; i < np; i++) {
            float y = baseY - pts[i] / mx * amp;
            // 近景には木々の小さな凹凸
            if (t > 0.5f && mode != 3 && mode != 4) y -= fabsf(sinf(i * 0.9f + L)) * H * 0.004f * t + hash2i(i, L, c->seed) * H * 0.003f * t;
            poly[k++] = (float)i / (np - 1) * W;
            poly[k++] = y;
            if (y < peak) peak = y;
        }
        poly[k++] = (float)W; poly[k++] = (float)H + 2;
        poly[k++] = 0; poly[k++] = (float)H + 2;
        float hz = haze * (1.f - t);
        rgb lay = rgb_mix(PAL(c, 2), PAL(c, 3), t);
        lay = rgb_mix(lay, bot, clampf(hz * (mode == 1 ? 1.15f : 0.95f), 0, 0.95f));
        // 層を描く（下へ行くほど霧に溶ける）
        fill_polygon(cv, poly, np + 2, lay, 1.f, NULL, NULL);
        // 霧のグラデーション
        float mist = mode == 1 ? 0.9f : 0.55f;
        for (int y = (int)peak; y < H; y++) {
            float d = (y - (baseY - amp * 0.2f)) / (amp * 1.2f + 1);
            float a = clampf(d, 0, 1) * haze * mist * (1.f - t * 0.6f);
            if (a <= 0.003f) continue;
            for (int x = 0; x < W; x++) {
                int ix = (int)((float)x / W * (np - 1));
                float ry = baseY - pts[ix] / mx * amp;
                if (y >= ry) canvas_blend(cv, x, y, bot, a);
            }
        }
        if (snow > 0 || mode == 4) {
            fc_noise jn;
            noise_init(&jn, c->seed + 5);
            float s = fmaxf(snow, 0.35f);
            rgb sc2 = rgb_mix(PAL(c, 5), bot, hz * 0.6f);
            for (int x = 0; x < W; x++) {
                int ix = (int)((float)x / W * (np - 1));
                float ry = baseY - pts[ix] / mx * amp;
                float lim = peak + amp * 1.6f * s;
                for (int y = (int)ry; y < (int)lim && y < H; y++) {
                    float a = 1.f - (y - peak) / (amp * 1.6f * s);
                    float jag = (noise3(&jn, x * 0.08f, y * 0.25f, L) * 0.5f + 0.5f) * 0.7f;
                    canvas_blend(cv, x, y, sc2, clampf(a * 1.6f - jag, 0, 1) * 0.9f);
                }
            }
        }
    }
    free(pts);
    free(poly);
    canvas_to_rgbx(cv, out);
    canvas_free(cv);
    return 1;
}
