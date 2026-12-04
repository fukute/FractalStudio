// 星雲エンジン
//   ハッブル宇宙望遠鏡・ジェームズ・ウェッブ宇宙望遠鏡の画像に見られる特徴をもとに作っています。
//   ・発光ガス：Hα（電離水素・赤）、OIII（二重電離酸素・青緑）、SII（硫黄・金〜赤）
//   ・塵（暗黒星雲）：背景の光を吸収し、光源側の縁は明るく光る（創造の柱・宇宙の崖）
//   ・星：明るさはべき分布。光条はハッブル（4本）とウェッブ（6本＋水平の2本）
#include "fc_util.h"
#include "nature.h"

typedef struct {
    const fc_nctx *c;
    fc_noise nz, nz2;
    int W, H, mode, spikes, count;
    float scale, gas, ion, sulfur, dust, opacity, edge, turb, warp, fil, core, lightA, haze, stars, starB, galaxies, exposure, rot;
    float lx, ly, cr, sr, f0;
    int oct;
    rgb bg, ha, oiii, sii, dustc, rim, star;
    // 柱
    float px0[8], py0[8], px1[8], py1[8], pw0[8], pw1[8];
    // 反射星雲の明るい星
    float bsx[6], bsy[6], bsr[6];
    uint32_t *out;
} nbctx;

static inline float fb(const fc_noise *n, float x, float y, float z, int oct) { return fbm3(n, x, y, z, oct, 0.52f); }

/// 線分と点の距離と線分上の位置 t
static inline float seg_dist(float px, float py, float ax, float ay, float bx, float by, float *t) {
    float dx = bx - ax, dy = by - ay;
    float l2 = dx * dx + dy * dy + 1e-9f;
    float tt = clampf(((px - ax) * dx + (py - ay) * dy) / l2, 0, 1);
    *t = tt;
    float qx = ax + dx * tt - px, qy = ay + dy * tt - py;
    return sqrtf(qx * qx + qy * qy);
}

/// 塵の密度（0..1）
static float nb_dust(const nbctx *k, float u, float v) {
    const fc_noise *nz = &k->nz;
    float f = k->f0;
    float wu = u + k->warp * 0.12f * fb(nz, u * 2.f, v * 2.f, 1.3f, 4), wv = v + k->warp * 0.12f * fb(nz, u * 2.f + 4.f, v * 2.f, 2.1f, 4);
    float tex = fb(nz, wu * 1.6f * f, wv * 1.6f * f, 5.5f, k->oct) * 0.5f + 0.5f;
    float D = 0;
    switch (k->mode) {
        case 5: {
            // 馬頭星雲：首（左に傾いた柱）＋頭（左向きの楕円と鼻先）＋下の暗黒雲
            float ru = wu + 0.03f * fb(nz, wu * 10.f * f, wv * 10.f * f, 9.f, 4);
            float rv = wv + 0.03f * fb(nz, wu * 10.f * f + 3, wv * 10.f * f, 7.f, 4);
            float t;
            // 首：下の雲から立ちのぼり、少し左へ傾く
            float dn = seg_dist(ru, rv, 0.1f, -0.65f, 0.06f, 0.05f, &t) - (0.2f - 0.05f * t);
            // 頭：額（右上）から鼻先（左下）へ伸びる楕円（チェスのナイトの形）
            float hx = ru + 0.04f, hy = rv - 0.13f;
            float ca = cosf(0.65f), sa = sinf(0.65f);
            float ex = (hx * ca + hy * sa) / 0.23f, ey = (-hx * sa + hy * ca) / 0.12f;
            float dh = (sqrtf(ex * ex + ey * ey) - 1.f) * 0.12f;
            // 鼻先（左下へ細くなる）
            float dm = seg_dist(ru, rv, -0.12f, 0.02f, -0.27f, -0.12f, &t) - (0.075f - 0.025f * t);
            // 耳（頭の上、右寄り）
            float dr = seg_dist(ru, rv, 0.1f, 0.25f, 0.14f, 0.37f, &t) - 0.03f * (1 - t * 0.7f);
            float sd = fminf(fminf(dn, dh), fminf(dm, dr));
            D = smoothf(0.01f, -0.02f, sd);
            float base = smoothf(-0.4f, -0.62f, wv + 0.12f * fb(nz, wu * 2.5f, 0.f, 8.f, 6) - 0.06f * fabsf(wu));
            D = fmaxf(D, base);
            D *= 0.85f + 0.3f * tex;
            break;
        }
        case 1: {
            // 柱：根元から先端へ細くなる柱と、丸い頭
            for (int i = 0; i < k->count; i++) {
                float t;
                float ru = wu + 0.06f * fb(nz, wu * 3.5f * f, wv * 3.5f * f, 9.f + i, 4);
                float rv = wv + 0.06f * fb(nz, wu * 3.5f * f + 3, wv * 3.5f * f, 7.f + i, 4);
                float d = seg_dist(ru, rv, k->px0[i], k->py0[i], k->px1[i], k->py1[i], &t);
                float w = k->pw0[i] + (k->pw1[i] - k->pw0[i]) * t;
                // 先端の頭は少し太く、指のような突起
                float head = expf(-(1 - t) * (1 - t) * 60.f) * k->pw1[i] * 0.6f;
                float fingers = 0.04f * (fb(nz, ru * 6.f * f, rv * 6.f * f, 3.3f + i, 3)) * (0.4f + t);
                float sd = d - (w + head + fingers);
                float di = smoothf(0.03f, -0.05f, sd);
                // 根元は全体の塵の雲につながる
                D = fmaxf(D, di);
            }
            // 根元の大きな塵の雲（左下に厚く）
            float base = smoothf(-0.45f, -0.95f, wv + 0.25f * (wu * 0.3f) + 0.18f * fb(nz, wu * 1.5f, 0.f, 8.f, 6));
            D = fmaxf(D, base);
            D *= 0.6f + 0.55f * tex;
            break;
        }
        case 2: {
            // 宇宙の崖：下半分の塵の山並み（尾根はくっきり）と、立ちのぼる湯気のような筋
            // 尾根：大きな峰と谷、細かな凹凸（ridged ノイズで尖った峰）
            float r1 = 1.f - fabsf(fb(nz, wu * 0.8f * f, 0.5f, 3.3f, 3));
            float ridge = -0.22f + 0.22f * r1 + 0.22f * fb(nz, wu * 1.3f * f, 0.9f, 2.3f, 4) + 0.1f * fb(nz, wu * 3.5f * f, 1.5f, 6.1f, 5) + 0.035f * fb(nz, wu * 11.f * f, 2.5f, 1.1f, 4);
            float dv = wv - ridge;
            float body = smoothf(0.015f, -0.08f, dv);
            // 立ちのぼる湯気：やわらかく、上へ行くほど薄い
            float st = powf(1.f - fabsf(fb(nz, wu * 2.2f * f, wv * 0.7f * f - 0.3f, 4.4f, 5)), 3.f);
            float steam = st * expf(-fmaxf(0, dv) * 2.2f) * smoothf(-0.03f, 0.08f, dv);
            D = fmaxf(body * (0.7f + 0.4f * tex), steam * 0.35f);
            break;
        }
        case 3: {
            // 惑星状星雲：殻の縁の塵（ウェッブの画像ではオレンジ色の細い筋）
            float r = sqrtf(u * u + (v / 0.78f) * (v / 0.78f));
            float a = atan2f(v, u);
            float sp = fb(nz, cosf(a) * 4.f, sinf(a) * 4.f, r * 3.f, 5) * 0.5f + 0.5f;
            float shell = expf(-powf((r - 0.62f) / 0.07f, 2.f));
            D = shell * smoothf(0.45f, 0.75f, sp) * 0.8f;
            break;
        }
        case 4: D = 0; break;
        case 6: {
            float n = fb(nz, wu * 1.5f * f, wv * 1.5f * f, 2.f, k->oct) * 0.5f + 0.5f;
            D = smoothf(0.55f, 0.85f, n) * 0.5f;
            break;
        }
        default: {
            float n = fb(nz, wu * 1.4f * f, wv * 1.4f * f, 8.8f, k->oct) * 0.5f + 0.5f;
            n += 0.1f * fb(nz, wu * 6.f * f, wv * 6.f * f, 2.f, 3);
            D = smoothf(0.48f, 0.82f, n) * 0.85f;
            break;
        }
    }
    return clampf(D * k->dust, 0, 1.5f);
}

/// 発光（Hα, OIII, SII の強さ）
static void nb_emission(const nbctx *k, float u, float v, float *Eh, float *Eo, float *Es) {
    const fc_noise *nz = &k->nz2;
    float f = k->f0;
    float q1 = fb(nz, u * 0.6f, v * 0.6f, 1.1f, 5), q2 = fb(nz, u * 0.6f + 5.2f, v * 0.6f + 1.3f, 2.2f, 5);
    float wu = u + k->warp * 0.35f * q1, wv = v + k->warp * 0.35f * q2;
    // もこもこした雲状の構造（|ノイズ| を重ねる）＋細かな粒
    float soft = fb(nz, wu * 1.3f * f, wv * 1.3f * f, 6.6f, k->oct) * 0.5f + 0.5f;
    float bil = 0, amp = 0.5f, fr = 1.6f * f;
    for (int o = 0; o < k->oct; o++) { bil += amp * fabsf(noise3(nz, wu * fr, wv * fr, 3.7f + o)); amp *= 0.55f; fr *= 2.03f; }
    soft = clampf(soft * 0.6f + bil * 0.8f, 0, 1.2f);
    float fil = powf(1.f - fabsf(fb(nz, wu * 2.4f * f, wv * 2.4f * f, 7.7f, k->oct)), 8.f) * k->fil * 0.6f;
    float rr = sqrtf(u * u * 0.8f + v * v);
    float h = 0, o = 0, s = 0;
    switch (k->mode) {
        case 1: case 2: {
            // 柱・崖の背後の電離した空洞：青く広がるもや（ウェッブ）＋上側ほど明るい
            float glow = (0.3f + 0.7f * soft) * (0.45f + 0.55f * smoothf(-1.2f, 1.f, v * k->ly + u * k->lx));
            o = glow * 0.7f;
            h = glow * 0.3f * (0.4f + soft);
            s = glow * 0.1f;
            break;
        }
        case 3: {
            // 惑星状星雲：泡のような内側（青緑）、放射状の筋と結び目のある明るい輪（橙〜赤）、外へ淡く広がる不規則なハロー
            float a = atan2f(v, u);
            float wob = 1.f + 0.07f * fb(nz, cosf(a) * 1.5f, sinf(a) * 1.5f, 2.f, 3) + 0.03f * fb(nz, cosf(a) * 5.f, sinf(a) * 5.f, 4.f, 3);
            float r = sqrtf(u * u + (v / 0.8f) * (v / 0.8f)) / wob;
            // 放射状の筋（角度方向に細かく、半径方向に長い）
            float rad = fb(nz, cosf(a) * 14.f, sinf(a) * 14.f, r * 1.2f + 3.f, 4) * 0.5f + 0.5f;
            float rad2 = fb(nz, cosf(a) * 40.f, sinf(a) * 40.f, r * 2.5f, 3) * 0.5f + 0.5f;
            // 結び目（彗星状のこぶ）
            float knot = powf(clampf(fb(nz, u * 9.f * f, v * 9.f * f, 6.f, 4) * 0.5f + 0.5f, 0, 1), 4.f);
            float bubble = fb(nz, u * 2.2f * f, v * 2.2f * f, 9.f, 5) * 0.5f + 0.5f;
            o = smoothf(0.66f, 0.3f, r) * (0.35f + 0.75f * bubble) * (0.8f + 0.3f * rad);
            float ring = expf(-powf((r - 0.63f) / 0.085f, 2.f));
            h = ring * (0.35f + 0.9f * rad * rad + 1.2f * knot);
            // 外側のハロー：輪から外へ伸びる筋が、遠くほど薄くなる
            float halo = smoothf(0.6f, 0.75f, r) * expf(-(r - 0.6f) * 3.2f);
            h += halo * (0.12f + 0.55f * rad * rad2 + 0.25f * soft);
            s = ring * (0.25f + 0.6f * rad2) + halo * 0.2f * rad;
            break;
        }
        case 4: {
            // 超新星残骸：衝撃波の細い繊維（Hα と OIII が少しずれて重なる）
            // 大きな円弧（殻）に沿った、編み込まれたような細い繊維
            float cx = -0.35f, cy = -0.15f;
            float r = sqrtf((u - cx) * (u - cx) + (v - cy) * (v - cy)) + 0.12f * fb(nz, u * 1.2f, v * 1.2f, 5.f, 4);
            float shell = expf(-powf((r - 0.95f) / 0.13f, 2.f)) + 0.5f * expf(-powf((r - 0.72f) / 0.08f, 2.f));
            float ang = atan2f(v - cy, u - cx);
            // 殻に沿う向きに引き伸ばした座標
            float su = ang * 3.f, sv = r * 18.f;
            float fa = powf(1.f - fabsf(fb(nz, su * f, sv * 0.35f + fb(nz, su * 0.7f, 0.f, 1.f, 3) * 1.5f, 3.3f, k->oct)), 16.f);
            float fb2 = powf(1.f - fabsf(fb(nz, su * f + 0.4f, sv * 0.35f + 0.25f + fb(nz, su * 0.7f, 0.f, 1.f, 3) * 1.5f, 3.3f, k->oct)), 16.f);
            float patch = smoothf(-0.2f, 0.4f, fb(nz, su * 0.4f, 1.f, 9.f, 3));
            h = shell * patch * fa * 2.6f * (0.5f + k->fil * 0.6f);
            o = shell * patch * fb2 * 2.0f * (0.5f + k->fil * 0.6f);
            s = h * 0.2f;
            h += 0.04f * soft * shell;
            break;
        }
        case 5: {
            // 馬頭星雲：縦の筋のある Hα の幕
            float curtain = fb(nz, u * 5.f * f, v * 0.9f * f, 4.1f, k->oct) * 0.5f + 0.5f;
            h = (0.45f + 0.75f * curtain) * smoothf(-1.1f, 0.6f, v) * (0.7f + 0.3f * soft);
            o = 0.08f * soft;
            s = 0.15f * curtain;
            break;
        }
        case 6: {
            // 反射星雲：明るい星の周りに青い筋（星の光を塵が散乱）
            float acc = 0;
            for (int i = 0; i < 6; i++) {
                float dx = u - k->bsx[i], dy = v - k->bsy[i];
                float d = sqrtf(dx * dx + dy * dy);
                acc += expf(-d / (k->bsr[i] * 0.6f + 1e-3f)) * (i == 0 ? 1.3f : 0.8f);
            }
            float streak = 0.5f + 0.5f * fb(nz, wu * 2.f * f + wv * 3.f, wv * 0.5f * f, 5.2f, k->oct);
            o = acc * (0.35f + 0.9f * streak * streak);
            h = 0.05f * soft;
            break;
        }
        default: {
            // 散光星雲（オリオン型）
            float shape = smoothf(0.25f, 0.85f, (fb(nz, wu * 0.45f, wv * 0.45f, 3.3f, 4) * 0.5f + 0.5f) + 0.45f - rr * 0.38f);
            float E = shape * (0.7f * soft * soft + 0.5f * fil * (0.3f + soft));
            float ionz = smoothf(0.95f, 0.25f, rr + 0.3f * q1 - 0.25f * soft);
            h = E * (1.f - 0.85f * ionz);
            o = E * ionz * 1.4f;
            s = E * fil * 0.6f;
            o += powf(E, 3.f) * ionz * 0.8f;                       // 明るい中心部
            break;
        }
    }
    float g = k->gas;
    float ion = k->ion * 2.f;                                     // 0..2（1 が標準）
    *Eh = h * g * (2.f - ion) * 0.5f * 1.4f;
    *Eo = o * g * ion * 0.5f * 1.4f;
    *Es = s * g * k->sulfur * 2.f;
    // 中心の明るさ
    if (k->mode == 0 || k->mode == 3) {
        float cb = expf(-rr * rr / 0.02f) * k->core;
        *Eo += cb * 0.6f; *Eh += cb * 0.3f;
    }
}

/// 星（光条の種類つき）
static rgb nb_stars(const nbctx *k, int px, int py, float dens, float bright, int front) {
    const int C = 7;
    int cx = px / C, cy = py / C;
    rgb acc = RGB3(0, 0, 0);
    uint32_t sd = k->c->seed + (front ? 9001u : 0u);
    int R = 3;
    for (int j = -R; j <= R; j++)
        for (int i = -R; i <= R; i++) {
            int gx = cx + i, gy = cy + j;
            float h = hash2i(gx, gy, sd + 101);
            if (h > 0.2f * dens) continue;
            float hb = hash2i(gx, gy, sd + 202);
            float b = (powf(hb, 120.f) * 12.f + powf(hb, 4.f) * 0.3f) * bright;
            float sx = (gx + hash2i(gx, gy, sd + 303)) * C, sy = (gy + hash2i(gx, gy, sd + 404)) * C;
            float dx = px + 0.5f - sx, dy = py + 0.5f - sy;
            float r2 = dx * dx + dy * dy;
            if (r2 > 900) continue;
            float sig = 0.45f + 0.75f * sqrtf(fminf(b, 6.f));
            float I = b * expf(-r2 / (2 * sig * sig)) + b * 0.06f / (1.f + r2 * 0.12f);
            if (k->spikes && b > 4.f) {
                float L = 4.f * b;
                float sp = 0;
                if (k->spikes == 1) {
                    // ハッブル：4本
                    sp = expf(-fabsf(dy) * 1.5f) * expf(-fabsf(dx) / L) + expf(-fabsf(dx) * 1.5f) * expf(-fabsf(dy) / L);
                } else {
                    // ウェッブ：60°おきの6本＋水平の短い2本
                    for (int a = 0; a < 3; a++) {
                        float an = (float)M_PI / 2 + a * (float)M_PI / 3;
                        float ux = cosf(an), uy = sinf(an);
                        float along = dx * ux + dy * uy, perp = -dx * uy + dy * ux;
                        sp += expf(-fabsf(perp) * 1.4f) * expf(-fabsf(along) / L);
                    }
                    sp += 0.5f * expf(-fabsf(dy) * 1.6f) * expf(-fabsf(dx) / (L * 0.55f));
                }
                I += sp * 0.09f * b;
            }
            if (I < 1e-4f) continue;
            float t = hash2i(gx, gy, sd + 505);
            rgb sc = t < 0.3f ? RGB3(0.72f, 0.82f, 1.f) : (t < 0.75f ? RGB3(1.f, 0.97f, 0.92f) : RGB3(1.f, 0.78f, 0.55f));
            sc = rgb_mix(sc, k->star, 0.35f);
            acc = rgb_add(acc, rgb_scale(sc, I));
        }
    return acc;
}

/// 背景の遠い銀河（小さな楕円のにじみ）
static rgb nb_galaxies(const nbctx *k, int px, int py) {
    const int C = 40;
    int cx = px / C, cy = py / C;
    rgb acc = RGB3(0, 0, 0);
    for (int j = -1; j <= 1; j++)
        for (int i = -1; i <= 1; i++) {
            int gx = cx + i, gy = cy + j;
            if (hash2i(gx, gy, k->c->seed + 777) > k->galaxies) continue;
            float sx = (gx + hash2i(gx, gy, k->c->seed + 778)) * C, sy = (gy + hash2i(gx, gy, k->c->seed + 779)) * C;
            float a = hash2i(gx, gy, k->c->seed + 780) * 3.14159f, e = 0.3f + 0.6f * hash2i(gx, gy, k->c->seed + 781);
            float sz = 1.5f + 4.f * hash2i(gx, gy, k->c->seed + 782);
            float dx = px - sx, dy = py - sy;
            float ux = dx * cosf(a) + dy * sinf(a), uy = (-dx * sinf(a) + dy * cosf(a)) / e;
            float q = (ux * ux + uy * uy) / (sz * sz);
            if (q > 9) continue;
            float I = expf(-q) * 0.12f;
            acc = rgb_add(acc, rgb_scale(hash2i(gx, gy, k->c->seed + 783) < 0.6f ? RGB3(1.f, 0.75f, 0.5f) : RGB3(0.85f, 0.9f, 1.f), I));
        }
    return acc;
}

static void nb_row(void *cp, int y) {
    nbctx *k = (nbctx *)cp;
    if (CANCELLED(k->c)) return;
    int W = k->W, H = k->H;
    for (int x = 0; x < W; x++) {
        // 画面座標 → 星雲の座標（縦 -1..1、y 上向き）
        float sx = ((x + 0.5f) - W * 0.5f) / (H * 0.5f), sy = (H * 0.5f - (y + 0.5f)) / (H * 0.5f);
        float u = (sx * k->cr - sy * k->sr) / k->scale, v = (sx * k->sr + sy * k->cr) / k->scale;
        float D = nb_dust(k, u, v);
        float eps = 0.006f / k->scale;
        float Dx = nb_dust(k, u + eps, v) - D, Dy = nb_dust(k, u, v + eps) - D;
        float gl = sqrtf(Dx * Dx + Dy * Dy) / eps;
        float Eh, Eo, Es;
        nb_emission(k, u, v, &Eh, &Eo, &Es);
        // 背景
        float hz = fb(&k->nz2, u * 0.8f, v * 0.8f, 12.f, 4) * 0.5f + 0.5f;
        rgb col = rgb_scale(k->bg, 0.6f + 0.8f * hz * k->haze);
        col = rgb_add(col, nb_galaxies(k, x, y));
        col = rgb_add(col, nb_stars(k, x, y, k->stars, k->starB * 0.8f, 0));
        // 発光ガス
        rgb em = rgb_add(rgb_add(rgb_scale(k->ha, Eh), rgb_scale(k->oiii, Eo)), rgb_scale(k->sii, Es));
        col = rgb_add(col, em);
        // 塵：背後の光を吸収し、塵そのものも照らされて見える
        float A = expf(-D * k->opacity * 4.f);
        // 光源側にずらした点の密度が低いほど、その部分は明るく照らされている
        float Dl = nb_dust(k, u + k->lx * 0.05f, v + k->ly * 0.05f);
        float lit = clampf(1.f - Dl * 1.2f, 0, 1);
        float tex = fb(&k->nz, u * 2.5f * k->f0, v * 2.5f * k->f0, 11.f, 5) * 0.5f + 0.5f;
        float texAmt = (k->mode == 0) ? 0.25f : 0.6f;
        rgb body = rgb_scale(k->dustc, (0.18f + 0.9f * lit) * (1.f - texAmt * 0.5f + texAmt * tex));
        // 塵の中にも少し発光が透けて見える
        body = rgb_add(body, rgb_scale(em, 0.15f));
        float cov = clampf(D * k->opacity * (k->mode == 0 ? 0.7f : 1.6f), 0, 1);
        if (k->mode == 0) body = rgb_scale(body, 0.45f);
        col = rgb_mix(rgb_scale(col, A), body, cov * (1 - A * 0.4f));
        // 光源に面した縁が光る（光蒸発している縁）
        if (gl > 0.01f) {
            float nx = -Dx / (gl * eps), ny = -Dy / (gl * eps);           // 外向き
            float face = fmaxf(0.f, nx * k->lx + ny * k->ly);
            float band = clampf(gl * 0.06f, 0, 1) * smoothf(0.15f, 0.6f, D);
            float rimI = face * band * k->edge * (0.3f + 0.9f * tex * tex);
            col = rgb_add(col, rgb_scale(rgb_mix(k->rim, k->ha, 0.35f), rimI));
        }
        // 手前の星（塵に隠れない）
        col = rgb_add(col, nb_stars(k, x, y, k->stars * 0.25f, k->starB, 1));
        // 惑星状星雲の中心星
        if (k->mode == 3) {
            float d2 = (sx * sx + sy * sy) * H * H * 0.25f;
            col = rgb_add(col, rgb_scale(k->star, 3.f * expf(-d2 / 8.f) + 0.4f * expf(-d2 / 200.f)));
        }
        // 露出とトーン
        col = rgb_scale(col, k->exposure);
        col.r = 1.f - expf(-col.r * 1.25f);
        col.g = 1.f - expf(-col.g * 1.25f);
        col.b = 1.f - expf(-col.b * 1.25f);
        k->out[(size_t)y * W + x] = pack_srgb(col);
    }
}

int nature_nebula(const fc_nctx *c, uint32_t *out) {
    nbctx k;
    memset(&k, 0, sizeof k);
    k.c = c;
    k.W = c->w; k.H = c->h; k.mode = c->mode; k.out = out;
    noise_init(&k.nz, c->seed);
    noise_init(&k.nz2, c->seed + 1234);
    k.scale = (float)P(c, "scale", 1);
    k.gas = (float)P(c, "gas", 1);
    k.ion = (float)P(c, "ionization", 0.5);
    k.sulfur = (float)P(c, "sulfur", 0.3);
    k.dust = (float)P(c, "dust", 1);
    k.opacity = (float)P(c, "dustOpacity", 0.7);
    k.edge = (float)P(c, "edgeGlow", 1);
    k.turb = (float)P(c, "turbulence", 0.5);
    k.warp = (float)P(c, "warp", 0.8);
    k.fil = (float)P(c, "filaments", 0.8);
    k.core = (float)P(c, "core", 1);
    k.lightA = (float)(P(c, "lightAngle", 90) * M_PI / 180);
    k.haze = (float)P(c, "haze", 0.5);
    k.stars = (float)P(c, "starCount", 1);
    k.starB = (float)P(c, "starBrightness", 1);
    k.spikes = (int)P(c, "spikes", 2);
    k.galaxies = (float)P(c, "galaxies", 0.3);
    k.exposure = (float)P(c, "exposure", 1);
    k.rot = (float)(P(c, "rotation", 0) * M_PI / 180);
    k.count = (int)P(c, "count", 3);
    if (k.count < 1) k.count = 1;
    if (k.count > 8) k.count = 8;
    k.lx = cosf(k.lightA); k.ly = sinf(k.lightA);
    k.cr = cosf(k.rot); k.sr = sinf(k.rot);
    k.f0 = 0.6f + k.turb * 1.4f;
    k.oct = 4 + (int)(k.turb * 5);
    k.bg = PAL(c, 0); k.ha = PAL(c, 1); k.oiii = PAL(c, 2); k.sii = PAL(c, 3);
    k.dustc = PAL(c, 4); k.rim = PAL(c, 5); k.star = PAL(c, 6);
    fc_rng rng = rng_make(c->seed);
    // 柱の配置（左下から斜めに立つ、手前ほど大きい）
    float aspect = (float)k.W / k.H;
    for (int i = 0; i < k.count; i++) {
        float f = k.count == 1 ? 0.5f : (float)i / (k.count - 1);
        // 左の柱が最も高く太い（創造の柱の配置に近い）
        float bx = (-0.6f + 1.2f * f) * aspect * 0.75f + rng_range(&rng, -0.08f, 0.08f);
        float big = 1.f - 0.45f * f;
        float hgt = (0.95f + 0.85f * big) * rng_range(&rng, 0.8f, 1.05f);
        float lean = 0.25f + rng_range(&rng, -0.12f, 0.15f);
        k.px0[i] = bx - lean * 0.3f; k.py0[i] = -1.3f;
        k.px1[i] = bx + lean; k.py1[i] = -1.3f + hgt;
        k.pw0[i] = rng_range(&rng, 0.17f, 0.24f) * (0.6f + 0.6f * big);
        k.pw1[i] = k.pw0[i] * rng_range(&rng, 0.3f, 0.55f);
    }
    for (int i = 0; i < 6; i++) {
        k.bsx[i] = rng_range(&rng, -0.8f, 0.8f) * aspect;
        k.bsy[i] = rng_range(&rng, -0.7f, 0.7f);
        k.bsr[i] = rng_range(&rng, 0.12f, 0.35f) * (i == 0 ? 1.6f : 1.f);
    }
    fc_parallel_for(k.H, nb_row, &k);
    // 反射星雲：散乱光の源となる明るい星を最後に描き足す
    if (k.mode == 6) {
        for (int i = 0; i < 6; i++) {
            float sx = k.bsx[i] * k.scale * k.H * 0.5f + k.W * 0.5f, sy = k.H * 0.5f - k.bsy[i] * k.scale * k.H * 0.5f;
            for (int y = (int)sy - 40; y < sy + 40; y++)
                for (int x = (int)sx - 40; x < sx + 40; x++) {
                    if (x < 0 || y < 0 || x >= k.W || y >= k.H) continue;
                    float dx = x - sx, dy = y - sy, r2 = dx * dx + dy * dy;
                    float I = 1.6f * expf(-r2 / 6.f) + 0.25f * expf(-r2 / 120.f);
                    float sp = 0;
                    if (k.spikes) sp = expf(-fabsf(dy) * 1.2f) * expf(-fabsf(dx) / 25.f) + expf(-fabsf(dx) * 1.2f) * expf(-fabsf(dy) / 25.f);
                    I += sp * 0.5f;
                    uint32_t p = out[(size_t)y * k.W + x];
                    float r = (p & 255) / 255.f, g = ((p >> 8) & 255) / 255.f, b = ((p >> 16) & 255) / 255.f;
                    r = fminf(1, r + I * 0.85f); g = fminf(1, g + I * 0.9f); b = fminf(1, b + I);
                    out[(size_t)y * k.W + x] = pack_srgb(RGB3(r, g, b));
                }
        }
    }
    return !CANCELLED(c);
}
