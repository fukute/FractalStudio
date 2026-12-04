// 自然物：雲・空（体積雲のレイマーチング、遠近法の雲層、星雲、オーロラ、霧）
#include "fcore.h"
#include "fc_util.h"
#include "nature.h"

typedef struct {
    const fc_nctx *c;
    fc_noise nz;
    int W, H, mode;
    float cov, soft, scale, stretch, warp, dens, sunH, stars, thick;
    int oct;
    rgb top, hor, lit, shadow, sun, ground, extra;   // 線形
    float L[3];
    float camPitch, tanHalf;
    uint32_t *out;
} cloudctx;

static inline float hg(float cosT, float g) {
    float g2 = g * g;
    return (1 - g2) / (4.f * (float)M_PI * powf(1 + g2 - 2 * g * cosT, 1.5f));
}

static rgb sky_bg(const cloudctx *k, float rx, float ry, float rz) {
    float y = ry;
    float t = powf(clampf(y, 0, 1), 0.45f);
    rgb c = rgb_mix(k->hor, k->top, t);
    float d = rx * k->L[0] + ry * k->L[1] + rz * k->L[2];
    if (d > 0 && k->mode != 4 && k->mode != 5) {
        float g = powf(d, 10.f) * 0.18f + powf(d, 250.f) * 1.2f;
        c = rgb_add(c, rgb_scale(k->sun, g));
        if (d > 0.99985f) c = rgb_add(c, rgb_scale(k->sun, 12.f));
    }
    return c;
}

/// 地面（遠くの丘・林のシルエットと、遠近法の畑）
static int ground_at(const cloudctx *k, float rx, float ry, float rz, rgb *out) {
    float az = atan2f(rx, -rz);
    float hill = 0.012f + 0.03f * (fbm3(&k->nz, az * 3.f, 0.5f, 9.1f, 5, 0.55f) * 0.5f + 0.5f);
    if (k->mode == 3) hill *= 0.6f;
    // 稜線の林（細かな凹凸）
    float trees = 0.004f * (fbm3(&k->nz, az * 260.f, 1.5f, 3.3f, 3, 0.6f) * 0.5f + 0.5f) * (0.5f + 0.5f * (noise3(&k->nz, az * 9.f, 2.f, 1.f) * 0.5f + 0.5f));
    float top = hill + trees;
    if (ry > top) return 0;
    float shade = 0.55f + 0.45f * clampf(k->L[1] * 2, 0, 1);
    if (ry > -0.002f) {
        // 遠くの丘：空気遠近で青くかすむ
        float inTree = ry > hill ? 1.f : 0.f;
        rgb g = rgb_mix(rgb_scale(k->ground, 0.7f - 0.25f * inTree), k->hor, 0.55f - 0.1f * inTree);
        *out = rgb_scale(g, shade);
        return 1;
    }
    float t = 1.f / -ry;
    float tx = rx * t, tz = rz * t;
    // 畑の区画（回転した格子ごとに色が少し違う）
    float ca = 0.8f, sa = 0.6f;
    float fx = (tx * ca + tz * sa) * 0.35f, fz = (-tx * sa + tz * ca) * 0.55f;
    float wobble = noise3(&k->nz, fx * 0.3f, fz * 0.3f, 7.f) * 0.3f;
    int ix = (int)floorf(fx + wobble), iz = (int)floorf(fz);
    float hsel = hash2i(ix, iz, k->c->seed + 77);
    rgb tint = hsel < 0.5f ? RGB3(1.f, 1.f, 1.f) : (hsel < 0.75f ? RGB3(1.25f, 1.15f, 0.7f) : (hsel < 0.9f ? RGB3(0.8f, 0.9f, 0.75f) : RGB3(1.2f, 0.95f, 0.75f)));
    float tex = fbm3(&k->nz, tx * 2.5f, tz * 2.5f, 4.4f, 5, 0.55f) * 0.5f + 0.5f;
    float far = clampf(t / 40.f, 0, 1);
    rgb g0 = rgb_scale(rgb_mul(k->ground, rgb_mix(tint, RGB3(1, 1, 1), far)), 0.75f + 0.5f * tex * (1 - far));
    // 区画の境（あぜ・生け垣）を暗く
    float ex = fabsf(fractf_(fx + wobble) - 0.5f), ez = fabsf(fractf_(fz) - 0.5f);
    float edge = smoothf(0.47f, 0.5f, fmaxf(ex, ez)) * (1 - far);
    g0 = rgb_scale(g0, 1.f - 0.35f * edge);
    float haze = 1.f - expf(-t / 25.f);
    rgb g = rgb_mix(g0, rgb_mix(k->ground, k->hor, 0.6f), haze * 0.85f);
    *out = rgb_scale(g, shade);
    return 1;
}

static float cloud_density(const cloudctx *k, float x, float y, float z, int lod) {
    float y0 = 1.2f, y1 = 1.2f + k->thick;
    float h = (y - y0) / (y1 - y0);
    if (h <= 0 || h >= 1) return 0;
    float fq = 1.4f / k->scale;
    float px = x * fq / k->stretch, pz = z * fq;
    // 雲の塊の分布と高さ
    float cell = fbm3(&k->nz, px * 0.45f, pz * 0.45f, 0.2f, 3, 0.5f) * 0.5f + 0.5f;
    float top = clampf((cell - (1 - k->cov) * 0.8f) * 2.2f, 0, 1);
    if (top <= 0.02f) return 0;
    float prof = smoothf(0, 0.07f, h) * (1.f - smoothf(top * 0.55f, top, h));
    if (prof <= 0) return 0;
    float wx = k->warp * noise3(&k->nz, px * 0.8f, y * fq * 0.8f, pz * 0.8f);
    float b = fbm3(&k->nz, px * 2.f + wx, y * fq * 2.2f, pz * 2.f - wx, lod ? 2 : k->oct, 0.5f) * 0.5f + 0.5f;
    float d = prof * (0.35f + 0.9f * b) - 0.5f;
    if (!lod && d > -0.1f) {
        float det = fbm3(&k->nz, px * 9.f, y * fq * 9.f, pz * 9.f, 2, 0.5f);
        d += det * 0.12f * (1.f - prof * 0.5f);
    }
    return d > 0 ? d * 4.f * k->dens : 0;
}

static rgb volumetric(const cloudctx *k, float rx, float ry, float rz, rgb bg, uint32_t pixseed) {
    if (ry < 0.015f) return bg;
    float y0 = 1.2f, y1 = 1.2f + k->thick;
    float t0 = y0 / ry, t1 = y1 / ry;
    float tmax = 70.f;
    if (t0 > tmax) return bg;
    if (t1 > tmax) t1 = tmax;
    int steps = 56;
    float dt = (t1 - t0) / steps;
    float jitter = hash2i((int)pixseed, 7, 3) ;
    float T = 1.f;
    rgb acc = RGB3(0, 0, 0);
    float cosT = rx * k->L[0] + ry * k->L[1] + rz * k->L[2];
    float phase = hg(cosT, 0.6f) * 0.7f + hg(cosT, -0.25f) * 0.3f;
    phase *= 4.f * (float)M_PI;
    for (int s = 0; s < steps && T > 0.01f; s++) {
        float t = t0 + (s + jitter) * dt;
        float x = rx * t, y = ry * t, z = rz * t;
        float d = cloud_density(k, x, y, z, 0);
        if (d <= 0) continue;
        // 光の方向へ減衰
        float od = 0;
        float ls = 0.12f * k->thick;
        for (int j = 1; j <= 5; j++) {
            float q = ls * j;
            od += cloud_density(k, x + k->L[0] * q, y + k->L[1] * q, z + k->L[2] * q, 1) * ls;
        }
        float hfrac = (y - y0) / (y1 - y0);
        float beer = expf(-od * 1.6f);
        float powder = 1.f - expf(-d * 2.f);
        float sunE = beer * (0.35f + 0.65f * powder) * phase;
        rgb amb = rgb_mix(k->shadow, k->top, 0.25f + 0.35f * hfrac);
        rgb lc = rgb_add(rgb_mul(k->lit, rgb_scale(k->sun, sunE)), rgb_scale(amb, 0.55f + 0.45f * hfrac));
        float sigma = d * dt * 1.0f;
        float a = 1.f - expf(-sigma);
        acc = rgb_add(acc, rgb_scale(lc, T * a));
        T *= 1.f - a;
    }
    // 遠方は空気に溶ける
    float fade = expf(-t0 / 45.f);
    rgb col = rgb_add(rgb_scale(bg, T), acc);
    return rgb_mix(bg, col, fade);
}

static float cirrocumulus(const cloudctx *k, float u0, float v0, float foot, float *litOut);

/// 遠近法の平らな雲層（層雲・巻雲・うろこ雲）
static rgb plane_layer(const cloudctx *k, float rx, float ry, float rz, rgb bg) {
    if (ry < 0.01f) return bg;
    float hgt = k->mode == 2 ? 8.f : (k->mode == 6 ? 6.f : 1.5f);
    float t = hgt / ry;
    float x = rx * t, z = rz * t;
    float fq = 0.25f / k->scale;
    float px = x * fq / k->stretch, pz = z * fq;
    float wx = fbm3(&k->nz, px * 0.5f, pz * 0.5f, 1.7f, 3, 0.5f) * k->warp;
    float wz = fbm3(&k->nz, px * 0.5f + 7, pz * 0.5f, 2.9f, 3, 0.5f) * k->warp;
    if (k->mode == 6) {
        // うろこ雲：画素の大きさに応じた雲片
        float cellScale = 1.1f / k->scale;                       // 雲層 1 単位あたりのセル数
        float pixAng = 2.f * k->tanHalf / k->H;
        float foot = t * pixAng / fmaxf(ry, 0.03f) * cellScale;
        float lit;
        float a = cirrocumulus(k, x * cellScale, z * cellScale, foot, &lit) * k->dens;
        float dist = expf(-t / 90.f);
        a *= smoothf(0.01f, 0.1f, ry);
        float cosT = rx * k->L[0] + ry * k->L[1] + rz * k->L[2];
        rgb cl = rgb_mix(k->shadow, k->lit, lit);
        // 太陽に近い雲は縁が光る（前方散乱）
        cl = rgb_add(cl, rgb_scale(k->sun, powf(fmaxf(0, cosT), 12.f) * 0.8f));
        cl = rgb_mix(bg, cl, 0.25f + 0.75f * dist);
        return rgb_mix(bg, cl, clampf(a, 0, 1));
    }
    float n = fbm3(&k->nz, px + wx, pz + wz, 0.5f, k->oct, 0.5f) * 0.5f + 0.5f;
    if (k->mode == 2) {
        // 巻雲（すじ雲）：風に流された細い繊維状の雲。頭の部分が濃く、尾は細く消える
        float ca = 0.85f, sa = 0.53f;
        float a0 = (px * ca + pz * sa) * k->stretch * 0.5f, b0 = -px * sa + pz * ca;
        float bend = fbm3(&k->nz, a0 * 0.18f, b0 * 0.25f, 1.3f, 3, 0.5f) * k->warp * 0.9f;
        float A = a0, B = b0 + bend + 0.25f * sinf(a0 * 0.35f + b0);
        float clump = fbm3(&k->nz, A * 0.22f, B * 0.9f, 4.1f, 4, 0.5f) * 0.5f + 0.5f;
        float m = smoothf(1.f - k->cov - 0.08f, 1.f - k->cov + 0.18f, clump);
        if (m <= 0.001f) return bg;
        float fib = fbm3(&k->nz, A * 0.5f, B * 16.f, 6.2f, 5, 0.55f) * 0.5f + 0.5f;
        float fib2 = fbm3(&k->nz, A * 1.2f, B * 40.f, 9.7f, 3, 0.5f) * 0.5f + 0.5f;
        float strands = clampf(powf(fib, 2.2f) * 1.6f + fib2 * 0.35f - 0.25f, 0, 1);
        // 鉤（かぎ）状の頭：流れの上流側の端が濃い
        float head = smoothf(0.5f, 0.85f, fbm3(&k->nz, A * 0.6f, B * 2.2f, 2.8f, 3, 0.5f) * 0.5f + 0.5f);
        float d = m * (0.55f * strands + 0.55f * head * strands + 0.12f * m);
        float dist = expf(-t / 80.f);
        float aa = clampf(d * k->dens, 0, 1) * smoothf(0.01f, 0.12f, ry) * (0.35f + 0.65f * dist);
        float cosT = rx * k->L[0] + ry * k->L[1] + rz * k->L[2];
        rgb cl = rgb_mix(k->shadow, k->lit, 0.75f + 0.25f * head);
        cl = rgb_add(cl, rgb_scale(k->sun, powf(fmaxf(0, cosT), 10.f) * 0.7f));
        return rgb_mix(bg, cl, aa);
    }
    float a = smoothf(1.f - k->cov - k->soft, 1.f - k->cov + k->soft, n) * k->dens;
    float dist = expf(-t / 80.f);
    a *= smoothf(0.01f, 0.12f, ry) * (0.3f + 0.7f * dist);
    // 太陽側の縁を明るく
    float n2 = fbm3(&k->nz, px + wx + k->L[0] * 0.05f, pz + wz - k->L[2] * 0.05f, 0.5f, 3, 0.5f) * 0.5f + 0.5f;
    float litAmt = clampf(0.6f + (n - n2) * 4.f, 0, 1);
    float cosT = rx * k->L[0] + ry * k->L[1] + rz * k->L[2];
    rgb cl = rgb_mix(k->shadow, k->lit, litAmt);
    cl = rgb_add(cl, rgb_scale(k->sun, powf(fmaxf(0, cosT), 8.f) * 0.6f * (1 - a)));
    cl = rgb_mix(cl, bg, 1.f - dist * 0.8f - 0.2f);
    return rgb_mix(bg, cl, clampf(a, 0, 1));
}


/// うろこ雲（巻積雲）：小さな白い雲片が波の列のように並ぶ。
/// u,v は雲層上の座標（セル単位）、foot は 1 画素がおおう大きさ（セル単位）
static float cirrocumulus(const cloudctx *k, float u0, float v0, float foot, float *litOut) {
    // 大きな流れでうねらせる
    float wu = fbm3(&k->nz, u0 * 0.09f, v0 * 0.09f, 1.7f, 3, 0.5f) * k->warp * 2.5f;
    float wv = fbm3(&k->nz, u0 * 0.09f + 7.3f, v0 * 0.09f, 2.9f, 3, 0.5f) * k->warp * 2.5f;
    float u = u0 + wu, v = v0 + wv;
    // 雲片が集まる範囲（まだら）
    float patch = fbm3(&k->nz, u * 0.06f, v * 0.06f, 8.1f, 4, 0.5f) * 0.5f + 0.5f;
    float mask = smoothf(1.f - k->cov - 0.12f, 1.f - k->cov + 0.12f, patch);
    *litOut = 0.8f;
    if (mask <= 0.001f) return 0;
    // 列（波）の向きを少し斜めに
    float ca = 0.94f, sa = 0.34f;
    float ru = u * ca + v * sa, rv = -u * sa + v * ca;
    float gu = ru / 1.25f, gv = rv;           // 列方向に少し長い
    int iu = (int)floorf(gu), iv = (int)floorf(gv);
    float dmin = 1e9f, bx = 0, by = 0, br = 1;
    float acc = 0;
    for (int dv = -1; dv <= 1; dv++)
        for (int du = -1; du <= 1; du++) {
            int cu = iu + du, cv = iv + dv;
            float h1 = hash2i(cu, cv, k->c->seed + 11), h2 = hash2i(cu, cv, k->c->seed + 23), h3 = hash2i(cu, cv, k->c->seed + 37);
            // 列ごとに少しずれる
            float shift = hash2i(0, cv, k->c->seed + 5) * 0.5f;
            float cx = cu + 0.5f + (h1 - 0.5f) * 0.55f + shift, cy = cv + 0.5f + (h2 - 0.5f) * 0.28f;
            float r = 0.58f + 0.22f * h3;
            // 列の中で雲片の大きさが揃う（波の山）
            r *= 0.75f + 0.35f * (0.5f + 0.5f * sinf(cv * 1.7f + hash2i(cu / 5, cv, k->c->seed) * 2.f));
            float dx = (gu - cx) * 1.05f, dy = (gv - cy) * 1.45f;
            float d = sqrtf(dx * dx + dy * dy) / r;
            if (d < dmin) { dmin = d; bx = dx / r; by = dy / r; br = r; }
            // なめらかな合成
            acc += expf(-d * d * 2.2f);
        }
    (void)br;
    // 縁の細かいちぎれ
    float det = fbm3(&k->nz, u * 2.6f, v * 2.6f, 5.5f, 3, 0.5f);
    float field = clampf(acc * 0.9f + det * 0.35f, 0, 1.4f);
    float dens = smoothf(0.3f, 1.0f, field);
    // 雲片をつなぐ薄いベール
    float veil = smoothf(0.35f, 0.9f, patch) * (0.5f + 0.5f * (fbm3(&k->nz, u * 0.5f, v * 0.5f, 3.9f, 4, 0.5f) * 0.5f + 0.5f));
    dens = fmaxf(dens, veil * 0.3f);
    // 遠くで雲片が画素より小さくなったら平均の濃さへ
    float far = smoothf(0.25f, 0.9f, foot);
    dens = mixf(dens, 0.42f, far);
    // 太陽側が明るい：雲片を半球とみなした陰影
    float lu = k->L[0] * ca - k->L[2] * sa, lv = -k->L[0] * sa - k->L[2] * ca;
    float ll = sqrtf(lu * lu + lv * lv) + 1e-4f;
    float nz = sqrtf(fmaxf(0.f, 1.f - fminf(1.f, bx * bx + by * by)));
    float lit = 0.55f + 0.45f * ((-bx * lu - by * lv) / ll * 0.6f * (1 - k->L[1]) + nz * (0.4f + 0.6f * k->L[1]));
    *litOut = mixf(clampf(lit, 0, 1), 0.8f, far);
    return dens * mask;
}

/// 星：画素格子のセルごとに星を置き、点像（PSF）で描く。明るい星には光条
static rgb starfield(const cloudctx *k, int px, int py, float density) {
    const int C = 6;
    int cx = px / C, cy = py / C;
    rgb acc = RGB3(0, 0, 0);
    for (int j = -2; j <= 2; j++)
        for (int i = -2; i <= 2; i++) {
            int gx = cx + i, gy = cy + j;
            float h = hash2i(gx, gy, k->c->seed + 101);
            if (h > 0.32f * density) continue;
            float hb = hash2i(gx, gy, k->c->seed + 202);
            float b = powf(hb, 60.f) * 10.f + powf(hb, 3.f) * 0.3f;    // べき分布の明るさ
            float sx = (gx + hash2i(gx, gy, k->c->seed + 303)) * C, sy = (gy + hash2i(gx, gy, k->c->seed + 404)) * C;
            float dx = px + 0.5f - sx, dy = py + 0.5f - sy;
            float r2 = dx * dx + dy * dy;
            float sig = 0.55f + 1.2f * sqrtf(fminf(b, 4.f));
            float I = b * expf(-r2 / (2 * sig * sig));
            I += b * 0.05f / (1.f + r2 * 0.15f);              // にじみ
            if (b > 7.f) {                                      // 回折による光条
                float sp = expf(-fabsf(dy) * 1.6f) * expf(-fabsf(dx) / (3.f * b)) + expf(-fabsf(dx) * 1.6f) * expf(-fabsf(dy) / (3.f * b));
                I += sp * 0.12f * b;
            }
            if (I < 1e-4f) continue;
            float t = hash2i(gx, gy, k->c->seed + 505);
            rgb sc = t < 0.25f ? RGB3(0.75f, 0.85f, 1.f) : (t < 0.8f ? RGB3(1.f, 0.97f, 0.92f) : RGB3(1.f, 0.78f, 0.55f));
            acc = rgb_add(acc, rgb_scale(sc, I));
        }
    return acc;
}

/// 星雲（散光星雲）：電離ガスの発光（Hα の赤・OIII の青緑）、暗黒星雲の吸収、星
static rgb nebula(const cloudctx *k, int x, int y) {
    int W = k->W, H = k->H;
    float u = ((x + 0.5f) - W * 0.5f) / H * 2.4f / k->scale, v = ((y + 0.5f) - H * 0.5f) / H * 2.4f / k->scale;
    // 渦を巻くような歪み
    float q1 = fbm3(&k->nz, u * 0.55f, v * 0.55f, 1.1f, 5, 0.5f);
    float q2 = fbm3(&k->nz, u * 0.55f + 5.2f, v * 0.55f + 1.3f, 2.2f, 5, 0.5f);
    float wu = u + k->warp * 0.75f * q1, wv = v + k->warp * 0.75f * q2;
    float r1 = fbm3(&k->nz, wu * 0.9f + 3.1f, wv * 0.9f, 4.4f, 5, 0.5f);
    float wu2 = wu + 0.35f * r1, wv2 = wv - 0.35f * r1;
    // 全体の形（中心付近に集まる雲の塊）
    float rr = sqrtf(u * u * 0.7f + v * v) ;
    float big = fbm3(&k->nz, wu * 0.45f, wv * 0.45f, 3.3f, 4, 0.5f) * 0.5f + 0.5f;
    float shape = smoothf(0.25f, 0.85f, big + 0.45f - rr * 0.38f + (k->cov - 0.45f));
    // 発光ガス：柔らかい塊 + 細い繊維
    float soft = fbm3(&k->nz, wu2 * 1.2f, wv2 * 1.2f, 6.6f, k->oct, 0.52f) * 0.5f + 0.5f;
    float fil = 1.f - fabsf(fbm3(&k->nz, wu2 * 2.2f, wv2 * 2.2f, 7.7f, k->oct, 0.5f));
    fil = powf(fil, 6.f);
    float E = shape * (0.55f * soft * soft + 0.9f * fil * (0.3f + soft));
    // 中心の電離領域ほど OIII（青緑）
    float ion = smoothf(0.95f, 0.35f, rr + 0.35f * q1 - 0.25f * soft);
    rgb em = rgb_add(rgb_scale(k->lit, E * (1.f - 0.92f * ion)), rgb_scale(k->ground, E * ion * 1.5f));
    em = rgb_add(em, rgb_scale(k->extra, powf(E, 3.f) * 0.9f * ion));      // 明るい中心部
    em = rgb_scale(em, k->dens * 1.3f);
    // 暗黒星雲（塵）による吸収と、縁の照り返し
    float dn = fbm3(&k->nz, wu2 * 1.5f + 9.f, wv2 * 1.5f, 8.8f, k->oct, 0.55f) * 0.5f + 0.5f;
    dn += 0.18f * fbm3(&k->nz, wu * 5.f, wv * 5.f, 2.f, 3, 0.5f);
    float dust = smoothf(0.52f, 0.7f, dn) * clampf(0.4f + shape, 0, 1);
    float rim = smoothf(0.46f, 0.53f, dn) * (1.f - smoothf(0.53f, 0.62f, dn));
    float A = expf(-dust * 3.5f);
    rgb col = rgb_mix(k->top, k->hor, clampf(0.5f + 0.5f * q2, 0, 1));
    // 天の川のかすかな光
    col = rgb_add(col, rgb_scale(k->sun, 0.015f * (0.5f + 0.5f * big)));
    col = rgb_scale(col, A);
    col = rgb_add(col, rgb_scale(em, A));
    col = rgb_add(col, rgb_scale(rgb_mul(k->lit, k->extra), rim * E * 0.6f));
    col = rgb_add(col, rgb_scale(rgb_mul(k->shadow, em), dust * 0.6f));     // 塵が赤茶色に光る
    // 星（塵の奥の星は暗く赤く）
    rgb st = starfield(k, x, y, 0.6f + k->stars * 0.4f);
    float At = expf(-dust * 2.5f);
    col = rgb_add(col, rgb_mul(st, RGB3(At, At * 0.9f, At * 0.8f)));
    return col;
}

static void cloud_row(void *cp, int y) {
    cloudctx *k = (cloudctx *)cp;
    if (CANCELLED(k->c)) return;
    int W = k->W, H = k->H;
    float aspect = (float)W / H;
    float cp_ = cosf(k->camPitch), sp = sinf(k->camPitch);
    for (int x = 0; x < W; x++) {
        float u = ((x + 0.5f) / W * 2 - 1) * aspect * k->tanHalf;
        float v = (1 - (y + 0.5f) / H * 2) * k->tanHalf;
        // 前方 (0,0,-1) を上に傾ける
        float dx = u, dy = v * cp_ + sp, dz = -cp_ + v * sp;
        float l = sqrtf(dx * dx + dy * dy + dz * dz);
        dx /= l; dy /= l; dz /= l;
        rgb col;
        if (k->mode == 4) {
            col = nebula(k, x, y);
        } else if (k->mode == 5) {
            // オーロラ
            col = sky_bg(k, dx, dy, dz);
            float st = hash2i(x, y, k->c->seed);
            if (st > 1 - 0.004f * k->stars) col = rgb_add(col, rgb_scale(RGB3(1, 1, 1), (st - (1 - 0.004f * k->stars)) * 150.f));
            if (dy > 0.0f) {
                float az = atan2f(dx, -dz);
                float elev = asinf(clampf(dy, -1, 1));
                // 弧状のカーテン：底辺の仰角が方位とともにうねる
                float base = 0.18f + 0.22f * (fbm3(&k->nz, az * 1.3f * k->warp, 1.7f, 0.3f, 4, 0.55f) * 0.5f + 0.5f);
                float fold = fbm3(&k->nz, az * 4.f, 3.1f, 0.7f, 3, 0.5f);
                base += fold * 0.05f;
                float rel = elev - base;
                if (rel > -0.03f) {
                    float bottom = smoothf(-0.03f, 0.01f, rel);
                    float up = expf(-fmaxf(rel, 0) * 3.5f / fmaxf(0.2f, k->dens));
                    float rays = 0.45f + 0.55f * fabsf(noise3(&k->nz, az * 60.f + fold * 6.f, elev * 1.5f, 2.f));
                    float brightBand = 0.6f + 0.4f * (fbm3(&k->nz, az * 2.f, 0.5f, 9.f, 3, 0.5f) * 0.5f + 0.5f);
                    float inten = bottom * up * rays * brightBand * k->cov * 1.6f;
                    rgb ac = rgb_mix(k->lit, k->extra, smoothf(0.08f, 0.5f, rel));
                    col = rgb_add(col, rgb_scale(ac, inten));
                }
            }
            rgb g;
            if (ground_at(k, dx, dy, dz, &g)) col = rgb_scale(k->ground, 1.f);
        } else {
            rgb bg = sky_bg(k, dx, dy, dz);
            if (k->mode == 1 || k->mode == 2 || k->mode == 6) col = plane_layer(k, dx, dy, dz, bg);
            else if (k->mode == 7) {
                col = bg;
            } else col = volumetric(k, dx, dy, dz, bg, (uint32_t)(y * W + x));
            if (k->stars > 0 && k->mode != 7) {
                float st = hash2i(x, y, k->c->seed);
                float thr = 1 - 0.003f * k->stars;
                if (st > thr && dy > 0.05f) col = rgb_add(col, rgb_scale(RGB3(1, 1, 1), (st - thr) / (1 - thr) * 0.5f));
            }
            rgb g;
            if (ground_at(k, dx, dy, dz, &g)) {
                if (k->mode == 7) g = rgb_mix(g, k->hor, 0.2f);
                col = g;
            }
            if (k->mode == 7) {
                // 霧：地表付近を白く、木々のシルエットを重ねる
                float az = atan2f(dx, -dz);
                for (int layer = 0; layer < 4; layer++) {
                    float lh = -0.12f + layer * 0.045f + 0.05f * (fbm3(&k->nz, az * (4 + layer * 2), layer * 3.f, 1.f, 4, 0.6f) * 0.5f + 0.5f);
                    float trees = 0.012f * fabsf(noise3(&k->nz, az * (60 + layer * 30), layer * 7.f, 0.5f));
                    if (dy < lh + trees) {
                        float far = (float)(3 - layer) / 3.f;
                        col = rgb_mix(rgb_scale(k->ground, 0.6f + 0.2f * layer), k->lit, far * 0.85f * k->dens + 0.1f);
                    }
                }
                float fogA = clampf((0.06f - dy) * 6.f * k->cov, 0, 1) * k->dens;
                col = rgb_mix(col, k->lit, fogA * 0.6f);
            }
        }
        // トーンマッピング（白飛びを抑える）
        col = RGB3(1.f - expf(-col.r * 1.25f), 1.f - expf(-col.g * 1.25f), 1.f - expf(-col.b * 1.25f));
        k->out[(size_t)y * W + x] = pack_srgb(rgb_srgb(col));
    }
}

int nature_clouds(const fc_nctx *c, uint32_t *out) {
    cloudctx k;
    memset(&k, 0, sizeof k);
    k.c = c;
    noise_init(&k.nz, c->seed);
    k.W = c->w; k.H = c->h; k.mode = c->mode;
    k.cov = (float)P(c, "coverage", 0.5);
    k.soft = (float)P(c, "softness", 0.12);
    k.scale = (float)P(c, "scale", 1.0);
    k.stretch = (float)P(c, "stretch", 1.0);
    k.warp = (float)P(c, "warp", 0.6);
    k.dens = (float)P(c, "density", 0.9);
    k.sunH = (float)P(c, "sunHeight", 0.3);
    k.stars = (float)P(c, "stars", 0);
    k.thick = (float)P(c, "thickness", 1.0);
    float D = (float)P(c, "dimension", 2.35);
    (void)D;
    k.oct = (int)P(c, "detail", 5);
    if (k.oct < 2) k.oct = 2;
    if (k.oct > 7) k.oct = 7;
    k.top = rgb_lin(PAL(c, 0)); k.hor = rgb_lin(PAL(c, 1));
    k.lit = rgb_lin(PAL(c, 2)); k.shadow = rgb_lin(PAL(c, 3));
    k.sun = rgb_scale(rgb_lin(PAL(c, 4)), 1.5f);
    k.ground = rgb_lin(PAL(c, 5)); k.extra = rgb_lin(PAL(c, 6));
    float el = k.sunH * 1.2f + 0.02f;
    float az = (float)(P(c, "sunAzimuth", 25) * M_PI / 180);
    k.L[0] = sinf(az) * cosf(el); k.L[1] = sinf(el); k.L[2] = -cosf(az) * cosf(el);
    k.camPitch = (float)(P(c, "cameraPitch", 12) * M_PI / 180);
    k.tanHalf = tanf(35.f * (float)M_PI / 180);
    k.out = out;
    fc_parallel_for(c->h, cloud_row, &k);
    return !CANCELLED(c);
}
