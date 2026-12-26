// 自然物：稲妻・河川・根、雪の結晶、岩石テクスチャ、ボロノイ模様、渦巻き、天体
#include "fcore.h"
#include "fc_util.h"
#include "nature.h"

// ================= 分岐（稲妻・河川・根・葉脈・菌糸・三角州・ひび） =================
typedef struct { float *pts; int n; float w; int gen; } bpath;
typedef struct {
    fc_rng rng; float gain, rough, prob, spread; int levels, maxGen;
    bpath *p; int np, cap; int budget;
    const fc_nctx *c; fc_pink pink; float fx;
} bbuild;
static inline float BF(bbuild *b) { return b->c ? FLUCT(b->c, &b->pink, &b->rng) : rng_range(&b->rng, -1, 1); }

static void bb_add(bbuild *b, float *pts, int n, float w, int gen) {
    if (b->np >= b->cap) { b->cap = b->cap ? b->cap * 2 : 256; b->p = (bpath *)realloc(b->p, sizeof(bpath) * (size_t)b->cap); }
    bpath q = {pts, n, w, gen};
    b->p[b->np++] = q;
}

static float *displace(bbuild *b, float ax, float ay, float bx, float by, int *outN) {
    int n = 2;
    float *pts = (float *)malloc(sizeof(float) * 4);
    pts[0] = ax; pts[1] = ay; pts[2] = bx; pts[3] = by;
    float disp = sqrtf((bx - ax) * (bx - ax) + (by - ay) * (by - ay)) * b->rough;
    for (int l = 0; l < b->levels; l++) {
        int nn = n * 2 - 1;
        float *np = (float *)malloc(sizeof(float) * 2 * (size_t)nn);
        for (int i = 0; i < n - 1; i++) {
            float px = pts[2 * i], py = pts[2 * i + 1], qx = pts[2 * i + 2], qy = pts[2 * i + 3];
            float dx = qx - px, dy = qy - py, len = sqrtf(dx * dx + dy * dy) + 1e-6f;
            // 1/f 有効時は変位に 1/f 系列を使い、ときどき大きく曲がる（自然の不規則さ）
            float o = (b->c && b->c->f1) ? BF(b) * 1.05f * disp * (1.f + b->fx * 0.35f * fabsf(BF(b))) : rng_gauss(&b->rng) * disp;
            np[4 * i] = px; np[4 * i + 1] = py;
            np[4 * i + 2] = (px + qx) * 0.5f - dy / len * o;
            np[4 * i + 3] = (py + qy) * 0.5f + dx / len * o;
        }
        np[2 * (nn - 1)] = pts[2 * (n - 1)]; np[2 * (nn - 1) + 1] = pts[2 * (n - 1) + 1];
        free(pts);
        pts = np; n = nn;
        disp *= b->gain;
    }
    *outN = n;
    return pts;
}

/// ang: 0=上(画面では -y)、正=右
static void bgrow(bbuild *b, float x, float y, float ang, float len, float w, int gen) {
    if (b->budget-- <= 0 || len < 2) return;
    float ex = x + sinf(ang) * len, ey = y - cosf(ang) * len;
    int n;
    float *pts = displace(b, x, y, ex, ey, &n);
    bb_add(b, pts, n, w, gen);
    if (gen >= b->maxGen) return;
    int step = n / 14 > 1 ? n / 14 : 1;
    for (int i = step; i < n - 1; i += step) {
        // 1/f 有効時は分岐の確率そのものもゆらぐ（枝が密な所と疎な所ができる）
        float pr = b->prob * (1.f + BF(b) * 0.5f * b->fx);
        if (rng_f(&b->rng) < pr) {
            float t = (float)i / n;
            float side = rng_f(&b->rng) < 0.5f ? 1.f : -1.f;
            bgrow(b, pts[2 * i], pts[2 * i + 1], ang + side * b->spread * (0.85f + 0.35f * BF(b)) * (1.f + 0.4f * b->fx * BF(b)),
                  len * (1 - t) * (0.55f + 0.2f * BF(b)) * (1.f + 0.3f * b->fx * BF(b)), w * (0.6f + 0.1f * b->fx * BF(b)), gen + 1);
        }
    }
}

static void bstroke(fc_canvas *cv, const bpath *p, float w, rgb col, float a) {
    for (int i = 0; i < p->n - 1; i++) {
        float t = (float)i / (p->n - 1);
        float ww = w * (1 - t * 0.5f);
        draw_capsule(cv, p->pts[2 * i], p->pts[2 * i + 1], p->pts[2 * i + 2], p->pts[2 * i + 3], ww, ww, col, a, 0);
    }
}

static void noise_bg(fc_canvas *cv, const fc_nctx *c, rgb a, rgb b, float fq) {
    fc_noise nz;
    noise_init(&nz, c->seed + 99);
    float m = (float)(cv->w < cv->h ? cv->w : cv->h);
    for (int y = 0; y < cv->h; y++)
        for (int x = 0; x < cv->w; x++) {
            float n = fbm3(&nz, x / m * fq, y / m * fq, 0.3f, 6, 0.55f) * 0.5f + 0.5f;
            float g = hash2i(x, y, c->seed) * 0.05f;
            canvas_set(cv, x, y, rgb_scale(rgb_mix(a, b, clampf(n, 0, 1)), 0.97f + g));
        }
}

/// 川：なめらかに蛇行する道筋をたどり、支流は鋭角で合流する（上流ほど細い）
static void river_grow(bbuild *b, const fc_noise *nz, float x, float y, float ang, float len, float w, int gen, float unit, float stopY, int split) {
    if (b->budget-- <= 0 || len < unit * 0.02f || w < 0.15f) return;
    float step = unit * 0.006f;
    int n = (int)(len / step) + 2;
    if (n > 4000) n = 4000;
    float *pts = (float *)malloc(sizeof(float) * 2 * (size_t)n);
    float h = ang, px = x, py = y;
    float seedOff = rng_f(&b->rng) * 100.f;
    int m = 0;
    for (int i = 0; i < n; i++) {
        pts[2 * m] = px; pts[2 * m + 1] = py; m++;
        float t = (float)i / n;
        // 蛇行：ゆっくり変わる向き + 元の向きへ戻ろうとする力
        float mean = noise3(nz, t * len / unit * 3.f, seedOff, gen * 1.7f) * 0.9f + noise3(nz, t * len / unit * 11.f, seedOff, 3.3f) * 0.25f;
        if (b->fx > 0) mean += BF(b) * 0.25f * b->fx;
        h += (ang + mean * 1.1f - h) * 0.12f;
        px += sinf(h) * step;
        py -= cosf(h) * step;
        if (py > stopY) break;
    }
    bb_add(b, pts, m, w, gen);
    if (gen >= b->maxGen) return;
    if (split) {
        // 三角州：途中で二股に分かれ続ける
        int at = m / 3 + rng_int(&b->rng, m / 3 + 1);
        if (at < m - 2) {
            float sx = pts[2 * at], sy = pts[2 * at + 1];
            float rem = len * (1.f - (float)at / m);
            for (int sd = -1; sd <= 1; sd += 2)
                if (rng_f(&b->rng) < b->prob + 0.25f)
                    river_grow(b, nz, sx, sy, ang + sd * b->spread * rng_range(&b->rng, 0.5f, 1.0f), rem * rng_range(&b->rng, 0.9f, 1.3f), w * 0.72f, gen + 1, unit, stopY, 1);
        }
        return;
    }
    int nb = 0;
    for (int i = m / 8; i < m - 4; i += 3) {
        if (rng_f(&b->rng) < b->prob * 0.2f * (1.f + BF(b) * 0.8f * b->fx) && nb < 10) {
            float t = (float)i / m;
            float side = ((nb + gen) & 1) ? 1.f : -1.f;    // 左右交互に合流させる
            river_grow(b, nz, pts[2 * i], pts[2 * i + 1], ang + side * b->spread * rng_range(&b->rng, 0.7f, 1.3f),
                       len * (1 - t) * rng_range(&b->rng, 0.5f, 0.85f), w * 0.58f, gen + 1, unit, stopY, 0);
            nb++;
        }
    }
}

int nature_branching(const fc_nctx *c, uint32_t *out) {
    int W = c->w, H = c->h;
    fc_canvas *cv = canvas_new(W, H);
    bbuild b;
    memset(&b, 0, sizeof b);
    b.rng = rng_make(c->seed);
    b.c = c;
    pink_init(&b.pink, c->seed + 9);
    b.fx = c->f1 ? c->fluct : 0.f;
    float Hh = 2.f - (float)P(c, "dimension", 1.45);
    if (Hh < 0.05f) Hh = 0.05f;
    b.gain = powf(2.f, -Hh);
    b.levels = (int)P(c, "detail", 7);
    b.prob = (float)P(c, "branchProb", 0.35);
    b.maxGen = (int)P(c, "generations", 3);
    b.spread = (float)(P(c, "spread", 35) * M_PI / 180);
    b.budget = 6000;
    float thick = (float)P(c, "thickness", 1), glow = (float)P(c, "glow", 0.6);
    int count = (int)P(c, "count", 1);
    if (count < 1) count = 1;
    float unit = (float)(W < H ? W : H);
    int mode = c->mode;
    switch (mode) {
        case 0: {
            // 稲妻：雲の下の空
            fc_noise nz;
            noise_init(&nz, c->seed);
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    float t = (float)y / H;
                    float n = fbm3(&nz, x / unit * 3, y / unit * 3, 0.5f, 6, 0.55f) * 0.5f + 0.5f;
                    rgb col = rgb_mix(PAL(c, 0), PAL(c, 1), t);
                    col = rgb_mix(col, PAL(c, 4), clampf(n * (1.2f - t), 0, 1) * 0.7f);
                    canvas_set(cv, x, y, col);
                }
            b.rough = 0.17f;
            for (int k = 0; k < count; k++) {
                float x = W * (k + 0.5f) / count + rng_range(&b.rng, -0.15f, 0.15f) * W / count;
                bgrow(&b, x, -H * 0.02f, 3.1416f + rng_range(&b.rng, -0.25f, 0.25f), H * rng_range(&b.rng, 0.85f, 1.05f), unit * 0.004f * thick, 0);
            }
            fc_canvas *gl = canvas_new(W, H);
            for (int i = 0; i < b.np; i++) bstroke(gl, &b.p[i], b.p[i].w * (b.p[i].gen ? 1.f : 1.6f), PAL(c, 3), b.p[i].gen ? 0.6f : 1.f);
            // 発光：ぼかしたものを加算
            fc_canvas *bl = canvas_new(W, H);
            memcpy(bl->px, gl->px, sizeof(float) * (size_t)W * H * 3);
            canvas_blur(bl, unit * 0.02f * (0.5f + glow));
            fc_canvas *bl2 = canvas_new(W, H);
            memcpy(bl2->px, gl->px, sizeof(float) * (size_t)W * H * 3);
            canvas_blur(bl2, unit * 0.08f * (0.5f + glow));
            rgb gc = PAL(c, 2);
            for (size_t i = 0; i < (size_t)W * H; i++)
                for (int ch = 0; ch < 3; ch++) {
                    float g = (ch == 0 ? gc.r : ch == 1 ? gc.g : gc.b);
                    cv->px[3 * i + ch] += gl->px[3 * i + ch] + bl->px[3 * i + ch] * g * 2.5f * glow + bl2->px[3 * i + ch] * g * 3.f * glow;
                }
            canvas_free(gl); canvas_free(bl); canvas_free(bl2);
            break;
        }
        case 1: case 6: {
            // 上空から見た地形（陰影付き）と川
            fc_noise nz;
            noise_init(&nz, c->seed + 5);
            float coast = mode == 6 ? H * 0.72f : 1e9f;
            rgb land0 = PAL(c, mode == 6 ? 4 : 0), land1 = PAL(c, 1);
            float *seaMask = (float *)calloc((size_t)W * H, sizeof(float));
            for (int y = 0; y < H && !fc_stopped(); y++)
                for (int x = 0; x < W; x++) {
                    float u = x / unit * 3.f, v = y / unit * 3.f;
                    float e = 0.01f;
                    float h0 = fbm3(&nz, u, v, 0.5f, 7, 0.5f);
                    float hx = fbm3(&nz, u + e, v, 0.5f, 7, 0.5f), hy = fbm3(&nz, u, v + e, 0.5f, 7, 0.5f);
                    float ridge = 1.f - fabsf(fbm3(&nz, u * 0.7f, v * 0.7f, 2.5f, 5, 0.5f));
                    float nx = -(hx - h0) / e * 0.08f, ny = -(hy - h0) / e * 0.08f;
                    float lam = clampf(0.65f + (nx * -0.6f + ny * -0.7f) * 1.6f, 0.25f, 1.3f);
                    float veg = fbm3(&nz, u * 2.f + 7, v * 2.f, 1.7f, 5, 0.55f) * 0.5f + 0.5f;
                    rgb col = rgb_mix(land0, land1, clampf(veg * 0.8f + ridge * 0.3f, 0, 1));
                    col = rgb_scale(col, lam);
                    if (mode == 6) {
                        // 海：沖ほど深い色
                        float cy = coast + fbm3(&nz, u * 1.5f, 3.3f, 0.2f, 4, 0.5f) * unit * 0.05f;
                        if (y > cy) {
                            float d = clampf((y - cy) / (H - cy + 1), 0, 1);
                            rgb sea = rgb_mix(PAL(c, 2), PAL(c, 0), d);
                            col = rgb_mix(col, sea, smoothf(cy, cy + 3, (float)y));
                            seaMask[(size_t)y * W + x] = smoothf(cy, cy + 3, (float)y);
                        }
                    }
                    canvas_set(cv, x, y, col);
                }
            b.rough = 0.075f;
            for (int k = 0; k < count; k++) {
                float x = W * (k + 0.5f) / count;
                if (mode == 1) river_grow(&b, &nz, x, H * 1.02f, rng_range(&b.rng, -0.12f, 0.12f), H * 1.1f, unit * 0.011f * thick, 0, unit, 1e9f, 0);
                else {
                    // 本流は上から三角州の頂点まで、そこから分流しながら海へ
                    int before = b.np;
                    b.maxGen = 0;
                    river_grow(&b, &nz, x, -H * 0.02f, 3.1416f, H * 0.42f, unit * 0.01f * thick, 0, unit, 1e9f, 0);
                    b.maxGen = (int)P(c, "generations", 3) + 2;
                    if (b.np > before) {
                        bpath *mp = &b.p[before];
                        float ax = mp->pts[2 * (mp->n - 1)], ay = mp->pts[2 * (mp->n - 1) + 1];
                        for (int f = -1; f <= 1; f++)
                            river_grow(&b, &nz, ax, ay, 3.1416f + f * b.spread * 1.1f, (coast - ay) * 1.5f, unit * 0.0065f * thick, 1, unit, coast + unit * 0.012f, 1);
                    }
                }
            }
            if (mode == 6) {
                // 河口の堆積物の濁り
                fc_canvas *pl = canvas_new(W, H);
                for (int i = 0; i < b.np; i++) {
                    bpath *q = &b.p[i];
                    float ex = q->pts[2 * (q->n - 1)], ey = q->pts[2 * (q->n - 1) + 1];
                    if (ey > coast - unit * 0.03f) draw_ellipse(pl, ex, ey + unit * 0.02f, unit * 0.035f, unit * 0.03f, 0, PAL(c, 3), 0.5f, 0);
                }
                canvas_blur(pl, unit * 0.04f);
                for (int y = 0; y < H; y++)
                    for (int x = 0; x < W; x++) {
                        size_t i = (size_t)y * W + x;
                        if (seaMask[i] <= 0) continue;
                        float tw = fbm3(&nz, x / unit * 9.f, y / unit * 9.f, 4.2f, 5, 0.55f) * 0.5f + 0.5f;
                        float a2 = fminf(0.75f, pl->px[3 * i] + pl->px[3 * i + 1] + pl->px[3 * i + 2]) * (0.25f + 0.7f * tw);
                        canvas_blend(cv, x, y, PAL(c, 3), a2 * seaMask[i]);
                    }
                canvas_free(pl);
            }
            free(seaMask);
            // 川沿いの植生（濃い帯）→ 水面
            rgb riparian = rgb_scale(mode == 6 ? PAL(c, 4) : PAL(c, 0), 0.65f);
            for (int i = 0; i < b.np; i++) bstroke(cv, &b.p[i], b.p[i].w * 2.6f + 1.5f, riparian, 0.35f);
            for (int i = 0; i < b.np; i++) {
                float ww = fmaxf(0.6f, b.p[i].w * (b.p[i].gen == 0 ? 1.f : 0.85f));
                bstroke(cv, &b.p[i], ww, PAL(c, 3), 0.9f);
                bstroke(cv, &b.p[i], ww * 0.6f, PAL(c, 2), 0.9f);
            }
            break;
        }
        case 2: {
            noise_bg(cv, c, PAL(c, 0), PAL(c, 1), 2.5f);
            b.rough = 0.1f;
            for (int k = 0; k < count; k++) {
                float ox = rng_range(&b.rng, 0.1f, 0.9f) * W, oy = rng_range(&b.rng, 0.1f, 0.9f) * H;
                int arms = 3 + rng_int(&b.rng, 3);
                for (int a = 0; a < arms; a++)
                    bgrow(&b, ox, oy, a * 6.2832f / arms + rng_range(&b.rng, -0.4f, 0.4f), unit * rng_range(&b.rng, 0.25f, 0.6f), unit * 0.003f * thick, 0);
            }
            for (int i = 0; i < b.np; i++) {
                bpath q = b.p[i];
                float *pp = (float *)malloc(sizeof(float) * 2 * (size_t)q.n);
                for (int j = 0; j < q.n; j++) { pp[2 * j] = q.pts[2 * j] + 1.2f; pp[2 * j + 1] = q.pts[2 * j + 1] + 1.2f; }
                bpath s = {pp, q.n, q.w, q.gen};
                bstroke(cv, &s, q.w * 1.3f, PAL(c, 3), 0.8f);
                free(pp);
            }
            for (int i = 0; i < b.np; i++) bstroke(cv, &b.p[i], b.p[i].w, PAL(c, 2), 0.9f);
            break;
        }
        case 3: {
            noise_bg(cv, c, PAL(c, 0), PAL(c, 1), 5);
            float gy = H * 0.14f;
            for (int y = 0; y < gy; y++) for (int x = 0; x < W; x++) canvas_set(cv, x, y, rgb_mix(PAL(c, 4), RGB3(0.75f, 0.85f, 0.95f), 1 - (float)y / gy));
            b.rough = 0.1f;
            for (int k = 0; k < count; k++) {
                float x = W * (k + 0.5f) / count;
                int main = 4 + rng_int(&b.rng, 3);
                for (int m = 0; m < main; m++) {
                    float a = 3.1416f + ((float)m / (main - 1) - 0.5f) * 1.8f;
                    bgrow(&b, x, gy, a, H * rng_range(&b.rng, 0.4f, 0.8f), unit * 0.006f * thick, 0);
                }
            }
            for (int i = 0; i < b.np; i++) bstroke(cv, &b.p[i], b.p[i].w * 1.25f + 0.5f, PAL(c, 3), 0.8f);
            for (int i = 0; i < b.np; i++) bstroke(cv, &b.p[i], b.p[i].w, PAL(c, 2), 1);
            draw_capsule(cv, W * 0.5f, 0, W * 0.5f, gy + unit * 0.01f, unit * 0.03f * thick, unit * 0.035f * thick, PAL(c, 3), 1, 1);
            break;
        }
        case 4: {
            canvas_vgradient(cv, PAL(c, 0), rgb_scale(PAL(c, 0), 0.7f), 1);
            // 葉の形の中に葉脈
            float bx = W * 0.5f, by = H * 0.95f, tx = W * 0.5f, ty = H * 0.04f, lw = W * 0.3f;
            float poly[2 * 80];
            int k = 0;
            for (int i = 0; i <= 39; i++) {
                float t = (float)i / 39;
                float wv = sinf(3.1416f * powf(t, 0.75f)) * lw * (1 - 0.2f * t);
                poly[k++] = bx + wv; poly[k++] = by + (ty - by) * t;
            }
            for (int i = 38; i >= 1; i--) {
                float t = (float)i / 39;
                float wv = sinf(3.1416f * powf(t, 0.75f)) * lw * (1 - 0.2f * t);
                poly[k++] = bx - wv; poly[k++] = by + (ty - by) * t;
            }
            fc_canvas *lf = canvas_new(W, H);
            noise_bg(lf, c, PAL(c, 1), PAL(c, 4), 6);
            // 葉の陰影
            for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
                float u = (x - bx) / lw;
                rgb q = canvas_get(lf, x, y);
                canvas_set(lf, x, y, rgb_scale(q, 0.85f + 0.25f * (1 - fabsf(u))));
            }
            b.rough = 0.04f;
            b.maxGen = b.maxGen > 1 ? b.maxGen - 1 : 1;
            bgrow(&b, bx, by, 0, by - ty, unit * 0.01f * thick, b.maxGen);
            int veins = 11;
            for (int v = 1; v <= veins; v++) {
                float t = (float)v / (veins + 1);
                float y = by + (ty - by) * t;
                for (int sd = -1; sd <= 1; sd += 2)
                    bgrow(&b, bx, y, sd * (0.85f + rng_range(&b.rng, -0.1f, 0.1f)), lw * 1.2f * sinf(3.1416f * t) + 4, unit * 0.004f * thick, 1);
            }
            for (int i = 0; i < b.np; i++) bstroke(lf, &b.p[i], b.p[i].w, PAL(c, 2), 0.85f);
            // 葉の形で切り抜く：マスクは polygon で描いた不透明度
            fc_canvas *mask = canvas_new(W, H);
            fill_polygon(mask, poly, k / 2, RGB3(1, 1, 1), 1, NULL, NULL);
            for (size_t i = 0; i < (size_t)W * H; i++) {
                float a = mask->px[3 * i];
                for (int ch = 0; ch < 3; ch++) cv->px[3 * i + ch] = cv->px[3 * i + ch] * (1 - a) + lf->px[3 * i + ch] * a;
            }
            draw_capsule(cv, bx, by, bx, (float)H, unit * 0.008f * thick, unit * 0.01f * thick, PAL(c, 3), 1, 1);
            canvas_free(lf); canvas_free(mask);
            break;
        }
        default: {
            noise_bg(cv, c, PAL(c, 0), PAL(c, 1), 4);
            b.rough = 0.11f;
            b.budget = 1200;
            int th = count > 3 ? count : 3;
            for (int k = 0; k < th; k++)
                bgrow(&b, W * 0.5f, H * 0.5f, k * 6.2832f / th + rng_range(&b.rng, -0.2f, 0.2f), unit * rng_range(&b.rng, 0.3f, 0.55f), unit * 0.0012f * thick, 0);
            fc_canvas *gl = canvas_new(W, H);
            for (int i = 0; i < b.np; i++) bstroke(gl, &b.p[i], fmaxf(0.5f, b.p[i].w), PAL(c, 2), 0.3f);
            fc_canvas *bl = canvas_new(W, H);
            memcpy(bl->px, gl->px, sizeof(float) * (size_t)W * H * 3);
            canvas_blur(bl, unit * 0.01f);
            for (size_t i = 0; i < (size_t)W * H * 3; i++) cv->px[i] = cv->px[i] * (1 - fminf(1, gl->px[i])) + gl->px[i] * 0.85f + bl->px[i] * glow * 0.6f;
            canvas_free(gl); canvas_free(bl);
            draw_ellipse(cv, W * 0.5f, H * 0.5f, unit * 0.02f, unit * 0.02f, 0, PAL(c, 3), 1, 0.5f);
        }
    }
    for (int i = 0; i < b.np; i++) free(b.p[i].pts);
    free(b.p);
    canvas_to_rgbx(cv, out);
    canvas_free(cv);
    return 1;
}

// ================= 雪の結晶 =================
typedef struct { float ax, ay, bx, by, w; } sseg;
typedef struct { sseg *s; int n, cap; } sslist;
static void ss_add(sslist *l, float ax, float ay, float bx, float by, float w) {
    if (l->n >= l->cap) { l->cap = l->cap ? l->cap * 2 : 512; l->s = (sseg *)realloc(l->s, sizeof(sseg) * (size_t)l->cap); }
    sseg q = {ax, ay, bx, by, w};
    l->s[l->n++] = q;
}
static void sarm(sslist *l, float x, float y, float ang, float len, float w, int depth, float ba, float ratio, int sides, float rnd, fc_rng *rng) {
    float ex = x + sinf(ang) * len, ey = y + cosf(ang) * len;
    ss_add(l, x, y, ex, ey, w);
    if (depth <= 0 || sides <= 0 || l->n > 20000) return;
    for (int k = 1; k <= sides; k++) {
        float t = (float)k / (sides + 1) * rng_range(rng, 1 - rnd * 0.3f, 1 + rnd * 0.15f);
        float qx = x + (ex - x) * t, qy = y + (ey - y) * t;
        float bl = len * ratio * (1 - t * 0.75f) * rng_range(rng, 1 - rnd * 0.5f, 1 + rnd * 0.3f);
        sarm(l, qx, qy, ang + ba, bl, w * 0.65f, depth - 1, ba, ratio, sides > 1 ? sides - 1 : 1, rnd, rng);
    }
}
static void frost_grow(sslist *l, float x, float y, float ang, float len, float w, int depth, fc_rng *rng) {
    if (len < 2 || l->n > 40000) return;
    int steps = 8;
    for (int i = 0; i < steps; i++) {
        ang += rng_range(rng, -0.08f, 0.08f);
        float nx = x + sinf(ang) * len / steps, ny = y + cosf(ang) * len / steps;
        ss_add(l, x, y, nx, ny, w);
        if (depth > 0 && i > 0) {
            float sd = i % 2 ? -1.f : 1.f;
            frost_grow(l, nx, ny, ang + sd * 1.0472f, len * 0.4f * (1 - (float)i / steps), w * 0.7f, depth - 1, rng);
        }
        x = nx; y = ny;
    }
}

int nature_snowflake(const fc_nctx *c, uint32_t *out) {
    int W = c->w, H = c->h;
    fc_canvas *cv = canvas_new(W, H);
    fc_rng rng = rng_make(c->seed);
    float cx = W * 0.5f, cy = H * 0.5f;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float d = sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy)) / (fmaxf(W, H) * 0.7f);
            canvas_set(cv, x, y, rgb_mix(PAL(c, 0), PAL(c, 1), clampf(d, 0, 1)));
        }
    float size = (float)P(c, "size", 0.9);
    float R = fminf(W, H) * 0.45f * size;
    int depth = (int)P(c, "depth", 3);
    float ba = (float)(P(c, "branchAngle", 60) * M_PI / 180);
    float ratio = (float)P(c, "branchRatio", 0.4);
    int sides = (int)P(c, "sideBranches", 4);
    float thick = (float)P(c, "thickness", 1), plate = (float)P(c, "plate", 0.15), glow = (float)P(c, "glow", 0.6);
    float rnd = (float)P(c, "randomness", 0.3);
    int count = (int)P(c, "count", 30);
    rgb cry = PAL(c, 2), glc = PAL(c, 3);
    fc_canvas *L = canvas_new(W, H);
    int mode = c->mode;
    sslist l = {0};
    if (mode == 4) {
        // ダイヤモンドダスト：晴れた寒い空、太陽と 22° ハロー・幻日・太陽柱、きらめく氷の粒
        fc_noise nz;
        noise_init(&nz, c->seed);
        float sx = W * 0.5f, sy = H * 0.34f, hr = H * 0.3f;
        rgb skyT = PAL(c, 0), skyB = PAL(c, 1), sun = PAL(c, 3);
        float groundY = H * 0.86f;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                float t = (float)y / groundY;
                rgb col = rgb_mix(skyT, skyB, powf(clampf(t, 0, 1), 1.4f));
                float dx = x - sx, dy = y - sy, d = sqrtf(dx * dx + dy * dy);
                // 太陽のまぶしさ
                col = rgb_add(col, rgb_scale(sun, 2.5f * expf(-d * d / (H * H * 0.0006f)) + 0.35f * expf(-d / (H * 0.12f))));
                // 22° ハロー（内側が赤み、外側が青白い）
                float ring = expf(-powf((d - hr) / (H * 0.012f), 2.f));
                float ringIn = expf(-powf((d - hr * 0.985f) / (H * 0.006f), 2.f));
                col = rgb_add(col, rgb_scale(RGB3(0.9f, 0.92f, 1.f), ring * 0.22f));
                col = rgb_add(col, rgb_scale(RGB3(0.6f, 0.25f, 0.1f), ringIn * 0.12f));
                // 幻日（ハローの左右）
                for (int sd = -1; sd <= 1; sd += 2) {
                    float px2 = sx + sd * hr * 1.03f, qx = (x - px2) / (H * 0.02f), qy = (y - sy) / (H * 0.035f);
                    float pd = expf(-(qx * qx + qy * qy));
                    col = rgb_add(col, rgb_scale(RGB3(1.f, 0.85f + 0.1f * qx * sd, 0.7f + 0.2f * qx * sd), pd * 0.45f));
                }
                // 太陽柱
                col = rgb_add(col, rgb_scale(sun, 0.12f * expf(-dx * dx / (H * H * 0.0004f)) * expf(-fabsf(dy) / (H * 0.35f))));
                // 雪原と遠くの針葉樹林
                float tl = groundY - H * (0.02f + 0.03f * (fbm3(&nz, x * 0.02f, 0.5f, 1.f, 4, 0.5f) * 0.5f + 0.5f))
                           - H * 0.025f * powf(fabsf(sinf(x * 0.15f + noise3(&nz, x * 0.05f, 1.f, 2.f) * 3.f)), 3.f);
                if (y > tl && y < groundY) col = rgb_mix(col, rgb_mix(RGB3(0.15f, 0.2f, 0.28f), skyB, 0.45f), 0.9f);
                if (y >= groundY) {
                    float g = (float)(y - groundY) / (H - groundY);
                    col = rgb_mix(rgb_mix(RGB3(0.92f, 0.95f, 1.f), skyB, 0.2f), RGB3(0.75f, 0.82f, 0.95f), g);
                    col = rgb_add(col, rgb_scale(sun, 0.15f * expf(-dx * dx / (H * H * 0.01f))));
                }
                canvas_set(cv, x, y, col);
            }
        // きらめく氷の粒：太陽に近いほど明るい（前方散乱）
        int n = count * 60;
        for (int i = 0; i < n; i++) {
            float x = rng_f(&rng) * W, y = rng_f(&rng) * groundY;
            float d = sqrtf((x - sx) * (x - sx) + (y - sy) * (y - sy)) / H;
            float b = powf(rng_f(&rng), 6.f) * (0.4f + 1.6f * expf(-d * 3.f));
            if (b < 0.02f) continue;
            float r = 0.5f + 1.2f * b;
            draw_ellipse(cv, x, y, r, r, 0, rgb_mix(cry, glc, rng_f(&rng)), clampf(b * 1.5f, 0, 1), 0.6f);
            if (b > 0.5f) {
                for (int q = 0; q < 3; q++) {
                    float a = q * 1.0472f + 0.3f;
                    float L = r * 5.f * b;
                    draw_capsule(cv, x - cosf(a) * L, y - sinf(a) * L, x + cosf(a) * L, y + sinf(a) * L, 0.35f, 0.2f, cry, 0.35f * b, 0);
                }
            }
        }
        // 手前のぼけた結晶
        for (int i = 0; i < count / 4 + 3; i++) {
            float x = rng_f(&rng) * W, y = rng_f(&rng) * groundY, r = H * rng_range(&rng, 0.01f, 0.03f);
            draw_ellipse(cv, x, y, r, r, 0, rgb_mix(cry, glc, 0.5f), 0.12f, 1.f);
        }
        canvas_free(L);
        canvas_to_rgbx(cv, out);
        canvas_free(cv);
        return 1;
    }
    if (mode == 3) {
        for (int k = 0; k < count; k++) {
            int e = rng_int(&rng, 4);
            float x, y, a;
            switch (e) {
                case 0: x = rng_f(&rng) * W; y = 0; a = 3.1416f + rng_range(&rng, -0.6f, 0.6f); break;
                case 1: x = rng_f(&rng) * W; y = (float)H; a = rng_range(&rng, -0.6f, 0.6f); break;
                case 2: x = 0; y = rng_f(&rng) * H; a = 1.5708f + rng_range(&rng, -0.6f, 0.6f); break;
                default: x = (float)W; y = rng_f(&rng) * H; a = -1.5708f + rng_range(&rng, -0.6f, 0.6f); break;
            }
            frost_grow(&l, x, y, a, fminf(W, H) * rng_range(&rng, 0.2f, 0.45f), 1.4f * thick, depth + 1 > 2 ? depth + 1 : 2, &rng);
        }
        for (int i = 0; i < l.n; i++) {
            // 画面座標系 (y 下向き) なので y をそのまま
            draw_capsule(L, l.s[i].ax, H - l.s[i].ay, l.s[i].bx, H - l.s[i].by, l.s[i].w, l.s[i].w * 0.8f, cry, 0.55f, 0);
        }
    } else if (mode == 4) {
        for (int k = 0; k < count; k++) {
            float x = rng_f(&rng) * W, y = rng_f(&rng) * H, r = fminf(W, H) * rng_range(&rng, 0.01f, 0.07f) * size;
            float rot = rng_f(&rng) * 3.1416f;
            float pts[12];
            for (int q = 0; q < 6; q++) { pts[2 * q] = x + cosf(rot + q * 1.0472f) * r; pts[2 * q + 1] = y + sinf(rot + q * 1.0472f) * r; }
            if (rng_f(&rng) < 0.65f) {
                fill_polygon(L, pts, 6, cry, 0.22f, NULL, NULL);
                for (int q = 0; q < 6; q++) draw_capsule(L, pts[2 * q], pts[2 * q + 1], pts[(2 * q + 2) % 12], pts[(2 * q + 3) % 12], fmaxf(0.6f, r * 0.04f * thick), fmaxf(0.6f, r * 0.04f * thick), cry, 0.9f, 0);
                for (int q = 0; q < 6; q++) draw_capsule(L, x, y, pts[2 * q], pts[2 * q + 1], 0.5f, 0.5f, cry, 0.3f, 0);
            } else {
                float dx = cosf(rot) * r * 1.2f, dy = sinf(rot) * r * 1.2f;
                draw_capsule(L, x - dx, y - dy, x + dx, y + dy, r * 0.32f, r * 0.32f, cry, 0.3f, 0);
                draw_capsule(L, x - dx, y - dy, x + dx, y + dy, 0.6f, 0.6f, cry, 0.8f, 0);
            }
        }
        for (int k = 0; k < count * 3; k++) {
            float x = rng_f(&rng) * W, y = rng_f(&rng) * H, s = rng_range(&rng, 2, 7);
            draw_capsule(L, x - s, y, x + s, y, 0.5f, 0.5f, RGB3(1, 1, 1), 0.8f, 0);
            draw_capsule(L, x, y - s, x, y + s, 0.5f, 0.5f, RGB3(1, 1, 1), 0.8f, 0);
        }
    } else {
        float baseW = R * 0.018f * thick * (mode == 0 ? 1.f : 1.8f);
        sarm(&l, 0, 0, 0, R, baseW, depth, ba, ratio * (mode == 1 ? 0.7f : 1.f), sides, rnd, &rng);
        if (plate > 0 || mode == 2) {
            float pr = R * fmaxf(plate, mode == 2 ? 0.3f : 0);
            float pts[12];
            for (int q = 0; q < 6; q++) { pts[2 * q] = cx + sinf(q * 1.0472f) * pr; pts[2 * q + 1] = cy - cosf(q * 1.0472f) * pr; }
            fill_polygon(L, pts, 6, cry, 0.35f, NULL, NULL);
            for (int q = 0; q < 6; q++) draw_capsule(L, pts[2 * q], pts[2 * q + 1], pts[(2 * q + 2) % 12], pts[(2 * q + 3) % 12], baseW * 0.35f, baseW * 0.35f, cry, 0.8f, 0);
        }
        for (int k = 0; k < 6; k++) {
            float rot = k * 1.0472f;
            for (int mr = -1; mr <= 1; mr += 2) {
                float cr = cosf(rot), sr = sinf(rot);
                for (int i = 0; i < l.n; i++) {
                    sseg *s = &l.s[i];
                    float ax = s->ax * mr, bx = s->bx * mr;
                    float x0 = cx + ax * cr + s->ay * sr, y0 = cy - (-ax * sr + s->ay * cr);
                    float x1 = cx + bx * cr + s->by * sr, y1 = cy - (-bx * sr + s->by * cr);
                    draw_capsule(L, x0, y0, x1, y1, s->w, s->w * 0.85f, cry, 0.92f, 0);
                    if (mode == 2 && s->w < baseW * 0.9f) {
                        float tri[6] = {x0, y0, x1, y1, cx + (s->by * sr) * 1.f, cy - (s->by * cr)};
                        fill_polygon(L, tri, 3, cry, 0.12f, NULL, NULL);
                    }
                }
            }
        }
    }
    // 輝き（ブルーム）
    fc_canvas *bl = canvas_new(W, H);
    memcpy(bl->px, L->px, sizeof(float) * (size_t)W * H * 3);
    canvas_blur(bl, fminf(W, H) * 0.012f * (0.4f + glow));
    for (size_t i = 0; i < (size_t)W * H; i++) {
        float a = clampf(L->px[3 * i] + L->px[3 * i + 1] + L->px[3 * i + 2], 0, 3) / 3.f;
        float ga = (bl->px[3 * i] + bl->px[3 * i + 1] + bl->px[3 * i + 2]) / 3.f;
        cv->px[3 * i] += glc.r * ga * glow * 1.2f; cv->px[3 * i + 1] += glc.g * ga * glow * 1.2f; cv->px[3 * i + 2] += glc.b * ga * glow * 1.2f;
        for (int ch = 0; ch < 3; ch++) cv->px[3 * i + ch] = cv->px[3 * i + ch] * (1 - a) + L->px[3 * i + ch] * 1.0f;
    }
    canvas_free(bl);
    canvas_free(L);
    free(l.s);
    canvas_to_rgbx(cv, out);
    canvas_free(cv);
    return 1;
}

// ================= 岩石・自然素材のテクスチャ =================
typedef struct {
    const fc_nctx *c; fc_noise nz; uint32_t *out;
    float gain, scale, warp, bands, contrast, turb; int oct, mode; float cts[14];
} texctx;

static float shapeT(float t, float k) {
    t = clampf(t, 0, 1);
    if (fabsf(k - 1) < 1e-3f) return t;
    float q = powf(fabsf(t * 2 - 1), 1 / k);
    return t < 0.5f ? 0.5f - q * 0.5f : 0.5f + q * 0.5f;
}

static float tex_value(const texctx *k, float x, float y, int xi, int yi, int W, int H) {
    const fc_noise *nz = &k->nz;
    float t;
    switch (k->mode) {
        case 0: {   // 大理石（カラーラ）：白地に雲のようなむら、細く枝分かれして交差する灰色の筋
            float wx = fbm3(nz, x * 0.35f, y * 0.35f, 0.2f, 4, 0.5f) * k->warp * 0.6f;
            float wy = fbm3(nz, x * 0.35f + 7.f, y * 0.35f, 1.2f, 4, 0.5f) * k->warp * 0.6f;
            float base = 0.86f + 0.07f * fbm3(nz, x * 1.1f, y * 1.1f, 5.f, 5, 0.5f) + 0.03f * fbm3(nz, x * 6.f, y * 6.f, 2.f, 3, 0.5f);
            float n1 = fbm3(nz, (x + wx) * 0.5f * k->bands / 5.f, (y + wy) * 0.5f * k->bands / 5.f, 0.7f, k->oct, k->gain);
            float n2 = fbm3(nz, (x - wy) * 1.1f * k->bands / 5.f, (y + wx) * 1.1f * k->bands / 5.f, 3.9f, k->oct, k->gain);
            float a1 = 1.f - fabsf(n1), a2 = 1.f - fabsf(n2);
            float thin1 = powf(a1, 45.f), halo1 = powf(a1, 9.f);
            float thin2 = powf(a2, 70.f), halo2 = powf(a2, 14.f);
            // 筋の濃さは場所によって変わる（途切れる）
            float vis1 = smoothf(-0.3f, 0.4f, fbm3(nz, x * 0.6f, y * 0.6f, 8.f, 3, 0.5f));
            float vis2 = smoothf(-0.1f, 0.5f, fbm3(nz, x * 0.9f, y * 0.9f, 9.5f, 3, 0.5f));
            t = base - vis1 * (0.55f * thin1 + 0.14f * halo1) - vis2 * (0.35f * thin2 + 0.07f * halo2);
            t = clampf(t, 0, 1);
            break;
        }
        case 1: {   // 木目（板目：木目は横方向に流れる）
            { float sw = x; x = y; y = sw * 1.4f; }
            float n = fbm3(nz, x * 0.4f, y * 0.06f, 1.1f, k->oct, k->gain);
            float r = sqrtf(powf(x - 1.7f + n * k->warp, 2) + powf((y - 3.f) * 0.07f, 2));
            float g = fbm3(nz, x * 3, y * 0.12f, 3.f, 3, 0.6f) * 0.12f * k->turb;
            t = fractf_(r * k->bands * 0.5f + g);
            t = smoothf(0, 0.85f, t) * (1 - smoothf(0.85f, 1, t));
            t = t * 0.8f + (hash2i(xi / 3, yi, k->c->seed) - 0.5f) * 0.05f + fbm3(nz, x * 20, y * 0.5f, 7, 2, 0.5f) * 0.08f;
            break;
        }
        case 2: {   // 花崗岩：鉱物の斑
            float base = fbm3(nz, x * 2, y * 2, 0.4f, k->oct, k->gain) * 0.5f + 0.5f;
            float g1 = noise3(nz, x * 10, y * 10, 1.5f) + noise3(nz, x * 23, y * 23, 4.5f) * 0.25f, g2 = noise3(nz, x * 16, y * 16, 7.5f) + noise3(nz, x * 37, y * 37, 2.5f) * 0.25f;
            t = base * 0.5f + 0.2f;
            if (g1 > 0.35f) t = 0.85f + g1 * 0.15f;
            if (g2 > 0.42f) t = 0.04f;
            if (g1 < -0.45f) t = 0.65f;
            break;
        }
        case 3: {   // 溶岩：冷えた殻の割れ目が光る
            float wx = fbm3(nz, x, y, 2, 3, 0.5f) * k->warp;
            float tu = turb3(nz, x + wx, y, 0.6f, k->oct, k->gain);
            t = powf(clampf(1 - tu * 1.55f, 0, 1), 2.2f);
            break;
        }
        case 4: {   // 炎
            float vy = (float)yi / H;
            float tu = turb3(nz, x * 1.5f, y * 1.5f + 2, 0.9f, k->oct, k->gain);
            float base = vy * 1.3f;
            t = clampf(base - tu * k->warp * 0.85f + fbm3(nz, x * 0.7f, 0.3f, 1, 3, 0.6f) * 0.25f, 0, 1);
            t = powf(t, 1.3f);
            break;
        }
        case 5: {   // 砂紋：陰影付き
            float n = fbm3(nz, x * 0.6f, y * 0.6f, 0.5f, k->oct, k->gain);
            float ph = (y + n * k->warp * 1.5f) * k->bands * 0.6f + x * 0.1f;
            float s = sinf(ph), sh = cosf(ph);
            t = 0.5f + 0.3f * s + 0.15f * sh + noise3(nz, x * 25, y * 25, 2) * 0.03f;
            break;
        }
        case 6: {   // 錆
            float n1 = fbm3(nz, x, y, 0.1f, k->oct, k->gain) * 0.5f + 0.5f;
            float n2 = fbm3(nz, x * 4, y * 4, 5.5f, 4, 0.6f) * 0.5f + 0.5f;
            t = smoothf(0.35f, 0.65f, n1) * 0.7f + n2 * 0.3f;
            if (hash2i(xi, yi, k->c->seed) > 0.96f) t *= 0.6f;
            break;
        }
        case 7: {   // 苔
            float w = fbm3(nz, x, y, 3, 3, 0.6f) * k->warp;
            float n = fbm3(nz, x * 1.5f + w, y * 1.5f, 0.9f, k->oct, k->gain);
            float sp = noise3(nz, x * 45, y * 45, 1.3f);
            t = clampf(n * 0.6f + 0.5f + sp * 0.2f, 0, 1);
            break;
        }
        case 8: {   // 瑪瑙：団塊の輪郭に沿う同心の縞（要塞模様）と、中心の石英の結晶
            float m = (float)(W < H ? W : H);
            float px = (xi - W * 0.5f) / m, py = (yi - H * 0.5f) / m;
            float rho = sqrtf(px * px + py * py), th = atan2f(py, px);
            float Rb = 0.42f * (1.f + 0.2f * fbm3(nz, cosf(th) * 1.3f, sinf(th) * 1.3f, 3.f, 4, 0.5f) + 0.05f * fbm3(nz, cosf(th) * 5.f, sinf(th) * 5.f, 6.f, 3, 0.5f));
            float d = 1.f - rho / Rb;
            if (d < 0) {
                // 母岩
                t = 0.02f + 0.08f * (fbm3(nz, x * 3.f, y * 3.f, 1.f, 5, 0.6f) * 0.5f + 0.5f) + 0.03f * noise3(nz, x * 30.f, y * 30.f, 2.f);
                break;
            }
            float w = 0.025f * fbm3(nz, px * 9.f, py * 9.f, 4.f, 4, 0.5f) * k->warp;
            float bd = (d + w) * k->bands * 0.55f;
            float main = 0.5f + 0.5f * sinf(bd * 6.2832f);
            float fine = 0.5f + 0.5f * sinf(bd * 6.2832f * 6.f);
            float layer = 0.5f - 0.5f * cosf(bd * 6.2832f * 0.23f);
            // 層ごとに色の帯が変わる（赤褐色・乳白・青灰）
            t = 0.18f + 0.62f * (layer * 0.7f + main * 0.3f) + (fine - 0.5f) * 0.06f;
            // 外周の薄い殻
            if (d < 0.04f) t = 0.2f;
            // 中心：石英の結晶（小さな面のきらめき）
            float qz = 0.72f + 0.06f * fbm3(nz, px * 4.f, py * 4.f, 8.f, 3, 0.5f);
            if (d > qz) {
                // 結晶の面：ずらした格子点の最近点（ボロノイ）ごとに明るさが違う
                float gx = px * 38.f, gy = py * 38.f;
                int ix = (int)floorf(gx), iy = (int)floorf(gy);
                float best = 1e9f, sec = 1e9f; int bi = 0, bj = 0;
                for (int j = -1; j <= 1; j++)
                    for (int i = -1; i <= 1; i++) {
                        float cx = ix + i + hash2i(ix + i, iy + j, 31), cy = iy + j + hash2i(ix + i, iy + j, 57);
                        float dd = (gx - cx) * (gx - cx) + (gy - cy) * (gy - cy);
                        if (dd < best) { sec = best; best = dd; bi = ix + i; bj = iy + j; } else if (dd < sec) sec = dd;
                    }
                float face = hash2i(bi, bj, 99);
                float edge = smoothf(0.0f, 0.08f, sqrtf(sec) - sqrtf(best));
                float blend = smoothf(qz, qz + 0.04f, d);
                t = t * (1 - blend) + blend * (0.82f + 0.16f * face - 0.12f * (1 - edge));
            }
            t = clampf(t, 0, 1);
            break;
        }
        case 9: {   // 孔雀石：同心円
            float px = (float)xi / (W < H ? W : H), py = (float)yi / (W < H ? W : H);
            float dmin = 10;
            for (int q = 0; q < 7; q++) {
                float dx = px - k->cts[2 * q], dy = py - k->cts[2 * q + 1];
                float dd = sqrtf(dx * dx + dy * dy);
                if (dd < dmin) dmin = dd;
            }
            float n = fbm3(nz, x * 0.8f, y * 0.8f, 6, k->oct, k->gain) * k->warp * 0.07f;
            float b = fractf_((dmin + n) * k->bands * 1.1f);
            t = 0.5f + 0.5f * sinf(b * 6.2832f);
            t = powf(t, 1.5f);
            break;
        }
        case 10: {  // 樹皮
            float n = ridged3(nz, x * 1.2f, y * 0.12f, 2.2f, k->oct, k->gain);
            float crack = 1 - smoothf(0.65f, 0.95f, n);
            t = clampf(0.3f + fbm3(nz, x * 3, y * 0.5f, 1, 4, 0.6f) * 0.25f + 0.35f * crack - (1 - crack) * 0.25f, 0, 1);
            break;
        }
        case 11: {  // 水底の光
            float w1 = ridged3(nz, x * 0.8f + fbm3(nz, x, y, 1, 2, 0.5f) * k->warp, y * 0.8f, 3.3f, 3, 0.5f);
            float w2 = ridged3(nz, x * 1.3f, y * 1.3f + 4, 7.1f, 3, 0.5f);
            t = powf(clampf(fminf(w1, w2) * 1.15f, 0, 1), 3.5f);
            break;
        }
        default: {  // 地層
            float n = fbm3(nz, x * 0.5f, y * 0.2f, 0.6f, k->oct, k->gain) * k->warp;
            float b = fractf_(y * k->bands * 0.15f + n);
            float sub = noise3(nz, x * 8, y * 40, 2) * 0.1f * k->turb;
            t = b + sub;
        }
    }
    return shapeT(t, k->contrast);
}

static void tex_row(void *cp, int y) {
    texctx *k = (texctx *)cp;
    int W = k->c->w, H = k->c->h;
    float m = (float)(W < H ? W : H);
    float fq = 3.f / k->scale;
    for (int x = 0; x < W; x++) {
        float fx = x / m * fq, fy = y / m * fq;
        float t = tex_value(k, fx, fy, x, y, W, H);
        rgb col = PALGRAD(k->c, t);
        // 凹凸の陰影（砂紋・樹皮・岩）
        if (k->mode == 5 || k->mode == 10 || k->mode == 2 || k->mode == 3 || k->mode == 7) {
            float e = 1.5f / m * fq;
            float tx = tex_value(k, fx + e, fy, x + 1, y, W, H), ty = tex_value(k, fx, fy + e, x, y + 1, W, H);
            float sh = 1.f + ((t - tx) + (t - ty)) * (k->mode == 3 ? 1.5f : (k->mode == 5 ? 2.f : 3.f));
            col = rgb_scale(col, clampf(sh, 0.6f, 1.4f));
        }
        if (k->mode == 3 || k->mode == 4) {
            float glow = smoothf(0.6f, 1.f, t);
            col = rgb_add(col, rgb_scale(PAL(k->c, 5), glow * 0.3f));
        }
        k->out[(size_t)y * W + x] = pack_srgb(col);
    }
}

int nature_texture(const fc_nctx *c, uint32_t *out) {
    texctx k;
    memset(&k, 0, sizeof k);
    k.c = c;
    noise_init(&k.nz, c->seed);
    float D = (float)P(c, "dimension", 2.4);
    k.gain = powf(2.f, -(3.f - D));
    k.scale = (float)P(c, "scale", 1); k.warp = (float)P(c, "warp", 1); k.bands = (float)P(c, "bands", 6);
    k.contrast = (float)P(c, "contrast", 1); k.turb = (float)P(c, "turbulence", 1);
    k.oct = (int)P(c, "detail", 7); k.mode = c->mode; k.out = out;
    fc_rng r = rng_make(c->seed);
    for (int q = 0; q < 7; q++) { k.cts[2 * q] = rng_range(&r, -0.3f, 1.8f); k.cts[2 * q + 1] = rng_range(&r, -0.3f, 1.3f); }
    fc_parallel_for(c->h, tex_row, &k);
    return 1;
}

// ================= ボロノイ模様 =================
typedef struct { const fc_nctx *c; fc_noise nz; uint32_t *out; float cells, jitter, ew, rough, shading, cvar, cs; int mode, hex; } vorctx;

static inline void vfeat(const vorctx *k, int i, int j, float *fx, float *fy) {
    float ox = (k->hex && (j & 1)) ? 0.5f : 0;
    *fx = i + 0.5f + ox + (hash2i(i, j, k->c->seed) - 0.5f) * k->jitter;
    *fy = j + 0.5f + (hash2i(j + 1013, i - 77, k->c->seed) - 0.5f) * k->jitter;
}

static void vor_row(void *cp, int y) {
    vorctx *k = (vorctx *)cp;
    int W = k->c->w;
    rgb c0 = PAL(k->c, 0), c1 = PAL(k->c, 1), c2 = PAL(k->c, 2), c3 = PAL(k->c, 3), c4 = PAL(k->c, 4);
    for (int x = 0; x < W; x++) {
        float px = x / k->cs, py = y / k->cs;
        if (k->rough > 0) {
            px += fbm3(&k->nz, px * 0.35f, py * 0.35f, 1.1f, 4, 0.6f) * k->rough;
            py += fbm3(&k->nz, px * 0.35f + 9.2f, py * 0.35f, 2.3f, 4, 0.6f) * k->rough;
        }
        int ix = (int)floorf(px), iy = (int)floorf(py);
        float md = 1e9f, mrx = 0, mry = 0;
        int mi = 0, mj = 0;
        for (int j = -2; j <= 2; j++)
            for (int i = -2; i <= 2; i++) {
                float fx, fy;
                vfeat(k, ix + i, iy + j, &fx, &fy);
                float rx = fx - px, ry = fy - py, d = rx * rx + ry * ry;
                if (d < md) { md = d; mrx = rx; mry = ry; mi = ix + i; mj = iy + j; }
            }
        float bd = 1e9f;
        for (int j = -2; j <= 2; j++)
            for (int i = -2; i <= 2; i++) {
                int ci = mi + i, cj = mj + j;
                if (ci == mi && cj == mj) continue;
                float fx, fy;
                vfeat(k, ci, cj, &fx, &fy);
                float rx = fx - px, ry = fy - py, dx = rx - mrx, dy = ry - mry;
                float l2 = dx * dx + dy * dy;
                if (l2 < 1e-8f) continue;
                float dd = ((mrx + rx) * 0.5f * dx + (mry + ry) * 0.5f * dy) / sqrtf(l2);
                if (dd < bd) bd = dd;
            }
        float F1 = sqrtf(md);
        float h = hash2i(mi * 3 + 7, mj * 5 - 3, k->c->seed), h2 = hash2i(mj * 11, mi + 31, k->c->seed);
        float bev = F1 > 1e-4f ? (mrx * 0.6f + mry * 0.8f) / F1 : 0;   // 左上からの光
        float ew = k->ew;
        float edgeT = clampf(bd / fmaxf(ew, 1e-4f), 0, 1);
        float grain = noise3(&k->nz, x * 0.15f, y * 0.15f, 3.3f) * 0.08f + (hash2i(x, y, k->c->seed) - 0.5f) * 0.05f;
        rgb col;
        switch (k->mode) {
            case 0: {
                col = rgb_scale(rgb_mix(c0, c1, h * k->cvar), 1 - F1 * 0.2f * k->shading + grain);
                float curl = 1 - clampf((bd - ew) / (ew * 1.5f), 0, 1);
                col = rgb_mix(col, c3, curl * 0.45f * (bev > 0 ? 1 : 0.3f));
                if (bd < ew) col = rgb_mix(c2, c4, edgeT * 0.5f);
                break;
            }
            case 1:
                col = rgb_scale(rgb_mix(rgb_mix(c0, c1, h * k->cvar), c3, clampf(F1 * 0.6f, 0, 1) * 0.45f), 1 + grain);
                if (bd < ew) col = rgb_scale(rgb_mix(c2, c4, h2 * 0.4f), 1 + grain);
                break;
            case 2: {
                col = rgb_scale(rgb_mix(c0, c1, h * k->cvar), 1 + bev * 0.25f * k->shading * clampf(1.5f - bd * 4, 0, 1) + grain);
                if (bd < ew * 2) col = rgb_mix(col, c3, (1 - clampf(bd / (ew * 2), 0, 1)) * 0.5f * k->shading);
                if (bd < ew * 0.6f) col = c2;
                break;
            }
            case 3: {
                float vy = (float)y / k->c->h;
                rgb iri = rgb_mix(c3, c4, 0.5f + 0.5f * sinf((x + y) * 0.01f + h * 2));
                col = rgb_mix(rgb_mix(c0, c1, vy), iri, 0.25f + 0.15f * h);
                if (bd < ew) col = rgb_mix(c2, col, edgeT * 0.4f);
                break;
            }
            case 4: {
                rgb pick = h < 0.33f ? c0 : (h < 0.66f ? c1 : c3);
                float dome = sqrtf(clampf((bd - ew) / 0.3f, 0, 1));
                col = rgb_scale(pick, 0.6f + 0.35f * dome + bev * 0.18f * k->shading + grain);
                if (bd < ew) col = rgb_scale(c2, 1 + grain);
                break;
            }
            case 5: {
                float rings = fractf_(bd * 9);
                col = rgb_mix(rgb_mix(c0, c1, clampf(bd * 2.2f, 0, 1)), c3, h * k->cvar * 0.5f);
                if (rings < 0.1f) col = rgb_scale(col, 0.78f);
                col = rgb_scale(col, 1 + grain + bev * 0.1f);
                if (bd < ew) col = c2;
                break;
            }
            case 6: {
                int band = ((mj / 3) % 2 + 2) % 2;
                rgb base = band ? c1 : c0;
                col = rgb_scale(base, 0.6f + 0.4f * clampf(1 - F1 * 1.3f, 0, 1) + bev * 0.2f * k->shading);
                if (h > 0.86f) col = rgb_mix(col, c3, 0.5f);
                if (bd < ew) col = c2;
                break;
            }
            case 7: {
                col = rgb_scale(rgb_mix(c0, c1, h * k->cvar), 1 + grain);
                float nr = 0.17f + h2 * 0.06f;
                if (F1 < nr) col = rgb_mix(c3, c4, F1 / nr);
                if (F1 < nr * 0.3f) col = rgb_scale(c3, 0.6f);
                if (bd < ew) col = rgb_mix(c2, col, edgeT * 0.5f);
                break;
            }
            case 8: {
                col = rgb_mix(c0, c4, clampf(fbm3(&k->nz, x / k->cs * 0.3f, y / k->cs * 0.3f, 8, 3, 0.6f) + 0.5f, 0, 1) * 0.5f);
                float ri = 0.17f + h * 0.08f, ro = ri + 0.12f + h2 * 0.05f;
                if (F1 < ro && F1 > ri && noise3(&k->nz, px * 3, py * 3, 1.7f) > -0.3f) col = c2;
                else if (F1 <= ri) col = c3;
                if (h2 > 0.8f && F1 < 0.12f) col = c2;
                col = rgb_scale(col, 1 + grain);
                break;
            }
            default: {
                rgb pick = h < 0.25f ? c0 : (h < 0.5f ? c1 : (h < 0.75f ? c3 : c4));
                if (bd < ew) {
                    col = rgb_scale(c2, 1 + noise3(&k->nz, x * 0.6f, y * 0.6f, 4.4f) * 0.15f);
                    col = rgb_mix(col, RGB3(0, 0, 0), (1 - edgeT) * 0.25f);
                } else {
                    float dome = sqrtf(clampf((bd - ew) / 0.35f, 0, 1));
                    col = rgb_scale(pick, 0.55f + 0.4f * dome + bev * 0.2f * k->shading + grain);
                }
            }
        }
        k->out[(size_t)y * W + x] = pack_srgb(col);
    }
}

int nature_voronoi(const fc_nctx *c, uint32_t *out) {
    vorctx k;
    memset(&k, 0, sizeof k);
    k.c = c;
    noise_init(&k.nz, c->seed);
    k.out = out;
    k.cells = (float)P(c, "cells", 150);
    if (k.cells < 2) k.cells = 2;
    k.jitter = (float)P(c, "jitter", 0.9); k.ew = (float)P(c, "edgeWidth", 0.06); k.rough = (float)P(c, "roughness", 0.25);
    k.shading = (float)P(c, "shading", 0.7); k.cvar = (float)P(c, "colorVariation", 0.5);
    k.mode = c->mode; k.hex = c->mode == 6 || c->mode == 2;
    k.cs = sqrtf((float)c->w * c->h / k.cells);
    fc_parallel_for(c->h, vor_row, &k);
    return 1;
}

// ================= 渦巻き（貝・銀河・台風・渦潮） =================
typedef struct { const fc_nctx *c; fc_noise nz; uint32_t *out; float arms, twist, ns, R; int oct, mode; } spctx;

static void sp_row(void *cp, int y) {
    spctx *k = (spctx *)cp;
    int W = k->c->w, H = k->c->h;
    rgb bg = PAL(k->c, 0), c1 = PAL(k->c, 1), c2 = PAL(k->c, 2), c3 = PAL(k->c, 3), c4 = PAL(k->c, 4), c5 = PAL(k->c, 5);
    for (int x = 0; x < W; x++) {
        float px = (x - W * 0.5f) / k->R, py = (y - H * 0.5f) / k->R;
        if (k->mode == 3) py /= 0.62f;   // 銀河は傾けて見る
        float r = sqrtf(px * px + py * py), phi = atan2f(py, px);
        float lr = logf(fmaxf(r, 0.01f)), al = k->twist * lr;
        float qx = px * cosf(al) - py * sinf(al), qy = px * sinf(al) + py * cosf(al);
        float wave = 0.5f + 0.5f * cosf(k->arms * (phi - al));
        rgb col;
        if (k->mode == 3) {
            col = bg;
            float st = hash2i(x, y, k->c->seed);
            if (st > 0.998f) col = rgb_add(col, rgb_scale(RGB3(1, 1, 1), (st - 0.998f) * 400));
            float disk = expf(-r * 2.4f);
            float a = powf(wave, 2.5f);
            float n = fbm3(&k->nz, qx * 5, qy * 5, 0.5f, k->oct, 0.55f) * k->ns;
            float dens = clampf((a * 0.85f + 0.15f) * disk * (1 + n * 1.2f), 0, 2);
            col = rgb_add(col, rgb_scale(c2, dens * 1.3f));
            float bulge = expf(-r * r * 22);
            col = rgb_add(col, rgb_scale(c1, bulge * 1.7f + disk * 0.3f));
            float lane = powf(0.5f + 0.5f * cosf(k->arms * (phi - al) + 0.8f), 8) * clampf(disk * 3, 0, 1);
            lane *= 0.6f + 0.4f * (fbm3(&k->nz, qx * 9, qy * 9, 3, 4, 0.5f) * 0.5f + 0.5f);
            col = rgb_scale(col, 1 - lane * 0.6f);
            col = rgb_add(col, rgb_scale(c4, lane * 0.15f * disk));
            float knots = noise3(&k->nz, qx * 20, qy * 20, 2.2f);
            if (knots > 0.5f && a > 0.45f) col = rgb_add(col, rgb_scale(c3, (knots - 0.5f) * 2.5f * disk));
            col = rgb_add(col, rgb_scale(c5, powf(hash2i(x / 2, y / 2, k->c->seed + 5), 50) * a * disk * 2));
        } else if (k->mode == 4) {
            float s = fbm3(&k->nz, px * 2, py * 2, 4, 4, 0.6f);
            rgb sea = rgb_mix(c1, bg, clampf(s + 0.5f, 0, 1) * 0.6f);
            float land = fbm3(&k->nz, px * 1.1f + 5, py * 1.1f, 7.3f, 5, 0.55f);
            rgb base = land > 0.28f ? rgb_scale(c4, 0.8f + land * 0.4f) : sea;
            float n = fbm3(&k->nz, qx * 3, qy * 3, 1.1f, k->oct, 0.55f) * 0.5f + 0.5f;
            float fine = fbm3(&k->nz, qx * 12, qy * 12, 2.2f, 3, 0.5f);
            float cl = clampf(n + wave * 0.35f - r * 0.6f + 0.12f + fine * 0.08f, 0, 1);
            cl = smoothf(0.35f, 0.7f, cl);
            float eye = smoothf(0.03f, 0.08f, r), wall = expf(-powf((r - 0.09f) / 0.04f, 2)) * 0.6f;
            cl = clampf((cl + wall) * eye, 0, 1);
            float shade = 0.72f + 0.28f * (fbm3(&k->nz, qx * 6, qy * 6, 3.3f, 3, 0.6f) * 0.5f + 0.5f);
            col = rgb_mix(base, rgb_mix(c3, c2, shade), cl);
            col = rgb_mix(col, c5, clampf(cl * (1 - r) * 0.25f, 0, 1));
        } else {
            // 渦潮（上空から）：海面のうねり、渦に巻き込まれる泡の筋、中心のくぼみ
            float rr = fmaxf(r, 0.004f);
            // 対数らせん座標：渦に沿う向き u、横切る向き v
            float sp = phi + k->twist * 0.55f * logf(rr);
            float u = logf(rr) * 1.6f;
            // 角度方向は円周上でノイズを取り、継ぎ目が出ないようにする
            float cs_ = cosf(sp), sn_ = sinf(sp), ka = k->arms / 6.2832f;
            float wv = fbm3(&k->nz, u * 1.2f, cs_ * ka * 0.9f + 3.f, sn_ * ka * 0.9f, 4, 0.5f);
            // 泡の筋：らせんに沿って長く、横方向には細い
            float f1 = 1.f - fabsf(fbm3(&k->nz, u * 2.0f + wv * 0.6f, cs_ * ka * 9.f, sn_ * ka * 9.f + 5.5f, k->oct, 0.55f));
            float f2 = 1.f - fabsf(fbm3(&k->nz, u * 4.0f + wv, cs_ * ka * 22.f + 8.f, sn_ * ka * 22.f, 4, 0.5f));
            float streak = powf(f1, 7.f) * 1.3f + powf(f2, 10.f) * 0.7f;
            float ring = smoothf(0.06f, 0.2f, r) * (1.f - smoothf(0.55f, 1.1f, r));
            float patchy = smoothf(-0.15f, 0.35f, fbm3(&k->nz, u * 0.8f, cs_ * ka * 2.f, sn_ * ka * 2.f + 9.9f, 3, 0.5f));
            float foam = clampf(streak * ring * (0.35f + 0.9f * patchy) * k->ns * 1.6f, 0, 1);
            // 周りの海：小さな波の陰影と、湧き上がる明るい潮
            float gx = px * 9.f, gy = py * 9.f;
            float hN = fbm3(&k->nz, gx + 0.05f, gy, 1.5f, 5, 0.5f) - fbm3(&k->nz, gx - 0.05f, gy, 1.5f, 5, 0.5f);
            float waveShade = clampf(0.5f + hN * 3.f, 0, 1);
            float boil = smoothf(0.1f, 0.6f, fbm3(&k->nz, px * 2.2f, py * 2.2f, 6.6f, 4, 0.55f)) * (1.f - ring * 0.5f);
            rgb sea = rgb_mix(c1, c5, 0.25f + 0.35f * boil);
            sea = rgb_mix(sea, c2, 0.15f * (fbm3(&k->nz, qx * 2, qy * 2, 2.4f, 4, 0.5f) * 0.5f + 0.5f));
            sea = rgb_scale(sea, 0.82f + 0.3f * waveShade);
            // 中心のくぼみ：暗く、手前側の斜面に光
            float funnel = expf(-r * r / 0.012f);
            float slopeLit = clampf(0.5f - (px * 0.6f + py * 0.8f) / (rr + 0.05f) * 0.5f, 0, 1);
            sea = rgb_mix(sea, rgb_mix(bg, c2, slopeLit * 0.5f), funnel * 0.9f);
            col = rgb_mix(sea, c3, foam);
            // 泡の影の筋（泡のすぐ外側の濃い色）
            col = rgb_scale(col, 1.f - 0.15f * powf(f1, 3.f) * ring * (1 - foam));
            // 太陽のきらめき
            float gl = powf(clampf(waveShade, 0, 1), 12.f) * (hash2i(x, y, k->c->seed + 3) > 0.7f ? 1.f : 0.f);
            col = rgb_add(col, rgb_scale(RGB3(1, 1, 1), gl * 0.25f * (1 - foam)));
        }
        k->out[(size_t)y * W + x] = pack_srgb(col);
    }
}

static void shell(const fc_nctx *c, fc_canvas *cv) {
    int W = cv->w, H = cv->h;
    fc_rng rng = rng_make(c->seed);
    canvas_vgradient(cv, rgb_mix(PAL(c, 0), RGB3(1, 1, 1), 0.08f), rgb_scale(PAL(c, 0), 0.6f), 1);
    float b = fmaxf(0.03f, (float)P(c, "growth", 0.18));
    float turns = fmaxf(1, (float)P(c, "turns", 3));
    int chambers = (int)P(c, "chambers", 28);
    float size = (float)P(c, "size", 0.9), ns = (float)P(c, "noise", 0.6);
    int mode = c->mode;
    float thMax = turns * 6.2832f;
    float mnx = 1e9f, mxx = -1e9f, mny = 1e9f, mxy = -1e9f;
    for (float th = thMax - 6.2832f; th <= thMax; th += 0.02f) {
        float r = expf(b * th), x = cosf(th) * r, y = sinf(th) * r;
        mnx = fminf(mnx, x); mxx = fmaxf(mxx, x); mny = fminf(mny, y); mxy = fmaxf(mxy, y);
    }
    float s = fminf(W / (mxx - mnx), H / (mxy - mny)) * 0.88f * size;
    float ox = W / 2.f - (mnx + mxx) / 2 * s, oy = H / 2.f - (mny + mxy) / 2 * s;
#define SX(th, k) (ox + cosf(th) * expf(b * (th)) * (k) * s)
#define SY(th, k) (oy - sinf(th) * expf(b * (th)) * (k) * s)
    int np = 0;
    float *poly = (float *)malloc(sizeof(float) * 2 * 800);
    for (int i = 0; i < 700; i++) {
        float th = thMax - 6.2832f + 6.2832f * i / 699.f;
        float j = 1 + ns * 0.004f * rng_gauss(&rng);
        poly[2 * np] = SX(th, j); poly[2 * np + 1] = SY(th, j); np++;
    }
    // 影
    fc_canvas *sh = canvas_new(W, H);
    float *ps = (float *)malloc(sizeof(float) * 2 * (size_t)np);
    for (int i = 0; i < np; i++) { ps[2 * i] = poly[2 * i] + H * 0.015f; ps[2 * i + 1] = poly[2 * i + 1] + H * 0.02f; }
    fill_polygon(sh, ps, np, RGB3(1, 1, 1), 1, NULL, NULL);
    canvas_blur(sh, H * 0.02f);
    for (size_t i = 0; i < (size_t)W * H; i++) { float a = sh->px[3 * i] * 0.5f; for (int ch = 0; ch < 3; ch++) cv->px[3 * i + ch] *= 1 - a; }
    canvas_free(sh);
    free(ps);
    // 殻本体：半径で色を変える
    fc_canvas *body = canvas_new(W, H);
    float Rmax = expf(b * thMax) * s;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float d = sqrtf((x - ox) * (x - ox) + (y - oy) * (y - oy)) / Rmax;
            rgb col = d < 0.6f ? rgb_mix(PAL(c, 1), PAL(c, 2), d / 0.6f) : rgb_mix(PAL(c, 2), PAL(c, 3), (d - 0.6f) / 0.4f);
            float th = atan2f(-(y - oy), x - ox);
            float lit = 0.85f + 0.25f * cosf(th - 2.3f) * d;
            canvas_set(body, x, y, rgb_scale(col, lit));
        }
    fc_canvas *mask = canvas_new(W, H);
    fill_polygon(mask, poly, np, RGB3(1, 1, 1), 1, NULL, NULL);
    // 模様
    if (mode == 0) {
        for (int k = 0; k < 16; k++) {
            float t0 = thMax - 6.2832f + k / 16.f * 6.2832f * 0.7f;
            float ax = SX(t0, 1), ay = SY(t0, 1);
            float bx = SX(t0 - 6.2832f, 1), by = SY(t0 - 6.2832f, 1);
            float mx = ax + (bx - ax) * 0.45f, my = ay + (by - ay) * 0.45f;
            int seg = 12;
            float px = ax, py = ay;
            for (int q = 1; q <= seg; q++) {
                float tt = (float)q / seg;
                float x = ax + (mx - ax) * tt + sinf(tt * 3.1416f) * expf(b * t0) * s * 0.06f, y = ay + (my - ay) * tt;
                draw_capsule(body, px, py, x, y, expf(b * t0) * s * 0.03f * (1 - tt * 0.6f), expf(b * t0) * s * 0.03f * (1 - tt * 0.6f), PAL(c, 5), 0.85f, 0);
                px = x; py = y;
            }
        }
        if (chambers > 0) {
            float dth = turns * 6.2832f / chambers;
            for (float t = thMax - 0.6f; t > 6.2832f; t -= dth) {
                float ax = SX(t, 1), ay = SY(t, 1), bx = SX(t - 6.2832f, 1), by = SY(t - 6.2832f, 1);
                float cx = SX(t - 0.35f, 0.82f), cy = SY(t - 0.35f, 0.82f);
                int seg = 16;
                float px = ax, py = ay;
                for (int q = 1; q <= seg; q++) {
                    float u = (float)q / seg, v = 1 - u;
                    float x = v * v * ax + 2 * u * v * cx + u * u * bx, y = v * v * ay + 2 * u * v * cy + u * u * by;
                    draw_capsule(body, px, py, x, y, fmaxf(0.8f, expf(b * t) * s * 0.012f), fmaxf(0.8f, expf(b * t) * s * 0.012f), PAL(c, 4), 0.9f, 0);
                    px = x; py = y;
                }
            }
        }
    } else if (mode == 1) {
        int k = 0;
        for (float t = thMax; t > 0.5f; t -= fmaxf(0.03f, 0.12f - b * 0.1f), k++) {
            float ax = SX(t, 1), ay = SY(t, 1), bx = SX(t - 6.2832f, 1), by = SY(t - 6.2832f, 1);
            draw_capsule(body, ax, ay, bx, by, fmaxf(0.8f, expf(b * t) * s * 0.012f), fmaxf(0.5f, expf(b * t) * s * 0.006f), k % 2 ? PAL(c, 4) : rgb_scale(PAL(c, 3), 0.8f), 0.55f, 0);
        }
    } else {
        float fr[3] = {0.3f, 0.55f, 0.8f};
        int ci[3] = {3, 5, 3};
        for (int q = 0; q < 3; q++) {
            float kk = expf(-6.2832f * b * (1 - fr[q]));
            float px = SX(0.5f, kk), py = SY(0.5f, kk);
            for (float t = 0.52f; t <= thMax; t += 0.02f) {
                float x = SX(t, kk), y = SY(t, kk);
                draw_capsule(body, px, py, x, y, Rmax * 0.012f * expf(b * (t - thMax)) * 3, Rmax * 0.012f * expf(b * (t - thMax)) * 3, PAL(c, ci[q]), 0.8f, 0);
                px = x; py = y;
            }
        }
        for (float t = thMax; t > 0.5f; t -= 0.05f)
            draw_capsule(body, SX(t, 1), SY(t, 1), SX(t - 6.2832f, 1), SY(t - 6.2832f, 1), 0.5f, 0.5f, PAL(c, 4), 0.18f, 0);
    }
    // 内側の巻き線
    float px = SX(0.2f, 1), py = SY(0.2f, 1);
    for (float t = 0.21f; t <= thMax - 6.2832f; t += 0.01f) {
        float x = SX(t, 1), y = SY(t, 1);
        draw_capsule(body, px, py, x, y, fmaxf(0.8f, Rmax * 0.006f), fmaxf(0.8f, Rmax * 0.006f), PAL(c, 4), 0.95f, 0);
        px = x; py = y;
    }
    for (size_t i = 0; i < (size_t)W * H; i++) {
        float a = mask->px[3 * i];
        for (int ch = 0; ch < 3; ch++) cv->px[3 * i + ch] = cv->px[3 * i + ch] * (1 - a) + body->px[3 * i + ch] * a;
    }
    canvas_free(mask);
    canvas_free(body);
    free(poly);
#undef SX
#undef SY
}

int nature_spiral(const fc_nctx *c, uint32_t *out) {
    if (c->mode <= 2) {
        fc_canvas *cv = canvas_new(c->w, c->h);
        shell(c, cv);
        canvas_to_rgbx(cv, out);
        canvas_free(cv);
        return 1;
    }
    spctx k;
    memset(&k, 0, sizeof k);
    k.c = c;
    noise_init(&k.nz, c->seed);
    k.out = out;
    k.arms = (float)(int)P(c, "arms", 2);
    if (k.arms < 1) k.arms = 1;
    k.twist = (float)P(c, "twist", 1) * 3;
    k.ns = (float)P(c, "noise", 0.6);
    k.R = (c->w < c->h ? c->w : c->h) * 0.48f * (float)P(c, "size", 0.9);
    k.oct = (int)P(c, "detail", 6);
    k.mode = c->mode;
    fc_parallel_for(c->h, sp_row, &k);
    return 1;
}

// ================= 天体 =================
typedef struct { float cx, cy, cz, rad, cosLim; } crater_t;
typedef struct {
    const fc_nctx *c; fc_noise nz; uint32_t *out;
    float R, L[3], scale, sea, cloud, bands, atm, tilt; int oct, mode;
    crater_t *cr; int ncr;
} plctx;

static void pl_row(void *cp, int y) {
    plctx *k = (plctx *)cp;
    int W = k->c->w, H = k->c->h;
    rgb space = PAL(k->c, 0), c1 = PAL(k->c, 1), c2 = PAL(k->c, 2), c3 = PAL(k->c, 3), c4 = PAL(k->c, 4), c5 = PAL(k->c, 5), c6 = PAL(k->c, 6), atmC = PAL(k->c, 7);
    rgb gas[6] = {c1, c2, c3, c4, c5, c6};
    float ct = cosf(k->tilt), st = sinf(k->tilt);
    for (int x = 0; x < W; x++) {
        float px = (x + 0.5f - W * 0.5f) / k->R, py = (H * 0.5f - y - 0.5f) / k->R;
        float r2 = px * px + py * py;
        rgb bg = space;
        float sh = hash2i(x, y, k->c->seed);
        if (sh > 0.9985f) bg = rgb_add(bg, rgb_scale(RGB3(1, 1, 1), (sh - 0.9985f) * 500));
        if (r2 > 1) {
            float d = sqrtf(r2) - 1;
            if (k->mode == 6) bg = rgb_add(bg, rgb_scale(atmC, expf(-d * 4) * 0.9f + expf(-d * 14) * 0.6f));
            else if (k->atm > 0) {
                float ls = clampf((px * k->L[0] + py * k->L[1]) / sqrtf(r2) * 0.7f + 0.45f, 0, 1);
                bg = rgb_add(bg, rgb_scale(atmC, expf(-d * 22 / fmaxf(k->atm, 0.05f)) * k->atm * ls));
            }
            k->out[(size_t)y * W + x] = pack_srgb(bg);
            continue;
        }
        float pz = sqrtf(1 - r2);
        float n[3] = {px, py, pz};
        float q[3] = {px * ct - py * st, px * st + py * ct, pz};
        float p3[3] = {q[0] * k->scale, q[1] * k->scale, q[2] * k->scale};
        float ns[3] = {n[0], n[1], n[2]};
        if (k->ncr > 0) {
            float g[3] = {0, 0, 0};
            for (int i = 0; i < k->ncr; i++) {
                crater_t *cr = &k->cr[i];
                float dt = n[0] * cr->cx + n[1] * cr->cy + n[2] * cr->cz;
                if (dt < cr->cosLim) continue;
                float d = acosf(fminf(1, dt)) / cr->rad;
                float dp = 0;
                if (d < 1) dp = 1.6f * d;
                else if (d < 1.6f) dp = -0.5f * (1 - (d - 1) / 0.6f);
                float tx = n[0] - cr->cx * dt, ty = n[1] - cr->cy * dt, tz = n[2] - cr->cz * dt;
                float tl = sqrtf(tx * tx + ty * ty + tz * tz);
                if (tl > 1e-6f) { tx /= tl; ty /= tl; tz /= tl; }
                g[0] += tx * dp * 0.35f; g[1] += ty * dp * 0.35f; g[2] += tz * dp * 0.35f;
            }
            ns[0] = n[0] - g[0]; ns[1] = n[1] - g[1]; ns[2] = n[2] - g[2];
            float l = sqrtf(ns[0] * ns[0] + ns[1] * ns[1] + ns[2] * ns[2]);
            ns[0] /= l; ns[1] /= l; ns[2] /= l;
        }
        rgb col;
        rgb emis = RGB3(0, 0, 0);
        float specM = 0;
        switch (k->mode) {
            case 0: {
                float e = fbm3(&k->nz, p3[0], p3[1], p3[2], k->oct, 0.55f) - k->sea;
                float lat = fabsf(q[1]);
                if (e < 0) { col = rgb_mix(c1, c2, clampf(1 + e * 4, 0, 1)); specM = 1; }
                else {
                    float dry = fbm3(&k->nz, p3[0] * 0.7f + 5, p3[1] * 0.7f, p3[2] * 0.7f, 3, 0.5f);
                    col = rgb_mix(c3, c4, clampf(e * 2.2f + dry * 0.6f + (1 - lat) * 0.1f, 0, 1));
                }
                if (lat + noise3(&k->nz, p3[0] * 3, p3[1] * 3, p3[2] * 3) * 0.06f > 0.84f) { col = c5; specM = 0; }
                float wx = fbm3(&k->nz, p3[0] * 0.8f, p3[1] * 0.8f, p3[2] * 0.8f + 3, 3, 0.5f);
                float cl = fbm3(&k->nz, p3[0] * 1.6f + wx, p3[1] * 3.0f, p3[2] * 1.6f, k->oct, 0.55f) * 0.5f + 0.5f;
                float a = smoothf(1 - k->cloud - 0.08f, 1 - k->cloud + 0.18f, cl);
                col = rgb_mix(col, c6, a);
                specM *= 1 - a;
                break;
            }
            case 1: {
                float mare = fbm3(&k->nz, p3[0] * 0.5f, p3[1] * 0.5f, p3[2] * 0.5f, 4, 0.6f);
                float det = fbm3(&k->nz, p3[0] * 4, p3[1] * 4, p3[2] * 4, k->oct, 0.55f);
                col = rgb_mix(rgb_mix(c2, c1, smoothf(0.0f, 0.25f, mare)), c3, clampf(det * 0.6f, 0, 0.35f));
                break;
            }
            case 2: {
                float e = fbm3(&k->nz, p3[0], p3[1], p3[2], k->oct, 0.55f);
                col = rgb_mix(rgb_mix(c2, c3, clampf(e + 0.5f, 0, 1)), c1, smoothf(0.1f, 0.4f, -e) * 0.7f);
                if (fabsf(q[1]) + noise3(&k->nz, p3[0] * 2, p3[1] * 2, p3[2] * 2) * 0.05f > 0.9f) col = c4;
                break;
            }
            case 3: {
                float tb = fbm3(&k->nz, p3[0] * 0.8f, p3[1] * 4.f, p3[2] * 0.8f, k->oct, 0.55f);
                float t = fractf_(q[1] * k->bands * 0.25f + tb * 0.45f + 0.5f);
                float fi = t * 6;
                int i0 = (int)fi % 6, i1 = (i0 + 1) % 6;
                col = rgb_mix(gas[i0], gas[i1], fi - floorf(fi));
                float sx = q[0] - 0.42f, sy = (q[1] + 0.3f) * 1.8f;
                float ds = sqrtf(sx * sx + sy * sy);
                if (ds < 0.18f && q[2] > 0) col = rgb_mix(col, RGB3(0.72f, 0.38f, 0.26f), (1 - ds / 0.18f) * 0.8f);
                break;
            }
            case 4: {
                float e = fbm3(&k->nz, p3[0], p3[1], p3[2], k->oct, 0.55f);
                col = rgb_mix(rgb_mix(c2, c3, clampf(e + 0.5f, 0, 1)), c1, smoothf(0.1f, 0.4f, -e) * 0.6f);
                float rd = ridged3(&k->nz, p3[0] * 2, p3[1] * 2, p3[2] * 2, 4, 0.55f);
                if (rd > 0.86f) col = rgb_mix(col, c4, (rd - 0.86f) * 7);
                specM = 0.4f;
                break;
            }
            case 5: {
                float e = fbm3(&k->nz, p3[0], p3[1], p3[2], k->oct, 0.55f);
                col = rgb_mix(c1, c2, clampf(e + 0.5f, 0, 1));
                float rd = ridged3(&k->nz, p3[0] * 1.5f, p3[1] * 1.5f, p3[2] * 1.5f, k->oct, 0.55f);
                float g = smoothf(0.78f, 0.97f, rd);
                emis = rgb_scale(rgb_mix(c3, c4, g), g * 1.4f);
                break;
            }
            default: {
                float g = fbm3(&k->nz, p3[0] * 6, p3[1] * 6, p3[2] * 6, k->oct, 0.55f) * 0.5f + 0.5f;
                rgb sc = rgb_mix(rgb_mix(c2, c3, g), c4, powf(g, 4));
                float sp = fbm3(&k->nz, p3[0] * 0.8f, p3[1] * 0.8f, p3[2] * 0.8f, 3, 0.6f);
                if (sp < -0.6f) sc = rgb_mix(c1, sc, clampf((sp + 0.7f) * 10, 0, 1));
                sc = rgb_scale(sc, 0.45f + 0.55f * powf(pz, 0.5f));
                k->out[(size_t)y * W + x] = pack_srgb(sc);
                continue;
            }
        }
        float diff = ns[0] * k->L[0] + ns[1] * k->L[1] + ns[2] * k->L[2];
        float lf = clampf(diff, 0, 1) * 0.97f + 0.03f;
        col = rgb_scale(col, lf);
        if (specM > 0) {
            float hx = k->L[0], hy = k->L[1], hz = k->L[2] + 1;
            float hl = sqrtf(hx * hx + hy * hy + hz * hz);
            float sp = powf(fmaxf(0, (n[0] * hx + n[1] * hy + n[2] * hz) / hl), 40) * 0.5f * specM;
            col = rgb_add(col, RGB3(sp, sp * 0.97f, sp * 0.9f));
        }
        if (k->atm > 0 && k->mode != 1) {
            float fres = powf(1 - pz, 2.5f) * k->atm;
            col = rgb_mix(col, atmC, clampf(fres * clampf(diff + 0.35f, 0, 1), 0, 1));
        }
        col = rgb_add(col, emis);
        k->out[(size_t)y * W + x] = pack_srgb(col);
    }
}

int nature_planet(const fc_nctx *c, uint32_t *out) {
    plctx k;
    memset(&k, 0, sizeof k);
    k.c = c;
    noise_init(&k.nz, c->seed);
    k.out = out;
    k.R = (float)P(c, "radius", 0.38) * (c->w < c->h ? c->w : c->h);
    float az = (float)(P(c, "lightAzimuth", 140) * M_PI / 180), el = (float)(P(c, "lightElevation", 25) * M_PI / 180);
    k.L[0] = cosf(el) * cosf(az); k.L[1] = cosf(el) * sinf(az); k.L[2] = sinf(el);
    k.scale = (float)P(c, "scale", 2); k.oct = (int)P(c, "detail", 7); k.sea = (float)P(c, "seaLevel", 0);
    k.cloud = (float)P(c, "cloudCover", 0.5); k.bands = (float)P(c, "bands", 14); k.atm = (float)P(c, "atmosphere", 0.6);
    k.tilt = (float)(P(c, "tilt", 15) * M_PI / 180); k.mode = c->mode;
    if (k.mode == 1 || k.mode == 2) {
        fc_rng r = rng_make(c->seed + 17);
        k.ncr = (int)(P(c, "craters", 0.3) * 200);
        k.cr = (crater_t *)malloc(sizeof(crater_t) * (size_t)(k.ncr + 1));
        for (int i = 0; i < k.ncr; i++) {
            float x = rng_gauss(&r), y = rng_gauss(&r), z = rng_gauss(&r), l = sqrtf(x * x + y * y + z * z) + 1e-6f;
            float u = rng_f(&r), rad = 0.012f + 0.16f * u * u * u;
            crater_t cc = {x / l, y / l, z / l, rad, cosf(fminf(3.14f, rad * 1.6f))};
            k.cr[i] = cc;
        }
    }
    fc_parallel_for(c->h, pl_row, &k);
    free(k.cr);
    return 1;
}
