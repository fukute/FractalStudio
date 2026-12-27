// 自然物：樹木・草・L-system・IFS（シダ）・葉序（花）
#include "fcore.h"
#include "fc_util.h"
#include "nature.h"
#include <stdio.h>

// ================= 共通：背景 =================
/// 空（かすかな雲）・遠景の林（空気遠近）・遠近法の草地
static void landscape_bg(fc_canvas *cv, const fc_nctx *c, rgb skyTop, rgb skyBot, rgb ground, float horizon, int hills) {
    int W = cv->w, H = cv->h;
    fc_noise nz;
    noise_init(&nz, c->seed + 101);
    int hy = (int)(H * horizon);
    float sc = 1.f / H;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            rgb col;
            float u = x * sc, v = y * sc;
            if (y < hy) {
                float t = powf((float)y / hy, 1.25f);
                col = rgb_mix(skyTop, skyBot, t);
                // 太陽側（左上）がわずかに明るい
                float sun = expf(-((u - 0.1f) * (u - 0.1f) + (v + 0.1f) * (v + 0.1f)) * 3.f);
                col = rgb_mix(col, RGB3(1.f, 0.98f, 0.94f), sun * 0.18f);
                // 薄い雲
                float cl = fbm3(&nz, u * 2.0f, v * 4.5f, 3.3f, 6, 0.55f) * 0.5f + 0.5f;
                float cm = smoothf(0.5f, 0.95f, cl) * (0.35f + 0.65f * (1 - t));
                col = rgb_mix(col, rgb_mix(RGB3(1, 1, 1), skyBot, 0.3f), cm * 0.32f);
            } else {
                // 地面：手前ほど模様が大きい（遠近法）
                float t = (float)(y - hy) / (H - hy + 1);
                float depth = 1.f / (t + 0.04f);
                float gx = (u - 0.5f) * depth, gz = depth;
                float n1 = fbm3(&nz, gx * 1.5f, gz * 1.5f, 0.5f, 5, 0.55f);
                float n2 = fbm3(&nz, gx * 9.f, gz * 9.f, 2.5f, 4, 0.5f) * (1 - smoothf(0.f, 0.15f, 0.15f - t));
                float blades = noise3(&nz, x * 0.9f, y * 0.25f, 7.7f) * smoothf(0.2f, 1.f, t);
                rgb gc = rgb_scale(ground, 0.78f + 0.18f * n1 + 0.08f * n2 + 0.07f * blades);
                // 色むら（乾いた所・濃い所）
                float patch = fbm3(&nz, gx * 0.6f, gz * 0.6f, 9.1f, 3, 0.5f);
                gc = rgb_mix(gc, rgb_mul(gc, RGB3(1.15f, 1.1f, 0.8f)), clampf(patch, 0, 1) * 0.5f);
                // 遠くは空の色でかすむ
                col = rgb_mix(rgb_mix(ground, skyBot, 0.5f), gc, smoothf(0, 0.35f, t));
                col = rgb_scale(col, 1.f - 0.12f * t);
            }
            canvas_set(cv, x, y, col);
        }
    }
    if (hills) {
        // 遠くの林：丸い樹冠の連なり（奥ほど青くかすむ）
        for (int L = 0; L < 3; L++) {
            float base = hy + 1.f;
            float amp = H * (0.018f + 0.016f * L);
            rgb hc = rgb_mix(rgb_scale(ground, 0.55f), skyBot, 0.72f - 0.2f * L);
            float crown = H * (0.006f + 0.004f * L);
            for (int x = 0; x < W; x++) {
                float hh = amp * (fbm3(&nz, x * sc * 2.5f, L * 5.f, 1.f, 4, 0.5f) * 0.5f + 0.6f);
                // 樹冠のこぶ
                float cx = x / crown;
                float bump = 0;
                for (int k = -1; k <= 1; k++) {
                    int ci = (int)floorf(cx) + k;
                    float h1 = hash2i(ci, L, c->seed + 7);
                    float d = (cx - (ci + 0.5f)) / (0.55f + 0.4f * h1);
                    if (fabsf(d) < 1) bump = fmaxf(bump, sqrtf(1 - d * d) * (0.6f + 0.8f * h1));
                }
                float top = base - hh - bump * crown * 1.2f;
                for (int y = (int)floorf(top); y <= hy + 1 && y < H; y++) {
                    if (y < 0) continue;
                    float a2 = clampf(y + 1 - top, 0, 1);
                    // 上側がわずかに明るい
                    float lit = 1.f + 0.12f * (1 - clampf((y - top) / (hh + crown + 1), 0, 1));
                    float tex = 0.92f + 0.08f * noise3(&nz, x * 0.3f, y * 0.3f, L * 3.f);
                    canvas_blend(cv, x, y, rgb_scale(hc, lit * tex), a2);
                }
            }
        }
    }
}

// ================= 樹木 =================
typedef struct { float x0, y0, x1, y1, r0, r1; int depth; float z; } tseg;
typedef struct { float x, y, r, rot, z, asp; rgb col; int kind; float nx, ny, nz; } tleaf;

typedef struct {
    fc_rng rng;
    tseg *seg; int nseg, capseg;
    tleaf *leaf; int nleaf, capleaf;
    int maxDepth, branches, mode, leafShape, sc;
    float spread, ratio, thickR, rnd, grav, leafDen, leafSize, fruit, unit;
    rgb leafc[3], flower;
    const fc_nctx *c;
    fc_pink pink;
    float fx;          // 1/f が有効なときの追加のゆらぎ（0 = 無効）
} tree_t;

/// ゆらぎ（1/f 有効時はピンクノイズ、無効時は一様乱数）-1..1
static inline float TF(tree_t *t) { return FLUCT(t->c, &t->pink, &t->rng); }

static void add_seg(tree_t *t, float x0, float y0, float x1, float y1, float r0, float r1, int d) {
    if (t->nseg >= t->capseg) {
        t->capseg = t->capseg ? t->capseg * 2 : 4096;
        t->seg = (tseg *)realloc(t->seg, sizeof(tseg) * (size_t)t->capseg);
    }
    tseg s = {x0, y0, x1, y1, r0, r1, d, 1e30f};
    t->seg[t->nseg++] = s;
}
static void add_leaf(tree_t *t, float x, float y, float r, float rot, float z, float asp, rgb col, int kind) {
    if (t->nleaf >= t->capleaf) {
        t->capleaf = t->capleaf ? t->capleaf * 2 : 8192;
        t->leaf = (tleaf *)realloc(t->leaf, sizeof(tleaf) * (size_t)t->capleaf);
    }
    tleaf l = {x, y, r, rot, z, asp, col, kind, 0, 0, 0};
    t->leaf[t->nleaf++] = l;
}

static rgb pick_leaf(tree_t *t) {
    // 3色の間の中間色も使い、色相・彩度・明度を少しずつ変える（色数を増やす）
    int a = rng_int(&t->rng, 3), b = rng_int(&t->rng, 3);
    rgb col = rgb_mix(t->leafc[a], t->leafc[b], rng_f(&t->rng));
    col = rgb_scale(col, rng_range(&t->rng, 0.85f, 1.12f));
    return rgb_vary(t->c, col, &t->rng);
}

/// 葉の房（枝先）
static void leaf_cluster(tree_t *t, float x, float y, float rad, float dirAng) {
    if (t->leafDen <= 0) return;
    int n = (int)(t->leafDen * 14 + 2);
    float lr = t->unit * 0.0085f * t->leafSize;
    for (int k = 0; k < n; k++) {
        float a = rng_f(&t->rng) * 6.2832f;
        float rr = sqrtf(rng_f(&t->rng)) * rad;
        float px = x + cosf(a) * rr, py = y + sinf(a) * rr * 0.85f;
        float z = rng_range(&t->rng, -1, 1);
        int kind = 0;
        rgb col = pick_leaf(t);
        float asp = 0.5f, r = lr * rng_range(&t->rng, 0.7f, 1.2f);
        float rot = dirAng + rng_range(&t->rng, -1.2f, 1.2f);
        if (t->mode == 4 && rng_f(&t->rng) < 0.8f) { kind = 1; col = rgb_scale(t->flower, rng_range(&t->rng, 0.92f, 1.06f)); asp = 1; r *= 0.75f; }
        else if (t->fruit > 0 && rng_f(&t->rng) < t->fruit * 0.06f) { kind = 2; col = t->flower; asp = 1; r *= 1.1f; }
        if (t->mode == 1) { asp = 0.28f; r *= 0.9f; rot = dirAng + rng_range(&t->rng, -0.6f, 0.6f); }
        if (t->mode == 8) { asp = 0.3f; rot = rng_range(&t->rng, -0.2f, 0.2f); py = y + (py - y) * 0.35f; }
        add_leaf(t, px, py, r, rot, z, asp, col, kind);
    }
}

/// 枝を数節に分けて少し曲げながら伸ばす。角度 a は 0=上、正=右
static void branch(tree_t *t, float x, float y, float a, float len, float r, int depth, int nOverride, float spOverride) {
    if (len < 0.6f) return;
    if (t->nseg > 300000) return;
    int sub = depth >= t->maxDepth - 1 ? 4 : 3;
    float cx = x, cy = y, ca = a, cr = r;
    float rEnd = r * t->thickR;
    for (int s = 0; s < sub; s++) {
        ca += TF(t) * (0.12f * (0.4f + t->rnd) + 0.05f * t->fx);
        ca += -t->grav * 0.05f * sinf(ca) * (1.f + (t->maxDepth - depth) * 0.15f);
        float l = len / sub * (1.f + TF(t) * 0.25f * t->fx);
        float nx = cx + sinf(ca) * l, ny = cy + cosf(ca) * l;
        float nr = r + (rEnd - r) * (s + 1) / sub;
        add_seg(t, cx, cy, nx, ny, cr, nr, depth);
        cx = nx; cy = ny; cr = nr;
    }
    int leafDepth = t->leafDen > 0.55f ? 2 : 1;
    if (depth <= leafDepth) leaf_cluster(t, cx, cy, fmaxf(len * 0.7f, t->unit * 0.02f), ca);
    if (t->mode == 3 && depth <= 2) {
        // 柳：垂れ下がる枝
        int strands = 2 + rng_int(&t->rng, 3);
        for (int k = 0; k < strands; k++) {
            float sl = t->unit * rng_range(&t->rng, 0.12f, 0.35f);
            float sx = cx, sy = cy, sw = rng_range(&t->rng, -0.12f, 0.12f);
            for (int q = 0; q < 12; q++) {
                float tt = (q + 1) / 12.f;
                float nx = cx + sw * sl * tt * tt + sinf(q * 0.7f + k) * t->unit * 0.002f, ny = cy - sl * tt;
                add_seg(t, sx, sy, nx, ny, t->unit * 0.0012f, t->unit * 0.0008f, 0);
                if (t->leafDen > 0) {
                    add_leaf(t, nx, ny, t->unit * 0.006f * t->leafSize, 1.5708f + sw, rng_range(&t->rng, -1, 1), 0.28f, pick_leaf(t), 0);
                    add_leaf(t, nx + t->unit * 0.004f, ny, t->unit * 0.005f * t->leafSize, 1.3f, rng_range(&t->rng, -1, 1), 0.28f, pick_leaf(t), 0);
                }
                sx = nx; sy = ny;
            }
        }
    }
    if (depth == 0) return;
    int n = nOverride > 0 ? nOverride : t->branches;
    if (nOverride <= 0 && rng_f(&t->rng) < t->rnd * 0.35f) n += rng_f(&t->rng) < 0.5f ? -1 : 1;
    if (nOverride <= 0 && t->fx > 0) n += (int)lrintf(TF(t) * t->fx * 1.3f);
    if (n < 1) n = 1;
    float sp = spOverride > 0 ? spOverride : t->spread;
    float rc = rEnd * powf(1.f / n, 0.35f);
    for (int i = 0; i < n; i++) {
        float f = n == 1 ? 0 : (float)i / (n - 1) - 0.5f;
        float na = ca + sp * f * 2.f * (1.f + TF(t) * 0.25f * t->fx) + rng_range(&t->rng, -1, 1) * sp * (0.45f * t->rnd + 0.25f * t->fx);
        if (n == 1) na += TF(t) * sp * 0.5f;
        float nl = len * t->ratio * (1 + TF(t) * (0.3f * t->rnd + 0.35f * t->fx));
        branch(t, cx, cy, na, nl, rc, depth - 1, nOverride, spOverride);
    }
    // 途中から出る小枝
    if (depth >= 2 && rng_f(&t->rng) < 0.35f + t->rnd * 0.3f) {
        float side = rng_f(&t->rng) < 0.5f ? -1.f : 1.f;
        float mx = (x + cx) * 0.5f, my = (y + cy) * 0.5f;
        branch(t, mx, my, ca + side * sp * 1.2f, len * t->ratio * 0.6f, rEnd * 0.6f, depth - 2, nOverride, spOverride);
    }
}

static void needle_clump(tree_t *t, float x, float y, float ang, float len) {
    // 枝に沿った針葉の塊
    int n = (int)(4 + t->leafDen * 8);
    for (int k = 0; k < n; k++) {
        float tt = rng_f(&t->rng);
        float px = x + sinf(ang) * len * tt + rng_range(&t->rng, -1, 1) * len * 0.12f;
        float py = y + cosf(ang) * len * tt + rng_range(&t->rng, -1, 1) * len * 0.12f - len * 0.08f;
        float r = t->unit * 0.012f * t->leafSize * rng_range(&t->rng, 0.6f, 1.2f);
        add_leaf(t, px, py, r, ang + 1.5708f + rng_range(&t->rng, -0.4f, 0.4f), rng_range(&t->rng, -1, 1), 0.4f, pick_leaf(t), 0);
    }
}

static void conifer(tree_t *t, float bx, float by, float height, float trunkW) {
    float topx = bx + rng_range(&t->rng, -0.01f, 0.01f) * height;
    add_seg(t, bx, by, topx, by + height, trunkW, trunkW * 0.08f, t->maxDepth + 1);
    int levels = 22 + t->maxDepth * 5;
    float coneW = height * 0.30f * (t->ratio / 0.7f);
    for (int k = 0; k < levels; k++) {
        float f = (float)k / levels;
        float y = by + height * (0.08f + 0.9f * f);
        float tx = bx + (topx - bx) * (y - by) / height;
        float len = coneW * powf(1 - f, 1.05f) * (0.95f + 0.15f * TF(t)) * (1.f + 0.3f * t->fx * TF(t)) + height * 0.015f;
        int nb = 2 + rng_int(&t->rng, 2);
        for (int b = 0; b < nb; b++) {
            float az = rng_f(&t->rng) * 6.2832f;
            float proj = fabsf(cosf(az)) * 0.75f + 0.25f;
            float side = cosf(az) >= 0 ? 1.f : -1.f;
            float droop = 0.25f - t->grav * 0.35f + 0.25f * t->fx * TF(t);
            float ang = side * (1.5708f + droop + rng_range(&t->rng, -0.1f, 0.1f));
            float L = len * proj;
            float ex = tx + sinf(ang) * L, ey = y + cosf(ang) * L;
            add_seg(t, tx, y, ex, ey, trunkW * 0.18f * (1 - f) + 0.5f, 0.4f, 2);
            int clumps = 3 + (int)(L / (t->unit * 0.03f));
            for (int q = 0; q < clumps; q++) {
                float tt = (q + 0.5f) / clumps;
                float cx = tx + (ex - tx) * tt, cy = y + (ey - y) * tt;
                float sl = L * 0.35f * (1.1f - tt);
                needle_clump(t, cx, cy, ang + side * rng_range(&t->rng, -0.5f, 0.5f), sl + t->unit * 0.01f);
            }
            needle_clump(t, ex, ey, ang, t->unit * 0.02f);
        }
    }
    // 先端
    for (int q = 0; q < 6; q++) needle_clump(t, topx, by + height * (0.95f + q * 0.01f), rng_range(&t->rng, -0.4f, 0.4f), t->unit * 0.02f);
}

static void palm(tree_t *t, float bx, float by, float height, float trunkW, fc_canvas *cv, int H) {
    float lean = rng_range(&t->rng, -0.25f, 0.25f) * height * (0.4f + t->rnd);
    float p0x = bx, p0y = by, p2x = bx + lean, p2y = by + height, p1x = bx + lean * 0.05f, p1y = by + height * 0.55f;
    float px = p0x, py = p0y;
    int segs = 40;
    for (int i = 1; i <= segs; i++) {
        float s = (float)i / segs, u = 1 - s;
        float x = u * u * p0x + 2 * u * s * p1x + s * s * p2x, y = u * u * p0y + 2 * u * s * p1y + s * s * p2y;
        add_seg(t, px, py, x, y, trunkW * (1 - (s - 1.f / segs) * 0.4f), trunkW * (1 - s * 0.4f), i % 2 ? 9 : 8);
        px = x; py = y;
    }
    int n = t->branches * 4 + 2;
    if (n < 7) n = 7;
    if (n > 18) n = 18;
    for (int k = 0; k < n; k++) {
        float phi = -2.9f + 5.8f * k / (n - 1) + TF(t) * (0.1f + 0.25f * t->fx);
        float L = height * 0.45f * (t->ratio / 0.72f) * (0.95f + 0.15f * TF(t)) * (1.f + 0.25f * t->fx * TF(t));
        float droop = 0.65f - t->grav * 0.3f;
        float lx = p2x, ly = p2y;
        int steps = 24;
        for (int i = 1; i <= steps; i++) {
            float s = (float)i / steps;
            float x = p2x + sinf(phi) * L * s;
            float y = p2y + cosf(phi) * L * s - droop * L * s * s * (0.35f + 0.65f * fabsf(sinf(phi)));
            add_seg(t, lx, ly, x, y, t->unit * 0.0035f * (1 - s * 0.7f), t->unit * 0.0035f * (1 - s * 0.7f), 1);
            float dx = x - lx, dy = y - ly, dl = sqrtf(dx * dx + dy * dy) + 1e-6f;
            float nx = -dy / dl, ny = dx / dl;
            float ll = L * 0.2f * powf(sinf(3.1416f * s), 0.6f);
            if (i > 1) {
                for (int sd = -1; sd <= 1; sd += 2) {
                    float ex = x + nx * sd * ll * 0.7f + dx / dl * ll * 0.25f, ey = y + ny * sd * ll * 0.7f - ll * 0.55f;
                    float mx = (x + ex) * 0.5f, my = (y + ey) * 0.5f;
                    float ang = atan2f(ex - x, ey - y);
                    add_leaf(t, mx, my, ll * 0.5f, -ang + 1.5708f, rng_range(&t->rng, -1, 1), 0.12f, pick_leaf(t), 0);
                }
            }
            lx = x; ly = y;
        }
    }
    if (t->fruit > 0) {
        int cnt = (int)(t->fruit * 8) + 1;
        for (int k = 0; k < cnt; k++)
            add_leaf(t, p2x + rng_range(&t->rng, -1, 1) * trunkW, p2y - rng_range(&t->rng, 0.2f, 1.2f) * trunkW, trunkW * 0.5f, 0, 1, 1, t->flower, 2);
    }
    (void)cv; (void)H;
}


// ---------- 空間コロニー化（Runions ほか 2007）による樹形 ----------
typedef struct { float x, y, z; int parent, lastChild; float r; int nch; } scnode;
typedef struct { int n; float cx[10], cy[10], cz[10], rx[10], ry[10], rz[10]; } scenv;

static int sc_inside(const scenv *e, const fc_noise *nz, float rnd, float x, float y, float z) {
    for (int i = 0; i < e->n; i++) {
        float dx = (x - e->cx[i]) / e->rx[i], dy = (y - e->cy[i]) / e->ry[i], dz = (z - e->cz[i]) / e->rz[i];
        float q = dx * dx + dy * dy + dz * dz;
        float lim = 1.f + rnd * 0.35f * noise3(nz, x * 0.02f, y * 0.02f, z * 0.02f + i);
        if (q < lim * lim) return 1;
    }
    return 0;
}

static void sc_tree(tree_t *t, const fc_nctx *c, float bx, float groundY, float trunkLen, float trunkW, int W) {
    fc_noise nz;
    noise_init(&nz, c->seed + 31);
    float ang = t->spread * 180.f / 3.14159f;
    // ---- 樹冠の形（いくつかの楕円体の和）----
    scenv e;
    memset(&e, 0, sizeof e);
    float top = groundY + t->unit * 0.80f * (0.75f + 0.35f * t->ratio / 0.72f);
    float bot = groundY + trunkLen * 0.7f;
    float ry = (top - bot) * 0.5f;
    float rx = ry * clampf(0.75f + (ang - 20.f) / 40.f, 0.5f, 1.6f) * (1.f - t->grav * 0.22f);
    ry *= 1.f + t->grav * 0.15f;
    float cy = bot + ry;
    if (t->mode == 8) {            // アカシア：平たい傘形
        ry = t->unit * 0.11f; rx = t->unit * 0.42f; cy = groundY + t->unit * 0.62f;
    } else if (t->mode == 6) {     // 低木：地面から半球
        ry = t->unit * 0.2f; rx = t->unit * 0.32f; cy = groundY + ry * 0.75f;
    }
    int shape = (int)P(c, "crownShape", 0);
    if (t->mode == 8 || t->mode == 6) shape = 0;
    if (shape == 1) { rx *= 1.35f; ry *= 0.85f; cy = bot + ry; }
    if (shape == 3) { rx *= 0.62f; ry *= 1.08f; cy = bot + ry; }
    if (rx > W * 0.46f) rx = W * 0.46f;
    float rz = rx * 0.9f;
    e.n = 0;
    if (shape == 2) {
        // 盃状（ケヤキ）：上ほど広がる房を積む
        for (int i = 0; i < 9; i++) {
            float f = 0.15f + 0.85f * (i / 8.f);
            float th = rng_f(&t->rng) * 6.2832f;
            float off = rx * 0.62f * f;
            e.cx[e.n] = bx + cosf(th) * off; e.cz[e.n] = sinf(th) * off * 0.9f; e.cy[e.n] = bot + ry * 2.f * (0.25f + 0.65f * f);
            float k = 0.3f + 0.22f * f;
            e.rx[e.n] = rx * k; e.ry[e.n] = ry * k * 0.9f; e.rz[e.n] = rz * k; e.n++;
        }
    } else if (shape == 4) {
        // 段状（松・盆栽）：横に平たい葉の塊がいくつか
        int pads = 5 + rng_int(&t->rng, 3);
        for (int i = 0; i < pads && e.n < 10; i++) {
            float f = (i + 0.5f) / pads;
            float side = (i & 1) ? 1.f : -1.f;
            e.cx[e.n] = bx + side * rx * rng_range(&t->rng, 0.15f, 0.7f) * (1.1f - f * 0.6f);
            e.cy[e.n] = bot + ry * 2.f * f * 0.95f;
            e.cz[e.n] = rng_range(&t->rng, -0.4f, 0.4f) * rz;
            float k = rng_range(&t->rng, 0.3f, 0.45f) * (1.15f - f * 0.4f);
            e.rx[e.n] = rx * k; e.ry[e.n] = ry * 0.2f; e.rz[e.n] = rz * k; e.n++;
        }
    } else {
        e.cx[0] = bx; e.cy[0] = cy; e.cz[0] = 0; e.rx[0] = rx * 0.82f; e.ry[0] = ry * 0.82f; e.rz[0] = rz * 0.82f;
        e.n = 1;
        int lobes = 3 + (int)(t->rnd * 5) + (shape == 5 ? 3 : 0);
        for (int i = 0; i < lobes && e.n < 10; i++) {
            float th = rng_f(&t->rng) * 6.2832f, ph = rng_range(&t->rng, shape == 1 ? -0.3f : -0.2f, shape == 1 ? 0.6f : 1.2f);
            float dx = cosf(th) * cosf(ph), dy = sinf(ph), dz = sinf(th) * cosf(ph);
            float k = (0.49f + 0.11f * TF(t) + 0.1f * t->fx * TF(t)) * (shape == 5 ? 0.8f : 1.f);
            float spread = shape == 5 ? 0.75f : 0.58f;
            e.cx[e.n] = bx + dx * rx * spread; e.cy[e.n] = cy + dy * ry * 0.5f; e.cz[e.n] = dz * rz * spread;
            e.rx[e.n] = rx * k; e.ry[e.n] = ry * k * (t->mode == 8 ? 0.8f : 1.f); e.rz[e.n] = rz * k;
            if (e.cy[e.n] - e.ry[e.n] < bot - ry * 0.1f && t->mode != 6) e.cy[e.n] = bot + e.ry[e.n] * 0.9f;
            e.n++;
        }
    }
    // ---- 誘引点 ----
    int N = (int)(250.f * powf(1.35f, (float)t->maxDepth));
    if (N < 300) N = 300;
    if (N > 6000) N = 6000;
    if (t->mode == 5) N = N * 4 / 5;
    float *ax = (float *)malloc(sizeof(float) * N * 3);
    int na = 0, tries = 0;
    float bx0 = bx - rx * 1.5f, bx1 = bx + rx * 1.5f, by0 = bot - ry * 0.4f, by1 = top + ry * 0.4f;
    if (t->mode == 6) by0 = groundY;
    while (na < N && tries < N * 60) {
        tries++;
        float x = rng_range(&t->rng, bx0, bx1), y = rng_range(&t->rng, by0, by1), z = rng_range(&t->rng, -rz * 1.5f, rz * 1.5f);
        if (y < groundY + 2) continue;
        if (!sc_inside(&e, &nz, t->rnd, x, y, z)) continue;
        // 葉の塊とすき間（ノイズで密度を変える）
        float dn = fbm3(&nz, x * 0.025f, y * 0.025f, z * 0.025f + 3.f, 3, 0.5f) * 0.5f + 0.5f;
        if (rng_f(&t->rng) > dn * dn * 2.2f) continue;
        ax[3 * na] = x; ax[3 * na + 1] = y; ax[3 * na + 2] = z; na++;
    }
    float R = fminf(rx, ry);
    float D = fmaxf(1.2f, R * 0.035f);
    float di = R * 0.6f, dk = D * 2.2f;
    if (t->mode == 5) { D *= 0.8f; dk = D * 1.8f; }
    int cap = 40000, nn = 0;
    scnode *nd = (scnode *)malloc(sizeof(scnode) * cap);
    float *dir = (float *)malloc(sizeof(float) * 3 * cap);
    int *cnt = (int *)malloc(sizeof(int) * cap);
    int *near = (int *)malloc(sizeof(int) * N);
    float *nd2 = (float *)malloc(sizeof(float) * N);
    char *alive = (char *)malloc(N);
    for (int i = 0; i < na; i++) { near[i] = -1; nd2[i] = 1e30f; alive[i] = 1; }
    // ---- 幹（または低木の株）----
    int roots = t->mode == 6 ? 4 + t->branches : 1;
    for (int r = 0; r < roots; r++) {
        float x = bx + (roots > 1 ? rng_range(&t->rng, -1, 1) * trunkW * 2 : 0), y = groundY, z = roots > 1 ? rng_range(&t->rng, -1, 1) * trunkW * 2 : 0;
        float hx = roots > 1 ? rng_range(&t->rng, -0.5f, 0.5f) : rng_range(&t->rng, -0.04f, 0.04f) * (0.5f + t->rnd), hz = roots > 1 ? rng_range(&t->rng, -0.5f, 0.5f) : 0;
        { const scnode s = {x, y, z, -1, -1, 0, 0}; nd[nn] = s; }
        int prev = nn++;
        for (int k = 0; k < 2000 && nn < cap; k++) {
            float best = 1e30f;
            for (int i = 0; i < na; i++) {
                float dx = ax[3 * i] - x, dy = ax[3 * i + 1] - y, dz = ax[3 * i + 2] - z;
                float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 < best) best = d2;
            }
            if (best < di * di || y > top) break;
            float wob = noise3(&nz, y * 0.01f, (float)r, 1.f) * 0.15f * t->rnd;
            float len = sqrtf(hx * hx + 1 + hz * hz);
            x += (hx + wob) / len * D; y += 1.f / len * D; z += hz / len * D;
            { const scnode s = {x, y, z, prev, -1, 0, 0}; nd[nn] = s; }
            nd[prev].lastChild = nn;
            prev = nn++;
        }
    }
    // ---- 成長 ----
    int checkedUpTo = 0;
    float trop = 0.12f + t->grav * 0.25f;
    for (int iter = 0; iter < 500; iter++) {
        // 新しい節点に対して最寄りを更新・消去
        int alivec = 0;
        for (int i = 0; i < na; i++) {
            if (!alive[i]) continue;
            for (int j = checkedUpTo; j < nn; j++) {
                float dx = ax[3 * i] - nd[j].x, dy = ax[3 * i + 1] - nd[j].y, dz = ax[3 * i + 2] - nd[j].z;
                float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 < nd2[i]) { nd2[i] = d2; near[i] = j; }
            }
            if (nd2[i] < dk * dk) alive[i] = 0; else alivec++;
        }
        checkedUpTo = nn;
        if (alivec == 0) break;
        for (int j = 0; j < nn; j++) { dir[3 * j] = dir[3 * j + 1] = dir[3 * j + 2] = 0; cnt[j] = 0; }
        for (int i = 0; i < na; i++) {
            if (!alive[i] || nd2[i] > di * di) continue;
            int j = near[i];
            float dx = ax[3 * i] - nd[j].x, dy = ax[3 * i + 1] - nd[j].y, dz = ax[3 * i + 2] - nd[j].z;
            float l = sqrtf(dx * dx + dy * dy + dz * dz) + 1e-6f;
            dir[3 * j] += dx / l; dir[3 * j + 1] += dy / l; dir[3 * j + 2] += dz / l; cnt[j]++;
        }
        int added = 0, last = nn;
        for (int j = 0; j < last && nn < cap; j++) {
            if (!cnt[j]) continue;
            float dx = dir[3 * j] / cnt[j], dy = dir[3 * j + 1] / cnt[j], dz = dir[3 * j + 2] / cnt[j];
            float l = sqrtf(dx * dx + dy * dy + dz * dz);
            if (l < 0.08f) continue;
            dx /= l; dy /= l; dz /= l;
            dy += trop * (1.f + TF(t) * 0.6f * t->fx);
            float jit = 0.2f * t->rnd + 0.3f * t->fx;
            dx += TF(t) * jit; dy += TF(t) * jit * 0.7f; dz += TF(t) * jit;
            l = sqrtf(dx * dx + dy * dy + dz * dz) + 1e-6f;
            float Dj = D * (1.f + TF(t) * 0.3f * t->fx);
            float x = nd[j].x + dx / l * Dj, y = nd[j].y + dy / l * Dj, z = nd[j].z + dz / l * Dj;
            int lc = nd[j].lastChild;
            if (lc >= 0) {
                float qx = nd[lc].x - x, qy = nd[lc].y - y, qz = nd[lc].z - z;
                if (qx * qx + qy * qy + qz * qz < D * D * 0.15f) continue;
            }
            { const scnode s = {x, y, z, j, -1, 0, 0}; nd[nn] = s; }
            nd[j].lastChild = nn;
            nn++; added++;
        }
        if (!added) break;
    }
    // ---- なめらかに（鎖状の節点）----
    for (int pass = 0; pass < 2; pass++)
        for (int i = 1; i < nn; i++) {
            int p0 = nd[i].parent, ch = nd[i].lastChild;
            if (p0 < 0 || ch < 0) continue;
            nd[i].x = (nd[p0].x + 2 * nd[i].x + nd[ch].x) * 0.25f;
            nd[i].y = (nd[p0].y + 2 * nd[i].y + nd[ch].y) * 0.25f;
            nd[i].z = (nd[p0].z + 2 * nd[i].z + nd[ch].z) * 0.25f;
        }
    // ---- 太さ（パイプモデル）----
    float pe = 1.85f + clampf(t->thickR - 0.4f, 0, 0.5f) * 1.1f;
    for (int i = 0; i < nn; i++) { nd[i].r = 0; nd[i].nch = 0; }
    for (int i = nn - 1; i >= 0; i--) {
        // 子は親より後に作られるので、ここに来た時点で子の寄与は加算済み
        if (nd[i].nch == 0) nd[i].r = 1.f;          // 枝先
        else nd[i].r = powf(nd[i].r, 1.f / pe);
        int p0 = nd[i].parent;
        if (p0 >= 0) { nd[p0].r += powf(nd[i].r, pe); nd[p0].nch++; }
    }
    // 上の処理では子を先に処理しているので、r は既に半径。根の半径で正規化
    float rootR = 0;
    for (int i = 0; i < nn; i++) if (nd[i].parent < 0) rootR = fmaxf(rootR, nd[i].r);
    float k = trunkW / (roots > 1 ? rootR * 2.f : rootR);
    for (int i = 0; i < nn; i++) {
        nd[i].r = fmaxf(0.35f, nd[i].r * k);
        // 根元の張り出し
        float hf = (nd[i].y - groundY) / fmaxf(1.f, trunkLen * 0.3f);
        if (hf < 1 && nd[i].r > trunkW * 0.5f) nd[i].r *= 1.f + fminf(0.55f, t->unit * 0.012f / trunkW) * (1 - hf) * (1 - hf);
    }
    // ---- 枝 ----
    for (int i = 0; i < nn; i++) {
        int p0 = nd[i].parent;
        if (p0 < 0) continue;
        float r0 = fminf(nd[p0].r, nd[i].r * 1.25f);
        add_seg(t, nd[p0].x, nd[p0].y, nd[i].x, nd[i].y, r0, nd[i].r, nd[i].r > trunkW * 0.3f ? t->maxDepth : 0);
        t->seg[t->nseg - 1].z = (nd[p0].z + nd[i].z) * 0.5f;
    }
    // ---- 葉・花・実 ----
    if (t->leafDen > 0) {
        float lr = t->unit * 0.0075f * t->leafSize;
        float thin = fmaxf(0.9f, trunkW * 0.06f);
        for (int i = 0; i < nn; i++) {
            if (nd[i].r > thin && nd[i].nch > 0) continue;
            if (rng_f(&t->rng) > 0.35f + 0.65f * t->leafDen) continue;
            int n = (2 + (int)(t->leafDen * 6) + (nd[i].nch == 0 ? 3 : 0)) * (t->leafShape == 1 ? 3 : 1);
            float cr = lr * 2.2f;
            for (int q = 0; q < n; q++) {
                float ox = rng_range(&t->rng, -1, 1) * cr, oy = rng_range(&t->rng, -1, 1) * cr * 0.8f, oz = rng_range(&t->rng, -1, 1) * cr;
                float x = nd[i].x + ox, y = nd[i].y + oy - cr * 0.2f, z = nd[i].z + oz;
                // 葉の向き：樹冠の外向き＋ばらつき
                float nx = (x - bx) / rx + rng_range(&t->rng, -0.7f, 0.7f), ny = (y - cy) / ry + 0.5f + rng_range(&t->rng, -0.7f, 0.7f), nzv = z / rz + rng_range(&t->rng, -0.7f, 0.7f);
                float nl = sqrtf(nx * nx + ny * ny + nzv * nzv) + 1e-6f;
                int kind = 0;
                rgb col = pick_leaf(t);
                float asp = 0.55f, r = lr * (0.97f + 0.27f * TF(t)) * (1.f + 0.25f * t->fx * TF(t)), rot = rng_f(&t->rng) * 3.1416f;
                if (t->leafShape == 1) { asp = 0.1f; r *= 1.05f; rot = atan2f(oy, ox) + rng_range(&t->rng, -0.5f, 0.5f); }
                else if (t->leafShape == 2) { asp = 0.4f; r *= 1.0f; }
                if (t->mode == 4 && rng_f(&t->rng) < 0.82f) { kind = 1; col = rgb_vary(t->c, rgb_scale(t->flower, rng_range(&t->rng, 0.93f, 1.05f)), &t->rng); asp = 1; r *= 0.7f; }
                else if (t->fruit > 0 && rng_f(&t->rng) < t->fruit * 0.05f) { kind = 2; col = t->flower; asp = 1; r *= 1.05f; }
                if (t->mode == 8) { asp = 0.35f; rot = rng_range(&t->rng, -0.3f, 0.3f); }
                add_leaf(t, x, y, r, rot, z, asp, col, kind);
                tleaf *L = &t->leaf[t->nleaf - 1];
                L->nx = nx / nl; L->ny = ny / nl; L->nz = nzv / nl;
            }
        }
    }
    t->sc = 1;
    free(ax); free(nd); free(dir); free(cnt); free(near); free(nd2); free(alive);
}

static int cmp_leafz(const void *a, const void *b) {
    float za = ((const tleaf *)a)->z, zb = ((const tleaf *)b)->z;
    return za < zb ? -1 : (za > zb ? 1 : 0);
}

int nature_tree(const fc_nctx *c, uint32_t *out) {
    int W = c->w, H = c->h;
    fc_canvas *cv = canvas_new(W, H);
    rgb skyTop = PAL(c, 0), skyBot = PAL(c, 1), ground = PAL(c, 2);
    landscape_bg(cv, c, skyTop, skyBot, ground, 0.8f, 1);
    tree_t t;
    memset(&t, 0, sizeof t);
    t.rng = rng_make(c->seed);
    t.c = c;
    pink_init(&t.pink, c->seed + 5);
    t.fx = c->f1 ? c->fluct : 0.f;
    t.mode = c->mode;
    t.branches = (int)P(c, "branches", 2);
    if (t.branches < 1) t.branches = 1;
    int d = (int)P(c, "depth", 9);
    while (d > 2 && pow(t.branches, d) > 60000) d--;
    t.maxDepth = d;
    t.spread = (float)(P(c, "angle", 28) * M_PI / 180);
    t.ratio = (float)P(c, "lengthRatio", 0.72);
    t.thickR = (float)P(c, "thickRatio", 0.68);
    t.rnd = (float)P(c, "randomness", 0.45);
    t.grav = (float)P(c, "gravity", 0);
    t.leafDen = c->mode == 5 ? 0 : (float)P(c, "leafDensity", 0.7);
    t.leafSize = (float)P(c, "leafSize", 1);
    t.fruit = (float)P(c, "fruit", 0);
    t.leafShape = (int)P(c, "leafShape", 0);
    t.unit = H * 0.95f * (float)P(c, "size", 1);
    for (int k = 0; k < 3; k++) t.leafc[k] = PAL(c, 5 + k);
    t.flower = PAL(c, 8);
    float groundY = H * 0.12f;          // 数学座標（下から）
    float bx = W * 0.5f;
    float trunkLen = t.unit * (float)P(c, "trunkLength", 0.25);
    float trunkW = t.unit * (float)P(c, "thickness", 0.035) * 0.5f * ((c->mode == 0 || c->mode == 4 || c->mode == 5 || c->mode == 8) && P(c, "classic", 0) < 0.5 ? 1.35f : 1.f);
    switch (c->mode) {
        case 1: conifer(&t, bx, groundY, t.unit * 0.82f * (float)P(c, "trunkLength", 0.25) / 0.25f, trunkW); break;
        case 2: palm(&t, bx, groundY, trunkLen * 2.6f, trunkW, cv, H); break;
        case 0: case 4: case 5: case 6: case 8:
            if (P(c, "classic", 0) < 0.5) { sc_tree(&t, c, bx, groundY, trunkLen, trunkW, W); break; }
            if (c->mode != 6) { branch(&t, bx, groundY, rng_range(&t.rng, -0.05f, 0.05f) * t.rnd, trunkLen, trunkW, t.maxDepth, 0, 0); break; }
            {
            int stems = t.branches + 4;
            for (int i = 0; i < stems; i++) {
                float a = ((float)i / (stems - 1) - 0.5f) * 1.7f + rng_range(&t.rng, -0.15f, 0.15f);
                branch(&t, bx + rng_range(&t.rng, -1, 1) * trunkW, groundY, a, trunkLen * rng_range(&t.rng, 0.7f, 1.1f), trunkW * 0.45f, t.maxDepth - 1, 0, 0);
            }
            }
            break;
        default:
            branch(&t, bx, groundY, rng_range(&t.rng, -0.05f, 0.05f) * t.rnd, trunkLen, trunkW, t.maxDepth, 0, 0);
    }
    // 樹冠の範囲
    float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
    for (int i = 0; i < t.nleaf; i++) {
        minx = fminf(minx, t.leaf[i].x); maxx = fmaxf(maxx, t.leaf[i].x);
        miny = fminf(miny, t.leaf[i].y); maxy = fmaxf(maxy, t.leaf[i].y);
    }
    for (int i = 0; i < t.nseg; i++) {
        minx = fminf(minx, t.seg[i].x1); maxx = fmaxf(maxx, t.seg[i].x1);
        maxy = fmaxf(maxy, t.seg[i].y1);
    }
    if (t.nleaf > 0) miny = fminf(miny, maxy);
    float ccx = (minx + maxx) * 0.5f, ccy = (miny + maxy) * 0.5f;
    float crx = fmaxf(1, (maxx - minx) * 0.5f), cry = fmaxf(1, (maxy - miny) * 0.5f);
    // 旧来の生成（2D）は奥行き・法線を補う
    if (!t.sc) {
        for (int i = 0; i < t.nleaf; i++) {
            tleaf *l = &t.leaf[i];
            float zz = l->z;
            l->z = zz * crx * 0.8f;
            float nx = (l->x - ccx) / crx, ny = (l->y - ccy) / cry;
            float nzv = zz;
            float nl = sqrtf(nx * nx + ny * ny + nzv * nzv) + 1e-6f;
            l->nx = nx / nl + rng_range(&t.rng, -0.4f, 0.4f); l->ny = ny / nl + rng_range(&t.rng, -0.4f, 0.4f); l->nz = nzv / nl;
            nl = sqrtf(l->nx * l->nx + l->ny * l->ny + l->nz * l->nz) + 1e-6f;
            l->nx /= nl; l->ny /= nl; l->nz /= nl;
        }
        for (int i = 0; i < t.nseg; i++) t.seg[i].z = 0;
    }
    // 太陽（左上・手前）
    float Lx = -0.5f, Ly = 0.72f, Lz = 0.48f;
    // ---- 葉の密度格子で自己遮蔽を計算 ----
    enum { G = 64 };
    float gx0 = minx - 4, gy0 = fminf(miny, groundY) - 4, gz0 = -crx * 1.3f - 4;
    float ext = fmaxf(fmaxf(maxx - minx, maxy - gy0), crx * 2.6f) + 8;
    float cs = ext / G;
    float *grid = (float *)calloc((size_t)G * G * G, sizeof(float));
    for (int i = 0; i < t.nleaf; i++) {
        tleaf *l = &t.leaf[i];
        int ix = (int)((l->x - gx0) / cs), iy = (int)((l->y - gy0) / cs), iz = (int)((l->z - gz0) / cs);
        if ((unsigned)ix < G && (unsigned)iy < G && (unsigned)iz < G) grid[(iz * G + iy) * G + ix] += l->r * l->r * l->asp;
    }
    float *shadowT = (float *)malloc(sizeof(float) * (t.nleaf + 1));
    float *skyT = (float *)malloc(sizeof(float) * (t.nleaf + 1));
    #define GRID_MARCH(px, py, pz, dx, dy, dz, out) do { \
        float sum_ = 0, qx_ = (px), qy_ = (py), qz_ = (pz); \
        for (int st_ = 0; st_ < G; st_++) { \
            qx_ += (dx) * cs; qy_ += (dy) * cs; qz_ += (dz) * cs; \
            int ix_ = (int)((qx_ - gx0) / cs), iy_ = (int)((qy_ - gy0) / cs), iz_ = (int)((qz_ - gz0) / cs); \
            if ((unsigned)ix_ >= G || (unsigned)iy_ >= G || (unsigned)iz_ >= G) break; \
            sum_ += grid[(iz_ * G + iy_) * G + ix_]; } \
        (out) = sum_; } while (0)
    float maxS = 1e-6f;
    for (int i = 0; i < t.nleaf; i++) {
        tleaf *l = &t.leaf[i];
        float s1, s2;
        GRID_MARCH(l->x, l->y, l->z, Lx, Ly, Lz, s1);
        GRID_MARCH(l->x, l->y, l->z, 0.f, 0.7f, 0.7f, s2);
        shadowT[i] = s1; skyT[i] = s2;
    }
    // 正規化：上位 10% の遮蔽量で透過率 0.08 程度
    if (t.nleaf > 10) {
        float *tmp = (float *)malloc(sizeof(float) * t.nleaf);
        memcpy(tmp, shadowT, sizeof(float) * t.nleaf);
        for (int i = 1; i < t.nleaf; i++) { float v = tmp[i]; int j = i - 1; while (j >= 0 && tmp[j] > v && i - j < 64) { tmp[j + 1] = tmp[j]; j--; } tmp[j + 1] = v; }
        // 近似ソートで十分（大きい値の目安）
        float ref = 0;
        for (int i = 0; i < t.nleaf; i++) ref += shadowT[i];
        ref = ref / t.nleaf * 1.8f;
        maxS = fmaxf(ref, 1e-6f);
        free(tmp);
    }
    float kS = 2.5f / maxS;
    for (int i = 0; i < t.nleaf; i++) { shadowT[i] = expf(-shadowT[i] * kS); skyT[i] = expf(-skyT[i] * kS * 0.6f); }
    // ---- 地面の影（葉と枝を太陽の反対側へ投影）----
    {
        float *mask = (float *)calloc((size_t)W * H, sizeof(float));
        float horizonY = H * 0.8f;
        #define GROUND_SPLAT(X, Y, Z, RAD, A) do { \
            float tt_ = ((Y) - groundY) / 0.8f; \
            float gx_ = (X) + 0.2f * tt_, gz_ = (Z) - 0.3f * tt_; \
            float sy_ = H - (groundY - gz_ * 0.12f); \
            if (sy_ > horizonY) { int r_ = (int)ceilf(RAD); \
                for (int yy = -r_; yy <= r_; yy++) for (int xx = -r_; xx <= r_; xx++) { \
                    int px_ = (int)gx_ + xx, py_ = (int)sy_ + (int)(yy * 0.45f); \
                    if ((unsigned)px_ < (unsigned)W && (unsigned)py_ < (unsigned)H && xx * xx + yy * yy <= r_ * r_) mask[(size_t)py_ * W + px_] += (A); } } } while (0)
        for (int i = 0; i < t.nleaf; i++) GROUND_SPLAT(t.leaf[i].x, t.leaf[i].y, t.leaf[i].z, t.leaf[i].r * 1.2f, 0.25f);
        for (int i = 0; i < t.nseg; i++) {
            tseg *sg = &t.seg[i];
            int steps = 1 + (int)(fabsf(sg->y1 - sg->y0) + fabsf(sg->x1 - sg->x0)) / 2;
            for (int q = 0; q <= steps; q++) {
                float f = (float)q / steps;
                GROUND_SPLAT(sg->x0 + (sg->x1 - sg->x0) * f, sg->y0 + (sg->y1 - sg->y0) * f, sg->z, (sg->r0 + (sg->r1 - sg->r0) * f), 0.6f);
            }
        }
        // ぼかし（箱フィルタ）
        int br = (int)fmaxf(2, H * 0.006f);
        float *tmp = (float *)malloc(sizeof(float) * (size_t)W * H);
        for (int pass = 0; pass < 2; pass++) {
            for (int y = 0; y < H; y++) { float acc = 0; for (int x = -br; x < W + br; x++) { if (x + br < W && x + br >= 0) acc += mask[(size_t)y * W + x + br]; if (x - br - 1 >= 0 && x - br - 1 < W) acc -= mask[(size_t)y * W + x - br - 1]; if (x >= 0 && x < W) tmp[(size_t)y * W + x] = acc / (2 * br + 1); } }
            for (int x = 0; x < W; x++) { float acc = 0; for (int y = -br; y < H + br; y++) { if (y + br < H && y + br >= 0) acc += tmp[(size_t)(y + br) * W + x]; if (y - br - 1 >= 0 && y - br - 1 < H) acc -= tmp[(size_t)(y - br - 1) * W + x]; if (y >= 0 && y < H) mask[(size_t)y * W + x] = acc / (2 * br + 1); } }
        }
        free(tmp);
        for (int y = (int)horizonY; y < H; y++)
            for (int x = 0; x < W; x++) {
                float m = fminf(1.f, mask[(size_t)y * W + x]);
                if (m > 0) {
                    float *pp = cv->px + 3 * ((size_t)y * W + x);
                    float k2 = 1.f - 0.42f * m;
                    pp[0] *= k2 * 0.97f; pp[1] *= k2; pp[2] *= k2 * 1.03f + 0.02f * m;
                }
            }
        free(mask);
        #undef GROUND_SPLAT
    }
    // ---- 描画：奥から手前へ（枝と葉を混ぜて）----
    int nItems = t.nseg + t.nleaf;
    typedef struct { float z; int idx; } ditem;
    ditem *items = (ditem *)malloc(sizeof(ditem) * (size_t)(nItems + 1));
    for (int i = 0; i < t.nseg; i++) { items[i].z = t.seg[i].z; items[i].idx = -1 - i; }
    for (int i = 0; i < t.nleaf; i++) { items[t.nseg + i].z = t.leaf[i].z; items[t.nseg + i].idx = i; }
    // 幹・太枝は手前の葉に隠れるよう、そのままの奥行きで並べる
    qsort(items, (size_t)nItems, sizeof(ditem), cmp_leafz);
    rgb bark0 = PAL(c, 3), bark1 = PAL(c, 4);
    float barkLum = (bark1.r + bark1.g + bark1.b) / 3.f;
    fc_noise bn;
    noise_init(&bn, c->seed + 77);
    rgb skyCol = rgb_mix(PAL(c, 0), PAL(c, 1), 0.5f);
    for (int it = 0; it < nItems; it++) {
        int id = items[it].idx;
        if (id < 0) {
            tseg *sg = &t.seg[-1 - id];
            float k2 = t.maxDepth > 0 ? 1.f - (float)sg->depth / (t.maxDepth + 1) : 0;
            rgb col = t.sc ? rgb_mix(bark0, bark1, sg->r0 > trunkW * 0.3f ? 0.55f : 0.25f) : rgb_mix(bark0, bark1, clampf(k2 * 0.8f, 0, 1));
            if (t.mode == 2) col = (sg->depth >= 8) ? (sg->depth == 9 ? bark0 : rgb_mix(bark0, bark1, 0.5f)) : PAL(c, 6);
            // 樹冠の中の枝は暗い
            float mx = (sg->x0 + sg->x1) * 0.5f, my = (sg->y0 + sg->y1) * 0.5f, sT;
            GRID_MARCH(mx, my, sg->z, Lx, Ly, Lz, sT);
            float lit = 0.4f + 0.75f * expf(-sT * kS);
            if (t.sc && sg->r0 > trunkW * 0.3f) lit = lit * 0.3f + 0.6f;   // 幹は明るさをそろえる（縞にならないように）
            col = rgb_scale(col, lit);
            draw_capsule(cv, sg->x0, H - sg->y0, sg->x1, H - sg->y1, sg->r0, sg->r1, col, t.sc && sg->r1 < 0.6f ? 0.7f : 1.f, sg->r0 > 1.5f ? 1.f : 0.f);
            // 樹皮の筋（太い部分）
            if (sg->r0 > 3.5f && t.mode != 2 && !t.sc) {
                float dx = sg->x1 - sg->x0, dy = sg->y1 - sg->y0, dl = sqrtf(dx * dx + dy * dy) + 1e-6f;
                float pnx = -dy / dl, pny = dx / dl;
                int nf = (int)(sg->r0 / 2.5f);
                for (int f = 0; f < nf; f++) {
                    float off = ((f + 0.5f) / nf * 2 - 1) * sg->r0 * 0.8f + noise3(&bn, sg->y0 * 0.05f, f, 0) * 1.5f;
                    float rr = fmaxf(0.3f, sg->r0 * 0.06f);
                    if (barkLum > 0.6f) {
                        // シラカバ：横向きの黒い皮目
                        if (hash2i((int)sg->y0, f, c->seed) < 0.35f)
                            draw_capsule(cv, sg->x0 + pnx * off - pnx * sg->r0 * 0.3f, H - (sg->y0 + pny * off), sg->x0 + pnx * off + pnx * sg->r0 * 0.3f, H - (sg->y0 + pny * off + 0.5f), 0.6f, 0.6f, rgb_scale(bark0, 0.5f), 0.8f, 0);
                    } else {
                        draw_capsule(cv, sg->x0 + pnx * off, H - (sg->y0 + pny * off), sg->x1 + pnx * off, H - (sg->y1 + pny * off), rr, rr, rgb_scale(col, 0.7f), 0.45f, 0);
                    }
                }
            }
        } else {
            tleaf *l = &t.leaf[id];
            float dot = l->nx * Lx + l->ny * Ly + l->nz * Lz;
            float T = shadowT[id], A = skyT[id];
            rgb col;
            if (l->kind == 0) {
                // 日なた（拡散）＋ 裏から透ける光（黄緑）＋ 空の光（青み）
                float direct = dot > 0 ? dot : -dot * 0.35f;
                rgb base = l->col;
                rgb trans = rgb_mul(base, RGB3(1.25f, 1.25f, 0.6f));
                rgb lit = dot > 0 ? base : trans;
                col = rgb_add(rgb_scale(lit, 1.05f * direct * T), rgb_scale(rgb_mul(base, rgb_mix(RGB3(1, 1, 1), skyCol, 0.4f)), 0.32f * A + 0.08f));
                // つや（日の当たる葉の一部）
                if (dot > 0.6f && T > 0.6f && hash2i((int)l->x, (int)l->y, id) < 0.15f) col = rgb_mix(col, RGB3(1, 1, 0.95f), 0.25f);
            } else {
                col = rgb_scale(l->col, 0.45f + 0.65f * T * fmaxf(0.3f, dot) + 0.15f * A);
            }
            float rr = l->r;
            draw_ellipse(cv, l->x, H - l->y, rr, rr * l->asp, -l->rot, col, 0.97f, l->kind == 2 ? 0.8f : 0.f);
            if (l->kind == 1 && rr > 1.6f) draw_ellipse(cv, l->x, H - l->y, rr * 0.28f, rr * 0.28f, 0, rgb_mix(col, RGB3(1, 0.9f, 0.6f), 0.6f), 0.7f, 0);
        }
    }
    #undef GRID_MARCH
    free(items); free(grid); free(shadowT); free(skyT);
    free(t.seg);
    free(t.leaf);
    canvas_to_rgbx(cv, out);
    canvas_free(cv);
    return 1;
}

// ================= L-system（草・植物） =================
typedef struct { const char *axiom; const char *rules[2][4]; char sym[2]; } lsdef;

static int ls_get(int mode, lsdef *d) {
    memset(d, 0, sizeof *d);
    switch (mode) {
        case 2: d->axiom = "X"; d->sym[0] = 'X'; d->rules[0][0] = "F+[[X]-X]-F[-FX]+X"; d->sym[1] = 'F'; d->rules[1][0] = "FF"; return 1;
        case 3: d->axiom = "F"; d->sym[0] = 'F'; d->rules[0][0] = "F[+F]F[-F][F]"; d->rules[0][1] = "F[+F]F"; d->rules[0][2] = "F[-F]F"; return 1;
        case 4: d->axiom = "F"; d->sym[0] = 'F'; d->rules[0][0] = "FF-[-F+F+F]+[+F-F-F]"; return 1;
        case 5: d->axiom = "F"; d->sym[0] = 'F'; d->rules[0][0] = "F[+F]F[-F]F"; d->rules[0][1] = "F[+F]F"; d->rules[0][2] = "F[-F]F"; return 1;
        case 6: d->axiom = "X"; d->sym[0] = 'X'; d->rules[0][0] = "F[+X][-X]FX"; d->rules[0][1] = "F[+X]FX"; d->rules[0][2] = "F[-X]FX"; d->rules[0][3] = "F[++X][-X]X";
                d->sym[1] = 'F'; d->rules[1][0] = "FF"; d->rules[1][1] = "F"; return 1;
        case 8: d->axiom = "X"; d->sym[0] = 'X'; d->rules[0][0] = "F[+X]F[-X]+X"; d->rules[0][1] = "F-[[X]+X]+F[+FX]-X"; d->sym[1] = 'F'; d->rules[1][0] = "FF"; return 1;
        case 9: d->axiom = "X"; d->sym[0] = 'X'; d->rules[0][0] = "F[+X][-X]FX"; d->rules[0][1] = "F[+X]FX"; d->rules[0][2] = "F[-X]FX"; d->sym[1] = 'F'; d->rules[1][0] = "FF"; return 1;
    }
    return 0;
}

static char *ls_expand(const lsdef *d, int iters, fc_rng *rng) {
    size_t cap = 64, len = strlen(d->axiom);
    char *s = (char *)malloc(cap > len + 1 ? cap : len + 1);
    strcpy(s, d->axiom);
    for (int it = 0; it < iters; it++) {
        size_t ncap = len * 6 + 16, nl = 0;
        char *ns = (char *)malloc(ncap);
        for (size_t i = 0; i < len; i++) {
            const char *rep = NULL;
            for (int r = 0; r < 2; r++) {
                if (d->sym[r] && s[i] == d->sym[r]) {
                    int na = 0;
                    while (na < 4 && d->rules[r][na]) na++;
                    rep = d->rules[r][na > 1 ? rng_int(rng, na) : 0];
                }
            }
            size_t rl = rep ? strlen(rep) : 1;
            if (nl + rl + 1 > ncap) { ncap = (nl + rl + 1) * 2; ns = (char *)realloc(ns, ncap); }
            if (rep) { memcpy(ns + nl, rep, rl); nl += rl; } else ns[nl++] = s[i];
        }
        ns[nl] = 0;
        free(s);
        s = ns; len = nl;
        if (len > 300000) break;
    }
    return s;
}

typedef struct { float x0, y0, x1, y1; int d; } lseg;

static void draw_lplant(fc_canvas *cv, const fc_nctx *c, const char *s, float ang, float rnd, float grav,
                        float boxx, float boxy, float boxw, float boxh, fc_rng *rng, float thick, float leafD, float flowers, float haze) {
    int cap = 4096, n = 0;
    lseg *sg = (lseg *)malloc(sizeof(lseg) * (size_t)cap);
    int tcap = 1024, nt = 0;
    float *tips = (float *)malloc(sizeof(float) * 3 * (size_t)tcap);
    float x = 0, y = 0, h = 0;
    int depth = 0;
    fc_pink pk;
    pink_init(&pk, (uint64_t)(rng_f(rng) * 4e9));
    float fx = c->f1 ? c->fluct : 0.f;
    float st[512][3];
    int sd[512];
    int sp = 0;
    for (const char *p = s; *p; p++) {
        switch (*p) {
            case 'F': case 'G': {
                float sl = 1.f + FLUCT(c, &pk, rng) * 0.35f * fx;
                // 向きのゆらぎは小さく（積み重なって蔓のように曲がらないよう、元の向きへ少し戻す）
                h += FLUCT(c, &pk, rng) * 0.025f * fx;
                float nx = x + sinf(h) * sl, ny = y + cosf(h) * sl;
                if (n >= cap) { cap *= 2; sg = (lseg *)realloc(sg, sizeof(lseg) * (size_t)cap); }
                lseg q = {x, y, nx, ny, depth};
                sg[n++] = q;
                x = nx; y = ny;
                h += -grav * 0.04f * sinf(h);
                break;
            }
            case '+': h += ang * (1 + FLUCT(c, &pk, rng) * (rnd * 0.5f + fx * 0.6f)); break;
            case '-': h -= ang * (1 + FLUCT(c, &pk, rng) * (rnd * 0.5f + fx * 0.6f)); break;
            case '[': if (sp < 512) { st[sp][0] = x; st[sp][1] = y; st[sp][2] = h; sd[sp] = depth; sp++; } depth++; break;
            case ']':
                if (nt >= tcap) { tcap *= 2; tips = (float *)realloc(tips, sizeof(float) * 3 * (size_t)tcap); }
                tips[3 * nt] = x; tips[3 * nt + 1] = y; tips[3 * nt + 2] = h; nt++;
                if (sp > 0) { sp--; x = st[sp][0]; y = st[sp][1]; h = st[sp][2]; depth = sd[sp]; }
                break;
        }
    }
    if (n == 0) { free(sg); free(tips); return; }
    float mnx = 1e9f, mxx = -1e9f, mny = 1e9f, mxy = -1e9f;
    int maxd = 0;
    for (int i = 0; i < n; i++) {
        mnx = fminf(mnx, fminf(sg[i].x0, sg[i].x1)); mxx = fmaxf(mxx, fmaxf(sg[i].x0, sg[i].x1));
        mny = fminf(mny, fminf(sg[i].y0, sg[i].y1)); mxy = fmaxf(mxy, fmaxf(sg[i].y0, sg[i].y1));
        if (sg[i].d > maxd) maxd = sg[i].d;
    }
    float bw = fmaxf(1e-3f, mxx - mnx), bh = fmaxf(1e-3f, mxy - mny);
    float sc = fminf(boxw / bw, boxh / bh);
    float ox = boxx + boxw * 0.5f - (mnx + bw * 0.5f) * sc, oy = boxy - mny * sc;   // oy: 地面（数学座標）
    int H = cv->h;
    float baseW = fmaxf(0.7f, thick * boxh * 0.006f);
    rgb hz = PAL(c, 1);
    rgb stem = rgb_mix(PAL(c, 3), hz, haze), leaf = rgb_mix(PAL(c, 4), hz, haze), leaf2 = rgb_mix(PAL(c, 5), hz, haze);
    // 根元からの距離で先細り（枝ごとの長さに応じて）
    for (int i = 0; i < n; i++) {
        float t = (float)sg[i].d / (maxd > 0 ? maxd : 1);
        float hgt = (sg[i].y0 - mny) / bh;
        float w = baseW * powf(0.72f, (float)sg[i].d) * (1.f - 0.55f * hgt);
        rgb col = rgb_mix(stem, leaf, fminf(1, t * 1.3f));
        col = rgb_scale(col, 0.85f + 0.3f * hgt);
        if (sg[i].d > 0) col = rgb_vary(c, col, rng);
        draw_capsule(cv, sg[i].x0 * sc + ox, H - (sg[i].y0 * sc + oy), sg[i].x1 * sc + ox, H - (sg[i].y1 * sc + oy), fmaxf(0.35f, w), fmaxf(0.3f, w * 0.85f), col, 1, w > 1.5f ? 0.8f : 0);
        // 節に小さな葉（深い枝ほど）
        if (leafD > 0 && sg[i].d > 0 && rng_f(rng) < leafD * 0.12f) {
            float hd = atan2f(sg[i].x1 - sg[i].x0, sg[i].y1 - sg[i].y0) + (rng_f(rng) < 0.5f ? 0.9f : -0.9f);
            float lr2 = fmaxf(1.2f, boxh * 0.008f * thick) * rng_range(rng, 0.7f, 1.2f);
            float px = sg[i].x1 * sc + ox, py = H - (sg[i].y1 * sc + oy);
            rgb lc = rgb_vary(c, rgb_mix(leaf, leaf2, rng_f(rng)), rng);
            draw_ellipse(cv, px + sinf(hd) * lr2 * 0.7f, py - cosf(hd) * lr2 * 0.7f, lr2, lr2 * 0.38f, 1.5708f - hd, lc, 0.95f, 0.5f);
        }
    }
    float lr = fmaxf(1.5f, boxh * 0.012f * thick);
    for (int i = 0; i < nt; i++) {
        float px = tips[3 * i] * sc + ox, py = H - (tips[3 * i + 1] * sc + oy);
        if (flowers > 0 && rng_f(rng) < flowers) {
            rgb fc = rgb_mix(PAL(c, 6), hz, haze);
            float r = lr * 1.3f * rng_range(rng, 0.8f, 1.2f);
            float a0 = rng_f(rng) * 6.2832f;
            for (int k = 0; k < 5; k++) {
                float a = a0 + k * 1.2566f + rng_range(rng, -0.15f, 0.15f);
                draw_ellipse(cv, px + cosf(a) * r * 0.7f, py + sinf(a) * r * 0.55f, r * 0.6f, r * 0.42f, a, rgb_scale(fc, rng_range(rng, 0.85f, 1.1f)), 0.95f, 0.4f);
            }
            draw_ellipse(cv, px, py, r * 0.35f, r * 0.35f, 0, RGB3(0.98f, 0.85f, 0.3f), 1, 0.5f);
        } else if (rng_f(rng) < leafD) {
            rgb col = rgb_vary(c, rgb_scale(rgb_mix(leaf, leaf2, rng_f(rng)), rng_range(rng, 0.85f, 1.1f)), rng);
            float hd = tips[3 * i + 2];
            draw_ellipse(cv, px + sinf(hd) * lr * 0.6f, py - cosf(hd) * lr * 0.6f, lr, lr * 0.4f, 1.5708f - hd, col, 0.95f, 0.5f);
        }
    }
    free(sg);
    free(tips);
}

typedef struct { float x, depth; } blade_t;
static int cmp_depth(const void *a, const void *b) {
    float x = ((const blade_t *)a)->depth, y = ((const blade_t *)b)->depth;
    return x < y ? -1 : (x > y ? 1 : 0);
}

int nature_lsystem(const fc_nctx *c, uint32_t *out) {
    int W = c->w, H = c->h;
    fc_canvas *cv = canvas_new(W, H);
    fc_rng rng = rng_make(c->seed);
    int mode = c->mode;
    int under = mode == 5 || mode == 6 || mode == 9;
    if (under) {
        canvas_vgradient(cv, PAL(c, 0), PAL(c, 1), 1.0f);
        // 水中の光の筋
        fc_noise nz;
        noise_init(&nz, c->seed);
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                float r = fbm3(&nz, (x + y * 0.35f) * 0.01f, 0.3f, 1.f, 3, 0.5f);
                float a = clampf(r * 0.8f, 0, 1) * (1 - (float)y / H) * 0.25f;
                canvas_blend(cv, x, y, RGB3(0.8f, 0.95f, 1.f), a);
            }
        int gy = (int)(H * 0.88f);
        for (int y = gy; y < H; y++)
            for (int x = 0; x < W; x++) {
                float n = hash2i(x, y, c->seed) * 0.15f;
                canvas_blend(cv, x, y, rgb_scale(PAL(c, 2), 0.85f + n), smoothf(gy, gy + H * 0.03f, y));
            }
    } else {
        landscape_bg(cv, c, PAL(c, 0), PAL(c, 1), PAL(c, 2), mode == 0 || mode == 1 ? 0.55f : 0.78f, 1);
    }
    float size = (float)P(c, "size", 0.9);
    float thick = (float)P(c, "thickness", 1.0);
    float grav = (float)P(c, "gravity", 0);
    float flowers = (float)P(c, "flowers", 0);
    float groundY = H * 0.1f;
    if (mode == 0 || mode == 1) {
        int n = (int)P(c, "count", 900);
        if (n > 5000) n = 5000;
        if (n < 10) n = 10;
        blade_t *bl = (blade_t *)malloc(sizeof(blade_t) * (size_t)n);
        for (int i = 0; i < n; i++) { bl[i].x = rng_range(&rng, -0.05f, 1.05f) * W; bl[i].depth = rng_f(&rng); }
        qsort(bl, (size_t)n, sizeof(blade_t), cmp_depth);
        float hy = H * 0.55f;
        for (int i = 0; i < n; i++) {
            float dep = bl[i].depth;
            float baseY = hy + (H - hy) * dep * 1.05f;   // 画面座標
            float persp = 0.25f + 0.75f * dep;
            float h = H * size * (mode == 1 ? rng_range(&rng, 0.35f, 0.55f) : rng_range(&rng, 0.12f, 0.35f)) * persp;
            float w = fmaxf(0.8f, H * 0.005f * thick * persp);
            float lean = rng_range(&rng, -0.25f, 0.25f) + grav * 0.35f;
            float shade = 0.55f + 0.45f * dep;
            rgb col = rgb_scale(rgb_mix(PAL(c, 3), rgb_mix(PAL(c, 4), PAL(c, 5), rng_f(&rng)), rng_range(&rng, 0.3f, 1)), shade);
            col = rgb_vary(c, col, &rng);
            col = rgb_mix(PAL(c, 1), col, 0.35f + 0.65f * dep);  // 遠くは霞む
            int segs = 8;
            float px = bl[i].x, py = baseY;
            for (int s = 1; s <= segs; s++) {
                float t = (float)s / segs;
                float x = bl[i].x + lean * h * t * t, y = baseY - h * t * (1 - fabsf(lean) * 0.3f * t);
                float ww = w * (1 - t * 0.85f);
                draw_capsule(cv, px, py, x, y, ww + 0.2f, ww * 0.9f, rgb_scale(col, 0.85f + 0.25f * t), 1, 0);
                px = x; py = y;
            }
            if (mode == 1) {
                // 麦の穂
                float er = H * 0.006f * thick * persp;
                for (int g = 0; g < 12; g++) {
                    float t = (float)g / 12;
                    float ex = px - lean * h * 0.12f * (1 - t), ey = py + h * 0.14f * (1 - t);
                    float side = (g & 1) ? 1.f : -1.f;
                    rgb gc = rgb_scale(rng_f(&rng) < 0.5f ? PAL(c, 4) : PAL(c, 5), shade);
                    draw_ellipse(cv, ex + side * er * 0.6f, ey, er * 0.55f, er * 1.1f, side * 0.35f + lean, gc, 1, 0.6f);
                    draw_capsule(cv, ex + side * er * 0.6f, ey - er, ex + side * er * 2.5f, ey - er * 5, 0.35f, 0.2f, rgb_scale(PAL(c, 5), shade), 0.6f, 0);
                }
            } else if (rng_f(&rng) < flowers * 0.08f) {
                draw_ellipse(cv, px, py, w * 2.2f, w * 2.2f, 0, PAL(c, 6), 1, 0.5f);
            }
        }
        free(bl);
    } else if (mode == 7) {
        // 竹林
        int n = (int)P(c, "count", 9);
        if (n < 1) n = 1;
        if (n > 40) n = 40;
        blade_t *st = (blade_t *)malloc(sizeof(blade_t) * (size_t)n);
        for (int k = 0; k < n; k++) { st[k].x = (k + rng_range(&rng, 0.2f, 0.8f)) / n * W; st[k].depth = rng_f(&rng); }
        qsort(st, (size_t)n, sizeof(blade_t), cmp_depth);
        for (int k = 0; k < n; k++) {
            float dep = st[k].depth;
            float shade = 0.5f + 0.5f * dep;
            float w = H * 0.02f * thick * (0.5f + 0.6f * dep);
            float lean = rng_range(&rng, -0.03f, 0.03f);
            float segH = H * rng_range(&rng, 0.13f, 0.19f) * size;
            float y = H * (0.92f + 0.06f * dep), x = st[k].x;
            rgb sc = rgb_mix(PAL(c, 1), rgb_scale(PAL(c, 3), shade), 0.4f + 0.6f * dep);
            while (y > -segH) {
                float nx = x + lean * segH, ny = y - segH;
                draw_capsule(cv, x, y, nx, ny, w, w, sc, 1, 1.f);
                draw_capsule(cv, nx - w * 1.1f, ny, nx + w * 1.1f, ny, w * 0.18f, w * 0.18f, rgb_scale(sc, 0.65f), 1, 0);
                if (ny < H * 0.75f && rng_f(&rng) < 0.6f) {
                    float sd = rng_f(&rng) < 0.5f ? -1.f : 1.f;
                    float tx = nx + sd * H * 0.06f, ty = ny - H * 0.02f;
                    draw_capsule(cv, nx, ny, tx, ty, w * 0.12f, w * 0.08f, sc, 1, 0);
                    int nl = 3 + rng_int(&rng, 4);
                    for (int l = 0; l < nl; l++) {
                        float len = H * rng_range(&rng, 0.05f, 0.09f) * (0.6f + 0.5f * dep);
                        float a = sd * rng_range(&rng, 0.5f, 2.3f);
                        rgb lc = rgb_mix(PAL(c, 1), rgb_scale(rng_f(&rng) < 0.5f ? PAL(c, 4) : PAL(c, 5), shade), 0.4f + 0.6f * dep);
                        draw_ellipse(cv, tx + sinf(a) * len * 0.5f, ty + cosf(a) * len * 0.5f, len * 0.5f, len * 0.08f, 1.5708f - a, lc, 1, 0.4f);
                    }
                }
                x = nx; y = ny;
            }
        }
        free(st);
    } else {
        lsdef d;
        if (ls_get(mode, &d)) {
            int count = (int)P(c, "count", 3);
            if (count < 1) count = 1;
            if (count > 40) count = 40;
            // 奥行きをばらばらに置き、奥ほど小さく霞ませる（手前に主役、奥に小さな株）
            int extra = count * 3 + 4;
            int total = count + extra;
            blade_t *pl = (blade_t *)malloc(sizeof(blade_t) * (size_t)total);
            for (int k = 0; k < total; k++) {
                pl[k].x = k < count ? (count == 1 ? 0.5f : (k + rng_range(&rng, 0.2f, 0.8f)) / count) : rng_range(&rng, -0.05f, 1.05f);
                pl[k].depth = k < count ? rng_range(&rng, 0.7f, 1.f) : rng_range(&rng, 0.f, 0.55f);
            }
            qsort(pl, (size_t)total, sizeof(blade_t), cmp_depth);
            for (int k = 0; k < total && !CANCELLED(c); k++) {
                char *s = ls_expand(&d, (int)P(c, "iterations", 5), &rng);
                float dep = pl[k].depth;
                float persp = 0.3f + 0.7f * dep;
                float cx = pl[k].x * W;
                float bh = H * 0.82f * size * persp * rng_range(&rng, 0.75f, 1.f);
                float bw = fminf((float)W, bh * 0.9f);
                float gy = groundY * (under ? 1.1f : 0.9f) + (1.f - dep) * H * 0.16f;
                draw_lplant(cv, c, s, (float)(P(c, "angle", 22.5) * M_PI / 180), (float)P(c, "randomness", 0.3), grav,
                            cx - bw / 2, gy, bw, bh, &rng, thick * persp, (float)P(c, "leafDensity", 0.5), flowers, (1.f - dep) * 0.6f);
                free(s);
            }
            free(pl);
        }
    }
    canvas_to_rgbx(cv, out);
    canvas_free(cv);
    return 1;
}

// ================= IFS（シダ・葉） =================
typedef struct { double a, b, c, d, e, f, p; } ifsmap;

static int ifs_maps(int mode, ifsmap *m) {
    static const ifsmap tree6[6] = {{0.05, 0, 0, 0.6, 0, 0, 0.17}, {0.05, 0, 0, -0.5, 0, 1.0, 0.17}, {0.46, -0.321, 0.386, 0.383, 0, 0.6, 0.17}, {0.47, -0.154, 0.171, 0.423, 0, 1.1, 0.17}, {0.433, 0.275, -0.25, 0.476, 0, 1.0, 0.16}, {0.421, 0.257, -0.353, 0.306, 0, 0.7, 0.16}};
    if (mode == 5) { memcpy(m, tree6, sizeof tree6); return 6; }
    static const ifsmap fern[4] = {{0, 0, 0, 0.16, 0, 0, 0.01}, {0.85, 0.04, -0.04, 0.85, 0, 1.6, 0.85}, {0.2, -0.26, 0.23, 0.22, 0, 1.6, 0.07}, {-0.15, 0.28, 0.26, 0.24, 0, 0.44, 0.07}};
    static const ifsmap culcita[4] = {{0, 0, 0, 0.25, 0, -0.14, 0.02}, {0.85, 0.02, -0.02, 0.83, 0, 1.0, 0.84}, {0.09, -0.28, 0.3, 0.11, 0, 0.6, 0.07}, {-0.09, 0.28, 0.3, 0.09, 0, 0.7, 0.07}};
    static const ifsmap cyclo[4] = {{0, 0, 0, 0.25, 0, -0.4, 0.02}, {0.95, 0.005, -0.005, 0.93, -0.002, 0.5, 0.84}, {0.035, -0.2, 0.16, 0.04, -0.09, 0.02, 0.07}, {-0.04, 0.2, 0.16, 0.04, 0.083, 0.12, 0.07}};
    static const ifsmap fish[4] = {{0, 0, 0, 0.25, 0, -0.4, 0.02}, {0.95, 0.002, -0.002, 0.93, -0.002, 0.5, 0.84}, {0.035, -0.11, 0.27, 0.01, -0.05, 0.005, 0.07}, {-0.04, 0.11, 0.27, 0.01, 0.047, 0.06, 0.07}};
    static const ifsmap maple[4] = {{0.14, 0.01, 0, 0.51, -0.08, -1.31, 0.1}, {0.43, 0.52, -0.45, 0.5, 1.49, -0.75, 0.35}, {0.45, -0.49, 0.47, 0.47, -1.62, -0.74, 0.35}, {0.49, 0, 0, 0.51, 0.02, 1.62, 0.2}};
    static const ifsmap twig[4] = {{0, 0, 0, 0.5, 0, 0, 0.05}, {0.42, -0.42, 0.42, 0.42, 0, 0.2, 0.4}, {0.42, 0.42, -0.42, 0.42, 0, 0.2, 0.4}, {0.1, 0, 0, 0.1, 0, 0.2, 0.15}};
    static const ifsmap spleen[4] = {{0, 0, 0, 0.2, 0, -0.12, 0.01}, {0.845, 0.035, -0.035, 0.82, 0, 1.6, 0.85}, {0.2, -0.31, 0.255, 0.245, 0, 0.29, 0.07}, {-0.15, 0.24, 0.25, 0.2, 0, 0.68, 0.07}};
    const ifsmap *src = fern;
    switch (mode) {
        case 1: src = culcita; break;
        case 2: src = cyclo; break;
        case 3: src = fish; break;
        case 4: src = maple; break;
        case 5: src = twig; break;
        case 6: src = spleen; break;
    }
    memcpy(m, src, sizeof(ifsmap) * 4);
    return 4;
}

int nature_ifs(const fc_nctx *c, uint32_t *out) {
    int W = c->w, H = c->h;
    fc_rng rng = rng_make(c->seed);
    ifsmap m[6];
    int nm = ifs_maps(c->mode, m);
    double var = P(c, "variation", 0);
    for (int i = 0; i < nm && var > 0; i++) {
        m[i].a += rng_gauss(&rng) * var; m[i].b += rng_gauss(&rng) * var;
        m[i].c += rng_gauss(&rng) * var; m[i].d += rng_gauss(&rng) * var;
    }
    double cum[6], acc = 0, tot = 0;
    for (int i = 0; i < nm; i++) tot += m[i].p;
    for (int i = 0; i < nm; i++) { acc += m[i].p / tot; cum[i] = acc; }
    double rot = P(c, "rotation", 0) * M_PI / 180, cr = cos(rot), sr = sin(rot);
    double x = 0, y = 0;
    double mnx = 1e9, mxx = -1e9, mny = 1e9, mxy = -1e9;
    for (int it = 0; it < 60000; it++) {
        double r = rng_f(&rng);
        int k = 0;
        while (k < nm - 1 && r > cum[k]) k++;
        double nx = m[k].a * x + m[k].b * y + m[k].e, ny = m[k].c * x + m[k].d * y + m[k].f;
        x = nx; y = ny;
        if (!isfinite(x) || fabs(x) > 1e6 || fabs(y) > 1e6) { x = y = 0; }
        if (it > 100) {
            double rx = x * cr - y * sr, ry = x * sr + y * cr;
            if (rx < mnx) mnx = rx; if (rx > mxx) mxx = rx;
            if (ry < mny) mny = ry; if (ry > mxy) mxy = ry;
        }
    }
    double bw = fmax(1e-9, mxx - mnx), bh = fmax(1e-9, mxy - mny);
    double sz = P(c, "size", 0.92);
    double s = fmin(W / bw, H / bh) * sz;
    double ox = W / 2.0 - (mnx + bw / 2) * s, oy = H / 2.0 - (mny + bh / 2) * s;
    float *dens = (float *)calloc((size_t)W * H, sizeof(float));
    float *cacc = (float *)calloc((size_t)W * H, sizeof(float));
    double area = fmax(1.0, (double)W * H / 786432.0);
    long np = (long)(P(c, "points", 2) * 1e6 * area);
    for (long it = 0; it < np; it++) {
        if ((it & 0xFFFFF) == 0 && CANCELLED(c)) break;
        double r = (double)(rng_next(&rng) >> 11) / 9007199254740992.0;
        int k = 0;
        while (k < nm - 1 && r > cum[k]) k++;
        double nx = m[k].a * x + m[k].b * y + m[k].e, ny = m[k].c * x + m[k].d * y + m[k].f;
        x = nx; y = ny;
        if (!isfinite(x) || fabs(x) > 1e6) { x = y = 0; continue; }
        double rx = x * cr - y * sr, ry = x * sr + y * cr;
        int px = (int)(rx * s + ox), py = H - 1 - (int)(ry * s + oy);
        if ((unsigned)px < (unsigned)W && (unsigned)py < (unsigned)H) {
            size_t i = (size_t)py * W + px;
            dens[i] += 1;
            cacc[i] += (float)k / (nm - 1) + (float)ry * 0.0f;
        }
    }
    float mx = 1;
    for (size_t i = 0; i < (size_t)W * H; i++) if (dens[i] > mx) mx = dens[i];
    float lmax = logf(1 + mx * 0.3f);
    float gamma = (float)P(c, "gamma", 0.6);
    fc_canvas *cv = canvas_new(W, H);
    // 背景：ぼけた森の光
    rgb b0 = PAL(c, 0), b1 = PAL(c, 1);
    canvas_vgradient(cv, b0, b1, 1.0f);
    for (int k = 0; k < 60; k++) {
        float bx = rng_f(&rng) * W, by = rng_f(&rng) * H, br = rng_range(&rng, 0.03f, 0.12f) * H;
        draw_ellipse(cv, bx, by, br, br, 0, rgb_mix(b1, PAL(c, 4), rng_f(&rng) * 0.5f), 0.08f, 0);
    }
    canvas_blur(cv, H * 0.02f);
    // 葉の影を少しずらして描くことで立体感
    for (int pass = 0; pass < 2; pass++) {
        int off = pass == 0 ? (int)(H * 0.006f) + 1 : 0;
        for (int yy = 0; yy < H; yy++)
            for (int xx = 0; xx < W; xx++) {
                int sx = xx - off, sy = yy - off;
                if (sx < 0 || sy < 0) continue;
                size_t i = (size_t)sy * W + sx;
                float dd = dens[i];
                if (dd <= 0) continue;
                float t = clampf(powf(logf(1 + dd) / lmax, gamma), 0, 1);
                if (pass == 0) { canvas_blend(cv, xx, yy, RGB3(0, 0, 0), t * 0.35f); continue; }
                float ci = cacc[i] / dd;
                float yv = (float)yy / H;
                rgb fg = rgb_mix(PAL(c, 2), PAL(c, 3), t);
                fg = rgb_mix(fg, PAL(c, 4), ci * 0.4f);
                fg = rgb_scale(fg, 0.85f + 0.3f * (1 - yv));
                canvas_blend(cv, xx, yy, fg, clampf(t * 1.9f, 0, 1));
            }
    }
    free(dens);
    free(cacc);
    canvas_to_rgbx(cv, out);
    canvas_free(cv);
    return 1;
}

// ================= 葉序（ヒマワリ・花・松かさ） =================
static void petal(fc_canvas *cv, float bx, float by, float tx, float ty, float width, rgb a, rgb b, int pointed, float alpha) {
    float dx = tx - bx, dy = ty - by, len = sqrtf(dx * dx + dy * dy) + 1e-6f;
    float nx = -dy / len, ny = dx / len;
    float pts[2 * 40];
    int k = 0;
    for (int i = 0; i <= 19; i++) {
        float t = (float)i / 19;
        float wv = pointed ? sinf(3.1416f * t) * (1 - 0.35f * t) : sqrtf(fmaxf(0, sinf(3.1416f * powf(t, 0.8f))));
        pts[k++] = bx + dx * t + nx * wv * width;
        pts[k++] = by + dy * t + ny * wv * width;
    }
    for (int i = 18; i >= 1; i--) {
        float t = (float)i / 19;
        float wv = pointed ? sinf(3.1416f * t) * (1 - 0.35f * t) : sqrtf(fmaxf(0, sinf(3.1416f * powf(t, 0.8f))));
        pts[k++] = bx + dx * t - nx * wv * width;
        pts[k++] = by + dy * t - ny * wv * width;
    }
    // 下の花弁に落ちる接触影（少し大きい輪郭を暗く）
    {
        float sp[2 * 40];
        float cxm = bx + dx * 0.5f, cym = by + dy * 0.5f;
        for (int i = 0; i < k / 2; i++) { sp[2 * i] = cxm + (pts[2 * i] - cxm) * 1.12f; sp[2 * i + 1] = cym + (pts[2 * i + 1] - cym) * 1.06f; }
        fill_polygon(cv, sp, k / 2, RGB3(0, 0, 0), alpha * 0.16f, NULL, NULL);
    }
    // グラデーションは帯状に描く
    fill_polygon(cv, pts, k / 2, rgb_mix(a, b, 0.5f), alpha, NULL, NULL);
    // 根元側を暗く、中央に筋
    for (int s = 0; s < 6; s++) {
        float t0 = s / 6.f, t1 = (s + 1) / 6.f;
        rgb col = rgb_mix(a, b, (t0 + t1) * 0.5f);
        float x0 = bx + dx * t0, y0 = by + dy * t0, x1 = bx + dx * t1, y1 = by + dy * t1;
        float w0 = (pointed ? sinf(3.1416f * t0) * (1 - 0.35f * t0) : sqrtf(fmaxf(0, sinf(3.1416f * powf(t0, 0.8f))))) * width * 0.85f;
        float w1 = (pointed ? sinf(3.1416f * t1) * (1 - 0.35f * t1) : sqrtf(fmaxf(0, sinf(3.1416f * powf(t1, 0.8f))))) * width * 0.85f;
        draw_capsule(cv, x0, y0, x1, y1, w0 * 0.9f, w1 * 0.9f, col, alpha * 0.55f, 0);
    }
    draw_capsule(cv, bx, by, bx + dx * 0.85f, by + dy * 0.85f, fmaxf(0.4f, width * 0.05f), 0.3f, rgb_scale(b, 0.78f), alpha * 0.5f, 0);
    // 葉脈のような細い筋（根元から扇状）と、中央の明るい膨らみ
    if (width > 3.f) {
        int nv = 4 + (int)(width / 6.f);
        if (nv > 9) nv = 9;
        for (int v = 0; v < nv; v++) {
            float f = ((v + 0.5f) / nv * 2 - 1) * 0.75f;
            float ex = bx + dx * 0.8f + nx * f * width * 0.8f, ey = by + dy * 0.8f + ny * f * width * 0.8f;
            draw_capsule(cv, bx + dx * 0.05f, by + dy * 0.05f, ex, ey, fmaxf(0.3f, width * 0.02f), 0.2f, rgb_scale(rgb_mix(a, b, 0.6f), 0.82f), alpha * 0.22f, 0);
        }
        draw_capsule(cv, bx + dx * 0.25f, by + dy * 0.25f, bx + dx * 0.7f, by + dy * 0.7f, width * 0.28f, width * 0.12f, rgb_mix(b, RGB3(1, 1, 1), 0.35f), alpha * 0.18f, 0);
    }
}

/// 花の本体を描く（背景なし）。同じ乱数で2回描いて透明度を求める
static void draw_flower(fc_canvas *cv, const fc_nctx *c, float cxp, float cyp, float R);

int nature_phyllotaxis(const fc_nctx *c, uint32_t *out) {
    int W = c->w, H = c->h;
    fc_canvas *cv = canvas_new(W, H);
    fc_rng rng = rng_make(c->seed + 991);
    int mode = c->mode;
    float cxp = W * 0.5f, cyp = H * 0.5f;
    float R = fminf(W, H) * 0.46f * (float)P(c, "size", 0.95);
    int tilt = mode != 7;
    // 背景：ぼけた葉
    if (mode == 7) canvas_vgradient(cv, PAL(c, 0), PAL(c, 1), 1.2f);
    else {
        canvas_vgradient(cv, rgb_scale(PAL(c, 0), 0.8f), PAL(c, 1), 1.f);
        for (int k = 0; k < 90; k++) {
            float bx = rng_f(&rng) * W, by = rng_f(&rng) * H, br = rng_range(&rng, 0.03f, 0.14f) * fminf(W, H);
            rgb bc = rgb_mix(PAL(c, 0), PAL(c, 1), rng_f(&rng));
            bc = rgb_scale(bc, rng_range(&rng, 0.7f, 1.4f));
            draw_ellipse(cv, bx, by, br, br, 0, bc, 0.25f, 0);
        }
        // 光の玉（ぼけ）
        for (int k = 0; k < 14; k++) {
            float bx = rng_f(&rng) * W, by = rng_f(&rng) * H * 0.7f, br = rng_range(&rng, 0.015f, 0.04f) * fminf(W, H);
            draw_ellipse(cv, bx, by, br, br, 0, rgb_mix(PAL(c, 1), RGB3(1, 1, 0.9f), 0.5f), 0.25f, 0);
        }
        canvas_blur(cv, fminf(W, H) * 0.025f);
    }
    if (!tilt) {
        draw_flower(cv, c, cxp, cyp, R);
        canvas_to_rgbx(cv, out);
        canvas_free(cv);
        return 1;
    }
    // ---- 茎（花の下へ）----
    float th = (float)(30.0 * M_PI / 180), roll = rng_range(&rng, -0.15f, 0.15f);
    float fcx = cxp, fcy = cyp - R * 0.08f;
    if (mode == 0 || mode == 1 || mode == 2 || mode == 3 || mode == 8) {
        rgb stem = rgb_mix(PAL(c, 0), RGB3(0.32f, 0.5f, 0.2f), 0.65f);
        float sx = fcx + R * 0.05f, sy = fcy + R * 0.1f;
        float ex = fcx + R * rng_range(&rng, -0.3f, 0.3f), ey = (float)H + 10;
        for (int i = 0; i < 24; i++) {
            float t0 = i / 24.f, t1 = (i + 1) / 24.f;
            float x0 = sx + (ex - sx) * t0 + sinf(t0 * 3.1416f) * R * 0.12f, x1 = sx + (ex - sx) * t1 + sinf(t1 * 3.1416f) * R * 0.12f;
            draw_capsule(cv, x0, sy + (ey - sy) * t0, x1, sy + (ey - sy) * t1, R * 0.035f, R * 0.04f, stem, 1, 1);
        }
    }
    // 地面・背景に落ちる影
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float dx = x - fcx - R * 0.15f, dy = (y - fcy - R * 0.35f) / 0.6f;
            float d = sqrtf(dx * dx + dy * dy) / (R * 1.1f);
            if (d < 1.3f) canvas_blend(cv, x, y, RGB3(0, 0, 0), smoothf(1.3f, 0.5f, d) * 0.3f);
        }
    // ---- 花を別の層に描き、差分で透明度を求めて、傾けて合成 ----
    int FW = (int)(R * 2.6f) + 4;
    fc_canvas *fb = canvas_new(FW, FW), *fw = canvas_new(FW, FW);
    for (size_t i = 0; i < (size_t)FW * FW * 3; i++) { fb->px[i] = 0; fw->px[i] = 1; }
    draw_flower(fb, c, FW * 0.5f, FW * 0.5f, R);
    draw_flower(fw, c, FW * 0.5f, FW * 0.5f, R);
    float D = R * 3.5f, cth = cosf(th), sth = sinf(th), cr = cosf(roll), sr = sinf(roll);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float X0 = x + 0.5f - fcx, Y0 = y + 0.5f - fcy;
            float X = X0 * cr + Y0 * sr, Y = -X0 * sr + Y0 * cr;
            float den = cth * D - Y * sth;
            if (den <= 1) continue;
            float v = Y * D / den, u = X * (D + v * sth) / D;
            float sx = u + FW * 0.5f, sy = v + FW * 0.5f;
            if (sx < 0 || sy < 0 || sx >= FW - 1 || sy >= FW - 1) continue;
            int ix = (int)sx, iy = (int)sy;
            float fx = sx - ix, fy = sy - iy;
            float cb[3], cw[3];
            for (int ch = 0; ch < 3; ch++) {
                #define BL(cn) ((cn)->px[3 * ((size_t)iy * FW + ix) + ch] * (1 - fx) * (1 - fy) + (cn)->px[3 * ((size_t)iy * FW + ix + 1) + ch] * fx * (1 - fy) + \
                                (cn)->px[3 * ((size_t)(iy + 1) * FW + ix) + ch] * (1 - fx) * fy + (cn)->px[3 * ((size_t)(iy + 1) * FW + ix + 1) + ch] * fx * fy)
                cb[ch] = BL(fb); cw[ch] = BL(fw);
                #undef BL
            }
            float a = 1.f - ((cw[0] - cb[0]) + (cw[1] - cb[1]) + (cw[2] - cb[2])) / 3.f;
            if (a <= 0.003f) continue;
            a = fminf(1, a);
            // 上を向いた面は明るく、手前（下側）はやや暗く
            float lit = 1.04f - 0.12f * (v / R);
            rgb col = RGB3(cb[0] / a * lit, cb[1] / a * lit, cb[2] / a * lit);
            canvas_blend(cv, x, y, col, a);
        }
    canvas_free(fb);
    canvas_free(fw);
    canvas_to_rgbx(cv, out);
    canvas_free(cv);
    return 1;
}

static void draw_flower(fc_canvas *cv, const fc_nctx *c, float cxp, float cyp, float R) {
    fc_rng rng = rng_make(c->seed);
    int mode = c->mode;
    int W = cv->w, H = cv->h;
    (void)W; (void)H;
    int n = (int)P(c, "count", 800);
    if (n < 5) n = 5;
    float golden = (float)(P(c, "divergence", 137.508) * M_PI / 180);
    float seedSize = (float)P(c, "seedSize", 1);
    int petals = (int)P(c, "petals", 34);
    float pl = (float)P(c, "petalLength", 0.6), pw = (float)P(c, "petalWidth", 0.5);
    float cr = (float)P(c, "centerRatio", 0.45), rnd = (float)P(c, "randomness", 0.15);
    if (mode == 0 || mode == 1 || mode == 8) {
        float Rd = R * cr;
        int layers = mode == 1 ? 1 : 2;
        for (int L = layers - 1; L >= 0; L--) {
            float len = R * (1 - cr) * fmaxf(0.1f, pl) * 1.7f * (1 - L * 0.18f);
            int cnt = petals > 0 ? petals : 1;
            for (int k = 0; k < cnt; k++) {
                float jr = fmaxf(rnd, 0.35f);
                float a = (float)k / cnt * 6.2832f + L * 3.1416f / cnt + rng_range(&rng, -1, 1) * jr * 0.12f;
                float l2 = len * (1 + rng_range(&rng, -1, 1) * jr * 0.2f);
                float bx = cxp + cosf(a) * Rd * 0.8f, by = cyp + sinf(a) * Rd * 0.8f;
                float tx = cxp + cosf(a + rng_range(&rng, -0.05f, 0.05f)) * (Rd * 0.8f + l2), ty = cyp + sinf(a) * (Rd * 0.8f + l2);
                float sh = 1 - L * 0.22f;
                rgb ca = rgb_vary(c, rgb_scale(PAL(c, 4), sh * 0.8f), &rng), cb = rgb_vary(c, rgb_scale(PAL(c, 5), sh), &rng);
                petal(cv, bx, by, tx, ty, l2 * pw * (mode == 1 ? 0.2f : 0.3f) * rng_range(&rng, 0.85f, 1.15f), ca, cb, mode != 1, 1);
            }
        }
        // 種子：黄金角の螺旋（中心ほど小さく明るい）
        float cn = Rd / sqrtf((float)n);
        draw_ellipse(cv, cxp, cyp, Rd * 1.02f, Rd * 1.02f, 0, rgb_scale(PAL(c, 2), 0.6f), 1, 0);
        for (int i = n - 1; i >= 0; i--) {
            float r = cn * sqrtf(i + 0.5f), th = i * golden;
            float x = cxp + cosf(th) * r, y = cyp + sinf(th) * r;
            float s = cn * 0.6f * seedSize * (0.7f + 0.5f * r / Rd);
            rgb col = rgb_mix(PAL(c, 3), PAL(c, 2), powf(r / Rd, 0.7f));
            col = rgb_scale(col, rng_range(&rng, 0.85f, 1.12f));
            draw_ellipse(cv, x, y, s, s * 0.85f, th, col, 1, 0.9f);
        }
        // 中央の膨らみのハイライト
        for (int y = (int)(cyp - Rd); y < cyp + Rd; y++)
            for (int x = (int)(cxp - Rd); x < cxp + Rd; x++) {
                float u = (x - cxp) / Rd, v = (y - cyp) / Rd;
                float q = u * u + v * v;
                if (q < 1) {
                    float l = (-u * 0.6f - v * 0.6f) * 0.5f + 0.5f;
                    canvas_blend(cv, x, y, l > 0.5f ? RGB3(1, 0.95f, 0.8f) : RGB3(0, 0, 0), fabsf(l - 0.5f) * 0.25f * (1 - q));
                }
            }
    } else if (mode == 2 || mode == 3 || mode == 6 || mode == 9) {
        for (int i = n - 1; i >= 0; i--) {
            float frac = sqrtf((i + 1.f) / n);
            float jr = fmaxf(rnd, 0.3f);
            float th = i * golden + rng_range(&rng, -1, 1) * jr * 0.05f;
            float r = R * frac * (1 + rng_range(&rng, -1, 1) * jr * 0.08f);
            float baseR = mode == 3 ? 0.08f : (mode == 9 ? 0.05f : 0.25f);
            float bx = cxp + cosf(th) * r * baseR, by = cyp + sinf(th) * r * baseR;
            float tx = cxp + cosf(th) * r, ty = cyp + sinf(th) * r;
            float wm = mode == 3 ? 0.09f : (mode == 9 ? 0.42f : (mode == 6 ? 0.36f : 0.3f));
            float wd = r * pw * wm + 1;
            rgb ca = rgb_mix(PAL(c, 4), PAL(c, 2), (1 - frac) * 0.6f);
            rgb cb = rgb_mix(PAL(c, 5), PAL(c, 3), (1 - frac) * 0.7f);
            float sh = 0.65f + 0.35f * frac;
            petal(cv, bx, by, tx, ty, wd, rgb_vary(c, rgb_scale(ca, sh), &rng), rgb_vary(c, rgb_scale(cb, sh), &rng), 1, 1);
        }
        if (mode == 9 || mode == 2) {
            float rc = R * cr * 0.32f;
            draw_ellipse(cv, cxp, cyp, rc, rc, 0, PAL(c, 3), 1, 0.8f);
            if (mode == 9)
                for (int i = 0; i < 24; i++) {
                    float rr = rc * 0.75f * sqrtf(i / 24.f), th = i * golden;
                    draw_ellipse(cv, cxp + cosf(th) * rr, cyp + sinf(th) * rr, rc * 0.08f, rc * 0.08f, 0, rgb_scale(PAL(c, 2), 0.7f), 1, 0.6f);
                }
        }
    } else if (mode == 4) {
        draw_ellipse(cv, cxp, cyp, R * 1.02f, R * 1.02f, 0, rgb_scale(PAL(c, 2), 0.5f), 1, 0);
        for (int i = n - 1; i >= 0; i--) {
            float frac = sqrtf((i + 1.f) / n), th = i * golden, r = R * frac;
            float sz = R * 0.15f * powf(frac, 0.6f) * seedSize;
            float ix = cxp + cosf(th) * fmaxf(0, r - sz), iy = cyp + sinf(th) * fmaxf(0, r - sz);
            float ox = cxp + cosf(th) * (r + sz * 0.35f), oy = cyp + sinf(th) * (r + sz * 0.35f);
            petal(cv, ix, iy, ox, oy, sz * 0.75f, rgb_scale(PAL(c, 4), 0.7f), PAL(c, 5), 0, 1);
            draw_capsule(cv, ox - cosf(th) * sz * 0.4f, oy - sinf(th) * sz * 0.4f, ox, oy, sz * 0.15f, sz * 0.05f, rgb_scale(PAL(c, 5), 1.15f), 0.6f, 0);
        }
    } else if (mode == 5) {
        for (int y = (int)(cyp - R); y < cyp + R; y++)
            for (int x = (int)(cxp - R); x < cxp + R; x++) {
                float u = (x - cxp) / R, v = (y - cyp) / R, q = u * u + v * v;
                if (q > 1) continue;
                float ang = atan2f(v, u);
                float rib = 0.5f + 0.5f * cosf(ang * 18 + sqrtf(q) * 2);
                float l = 0.55f + 0.45f * (1 - q) + 0.15f * rib - 0.2f * (u + v) * 0.5f;
                canvas_blend(cv, x, y, rgb_scale(rgb_mix(PAL(c, 5), PAL(c, 4), 1 - q), l), clampf((1 - sqrtf(q)) * R, 0, 1));
            }
        for (int i = 0; i < n; i++) {
            float frac = sqrtf((i + 0.5f) / n), th = i * golden;
            float x = cxp + cosf(th) * R * 0.95f * frac, y = cyp + sinf(th) * R * 0.95f * frac;
            float s = R * 0.012f * seedSize * (0.6f + frac);
            draw_ellipse(cv, x, y, s, s, 0, PAL(c, 6), 0.9f, 0.4f);
            for (int k = 0; k < 6; k++) {
                float a = rng_f(&rng) * 6.2832f, l = R * 0.05f * seedSize * rng_range(&rng, 0.5f, 1.2f);
                draw_capsule(cv, x, y, x + cosf(a) * l, y + sinf(a) * l, 0.6f, 0.2f, PAL(c, 3), 0.85f, 0);
            }
        }
        if (petals > 0) {
            int np = petals / 3 > 5 ? petals / 3 : 5;
            for (int k = 0; k < np; k++) {
                float a = (float)k / np * 6.2832f;
                petal(cv, cxp, cyp, cxp + cosf(a) * R * 0.2f, cyp + sinf(a) * R * 0.2f, R * 0.05f, PAL(c, 2), rgb_mix(PAL(c, 2), RGB3(1, 1, 1), 0.4f), 1, 1);
            }
        }
    } else {
        // タンポポの綿毛
        draw_capsule(cv, cxp + R * 0.15f, (float)H, cxp, cyp, R * 0.025f, R * 0.018f, PAL(c, 6), 1, 1);
        for (int i = 0; i < n; i++) {
            float frac = sqrtf((i + 0.5f) / n), th = i * golden;
            float z = 1 - 2 * frac * frac;             // 球面上の点
            float rr = sqrtf(fmaxf(0, 1 - z * z));
            float len = R * rng_range(&rng, 0.93f, 1.02f);
            float ex = cxp + cosf(th) * rr * len, ey = cyp + sinf(th) * rr * len;
            float sx = cxp + cosf(th) * rr * R * 0.12f, sy = cyp + sinf(th) * rr * R * 0.12f;
            float vis = 0.35f + 0.65f * (z * 0.5f + 0.5f);
            draw_capsule(cv, sx, sy, ex, ey, 0.45f, 0.3f, PAL(c, 4), 0.35f * vis, 0);
            for (int k = 0; k < 12; k++) {
                float a = th + (k / 11.f - 0.5f) * 2.6f;
                float l = R * 0.09f * seedSize;
                draw_capsule(cv, ex, ey, ex + cosf(a) * l, ey + sinf(a) * l, 0.35f, 0.2f, PAL(c, 5), 0.35f * vis, 0);
            }
            draw_ellipse(cv, sx, sy, R * 0.012f, R * 0.02f, th, PAL(c, 2), 0.9f, 0.3f);
        }
        draw_ellipse(cv, cxp, cyp, R * 0.1f, R * 0.1f, 0, PAL(c, 3), 1, 0.6f);
    }
}
