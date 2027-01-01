// 高低差（ハイトフィールド）レンダラ：2段階 DDA によるレイトレース、影、水面、霧
#include "fcore.h"
#include "fc_util.h"

typedef struct { float x, y, z; } v3;
static inline v3 V3(float x, float y, float z) { v3 r = {x, y, z}; return r; }
static inline v3 vadd(v3 a, v3 b) { return V3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline v3 vsub(v3 a, v3 b) { return V3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline v3 vmul(v3 a, float s) { return V3(a.x * s, a.y * s, a.z * s); }
static inline float vdot(v3 a, v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline v3 vnorm(v3 a) { float l = sqrtf(vdot(a, a)); return l > 0 ? vmul(a, 1.f / l) : V3(0, 1, 0); }
static inline v3 vload(const float *f) { return V3(f[0], f[1], f[2]); }

int fc_hf_block_count(int gw, int gh, int bs) { return ((gw + bs - 1) / bs) * ((gh + bs - 1) / bs); }

void fc_hf_build_blocks(int gw, int gh, const float *h, int bs, float *out) {
    int nbx = (gw + bs - 1) / bs, nbz = (gh + bs - 1) / bs;
    for (int bz = 0; bz < nbz; bz++)
        for (int bx = 0; bx < nbx; bx++) {
            float m = 0;
            int i0 = bx * bs - 1, i1 = bx * bs + bs + 1, j0 = bz * bs - 1, j1 = bz * bs + bs + 1;
            for (int j = j0; j <= j1; j++) {
                if (j < 0 || j >= gh) continue;
                for (int i = i0; i <= i1; i++) {
                    if (i < 0 || i >= gw) continue;
                    float v = h[(size_t)j * gw + i];
                    if (v > m) m = v;
                }
            }
            out[bz * nbx + bx] = m;
        }
}

void fc_hf_extreme_rows(int gw, int gh, const float *src, int wantMax, float *dst, int y0, int y1) {
    const float s = wantMax ? -1.f : 1.f;
    for (int y = y0; y < y1; y++) {
        const float *a = src + (size_t)(y > 0 ? y - 1 : y) * gw, *b = src + (size_t)y * gw;
        const float *c = src + (size_t)(y < gh - 1 ? y + 1 : y) * gw;
        float *o = dst + (size_t)y * gw;
        for (int x = 0; x < gw; x++) {
            float m = s * b[x];
            for (int i = x > 0 ? x - 1 : x, e = x < gw - 1 ? x + 1 : x; i <= e; i++) {
                float u = s * a[i], v = s * b[i], w = s * c[i];
                if (u < m) m = u;
                if (v < m) m = v;
                if (w < m) m = w;
            }
            o[x] = s * m;
        }
    }
}

static void blur1(const float *src, float *dst, int w, int h, int r) {
    float *tmp = (float *)malloc(sizeof(float) * (size_t)w * h);
    float inv = 1.f / (2 * r + 1);
    for (int y = 0; y < h; y++) {
        const float *s = src + (size_t)y * w;
        float acc = 0;
        for (int k = -r; k <= r; k++) acc += s[k < 0 ? 0 : (k >= w ? w - 1 : k)];
        for (int x = 0; x < w; x++) {
            tmp[(size_t)y * w + x] = acc * inv;
            int xo = x - r < 0 ? 0 : x - r, xi = x + r + 1 >= w ? w - 1 : x + r + 1;
            acc += s[xi] - s[xo];
        }
    }
    for (int x = 0; x < w; x++) {
        float acc = 0;
        for (int k = -r; k <= r; k++) acc += tmp[(size_t)(k < 0 ? 0 : (k >= h ? h - 1 : k)) * w + x];
        for (int y = 0; y < h; y++) {
            dst[(size_t)y * w + x] = acc * inv;
            int yo = y - r < 0 ? 0 : y - r, yi = y + r + 1 >= h ? h - 1 : y + r + 1;
            acc += tmp[(size_t)yi * w + x] - tmp[(size_t)yo * w + x];
        }
    }
    free(tmp);
}

/// 谷の暗さを決めるための、広くぼかした高さを 2 段階
static void ao_blurs(int gw, int gh, const float *h, int r1, int r2, float *b1, float *b2) {
    blur1(h, b1, gw, gh, r1);
    blur1(b1, b1, gw, gh, r1);
    blur1(h, b2, gw, gh, r2);
    blur1(b2, b2, gw, gh, r2);
}

void fc_hf_compute_ao(int gw, int gh, const float *h, float heightScale, float strength, float *out) {
    size_t n = (size_t)gw * gh;
    float *b1 = (float *)malloc(sizeof(float) * n), *b2 = (float *)malloc(sizeof(float) * n);
    int r1 = gh / 128 + 1, r2 = gh / 24 + 2;
    ao_blurs(gw, gh, h, r1, r2, b1, b2);
    float cs = 2.f / gh;
    for (size_t i = 0; i < n; i++) {
        float d1 = (b1[i] - h[i]) * heightScale / (r1 * cs * 2.f);
        float d2 = (b2[i] - h[i]) * heightScale / (r2 * cs * 2.f);
        float occ = clampf(d1 * 0.6f + d2 * 0.6f, 0.f, 1.f);
        out[i] = 1.f - strength * occ;
    }
    free(b1);
    free(b2);
}

// ---------- グリッド参照 ----------
/// 地形 1 枚。p->win* があるときは、全体の粗い地形の上に、見えている所だけの細かい地形を重ねて持つ
typedef struct {
    int gw, gh, nbx, nbz, B;
    const float *height, *color, *ao, *blockMax;
    float X0, Z0, X1, Z1, cs;
    float cX0, cZ0, cX1, cZ1;   // 受け持つ範囲。まわりに続きの地形があれば、縁は向こうに任せる（縁では傾きが正しく出ないため）
} hfgrid;
typedef struct {
    const fc_hf_params *p;
    float X0, Z0, cs, hs, hmax;
    hfgrid g[1];                // 全体の地形
    hfgrid w[FC_HF_WIN];        // 見えている所だけの細かい地形
    int nw;
    hfgrid o[FC_HF_OUTER];      // まわりの地形（内側から順）
    int no;
    const hfgrid *list[1 + FC_HF_WIN + FC_HF_OUTER];    // 細かい順。重なる所では前のものを使う。最後はいちばん外側
    int nl;
    float EX0, EZ0, EX1, EZ1;   // まわりも含めた端
} hfctx;

static inline float Hc(const hfgrid *g, int i, int j) {
    if (i < 0) i = 0; if (j < 0) j = 0;
    if (i >= g->gw) i = g->gw - 1;
    if (j >= g->gh) j = g->gh - 1;
    return g->height[(size_t)j * g->gw + i];
}
/// グリッド座標 (gx,gz)（セル単位）での双線形高さ（サンプルはセル中心）
static inline float Hbil(const hfgrid *g, float gx, float gz) {
    float x = gx - 0.5f, z = gz - 0.5f;
    int i = (int)floorf(x), j = (int)floorf(z);
    float u = x - i, v = z - j;
    float a, b, c, d;
    if (i >= 0 && j >= 0 && i + 1 < g->gw && j + 1 < g->gh) {
        const float *q = g->height + (size_t)j * g->gw + i;
        a = q[0]; b = q[1]; c = q[g->gw]; d = q[g->gw + 1];
    } else {
        a = Hc(g, i, j); b = Hc(g, i + 1, j); c = Hc(g, i, j + 1); d = Hc(g, i + 1, j + 1);
    }
    return (a * (1 - u) + b * u) * (1 - v) + (c * (1 - u) + d * u) * v;
}
static inline v3 colorAt(const hfgrid *g, float gx, float gz, int nearest) {
    if (nearest) {
        int i = (int)gx, j = (int)gz;
        if (i < 0) i = 0; if (j < 0) j = 0;
        if (i >= g->gw) i = g->gw - 1;
        if (j >= g->gh) j = g->gh - 1;
        const float *c = g->color + 3 * ((size_t)j * g->gw + i);
        return V3(c[0], c[1], c[2]);
    }
    float x = gx - 0.5f, z = gz - 0.5f;
    int i = (int)floorf(x), j = (int)floorf(z);
    float u = x - i, v = z - j;
    v3 r = V3(0, 0, 0);
    for (int k = 0; k < 4; k++) {
        int ii = i + (k & 1), jj = j + (k >> 1);
        if (ii < 0) ii = 0; if (jj < 0) jj = 0;
        if (ii >= g->gw) ii = g->gw - 1;
        if (jj >= g->gh) jj = g->gh - 1;
        float w = ((k & 1) ? u : 1 - u) * ((k >> 1) ? v : 1 - v);
        const float *c = g->color + 3 * ((size_t)jj * g->gw + ii);
        r = vadd(r, V3(c[0] * w, c[1] * w, c[2] * w));
    }
    return r;
}
static inline float aoAt(const hfgrid *g, float gx, float gz) {
    if (!g->ao) return 1.f;
    int i = (int)gx, j = (int)gz;
    if (i < 0) i = 0; if (j < 0) j = 0;
    if (i >= g->gw) i = g->gw - 1;
    if (j >= g->gh) j = g->gh - 1;
    return g->ao[(size_t)j * g->gw + i];
}
static inline int inside(const hfgrid *g, float x, float z) { return x >= g->cX0 && x <= g->cX1 && z >= g->cZ0 && z <= g->cZ1; }
/// その場所の地形（細かい窓は除く）
static inline const hfgrid *baseAt(const hfctx *H, float x, float z) {
    if (!H->no || inside(&H->g[0], x, z)) return &H->g[0];
    for (int k = 0; k < H->no - 1; k++) if (inside(&H->o[k], x, z)) return &H->o[k];
    return &H->o[H->no - 1];
}
/// その場所の色や高さを読む地形（細かいほうがあればそちら）
static inline const hfgrid *gridAt(const hfctx *H, float x, float z) {
    for (int k = 0; k < H->nl - 1; k++) if (inside(H->list[k], x, z)) return H->list[k];
    return H->list[H->nl - 1];
}

/// レイと 1 枚の地形の交差を tminLimit〜tmaxLimit の間で調べる。成功で 1
static int trace_grid(const hfctx *H, const hfgrid *G, v3 ro, v3 rd, float tminLimit, float tmaxLimit, float *tHit, v3 *nHit, int anyHit) {
    const fc_hf_params *p = H->p;
    // 床（高さ 0）ちょうどの所を、丸めの誤差で通り抜けないように、下は少し余らせる
    float bmin[3] = {G->X0, -2e-4f, G->Z0}, bmax[3] = {G->X1, H->hmax * 1.001f + 1e-6f, G->Z1};
    float o[3] = {ro.x, ro.y, ro.z}, d[3] = {rd.x, rd.y, rd.z};
    float t0 = tminLimit, t1 = tmaxLimit;
    int entryAxis = -1;
    for (int a = 0; a < 3; a++) {
        if (fabsf(d[a]) < 1e-12f) {
            if (o[a] < bmin[a] || o[a] > bmax[a]) return 0;
        } else {
            float inv = 1.f / d[a];
            float ta = (bmin[a] - o[a]) * inv, tb = (bmax[a] - o[a]) * inv;
            if (ta > tb) { float t = ta; ta = tb; tb = t; }
            if (ta > t0) { t0 = ta; entryAxis = a; }
            if (tb < t1) t1 = tb;
            if (t0 > t1) return 0;
        }
    }
    const int cols = p->columns;
    const float cs = G->cs, hs = H->hs, ics = 1.f / cs;
    const int B = G->B;
    const float bcs = cs * B;
    // ブロック DDA
    float sx = ro.x + rd.x * t0, sz = ro.z + rd.z * t0;
    int bx = (int)floorf((sx - G->X0) / bcs), bz = (int)floorf((sz - G->Z0) / bcs);
    if (bx < 0) bx = 0; if (bz < 0) bz = 0;
    if (bx >= G->nbx) bx = G->nbx - 1;
    if (bz >= G->nbz) bz = G->nbz - 1;
    int stepX = rd.x > 0 ? 1 : -1, stepZ = rd.z > 0 ? 1 : -1;
    const int useX = fabsf(rd.x) > 1e-12f, useZ = fabsf(rd.z) > 1e-12f;
    const float irx = useX ? 1.f / rd.x : 0, irz = useZ ? 1.f / rd.z : 0;
    float tDx = useX ? bcs * fabsf(irx) : 1e30f;
    float tDz = useZ ? bcs * fabsf(irz) : 1e30f;
    // 境目までの距離は、地形に入る点から測る。カメラから測ると、真下に近い向きで
    // 桁が落ちて大きく狂い、面を見失ったり、影でないところが影になったりする（ざらざらの原因だった）
    float nextX = useX ? t0 + ((G->X0 + (bx + (stepX > 0)) * bcs) - sx) * irx : 1e30f;
    float nextZ = useZ ? t0 + ((G->Z0 + (bz + (stepZ > 0)) * bcs) - sz) * irz : 1e30f;
    float tb0 = t0;
    int lastAxis = entryAxis == 1 ? -1 : (entryAxis == 0 ? 0 : (entryAxis == 2 ? 2 : -1));
    // なめらかな面は、四隅の点が変わる所（セルの中心どうしを結んだ線）で区切って進む
    const float off = cols ? 0.f : 0.5f;
    for (int blocks = 2 * (G->nbx + G->nbz) + 8; blocks > 0 && tb0 < t1 && bx >= 0 && bz >= 0 && bx < G->nbx && bz < G->nbz; blocks--) {
        float tb1 = fmaxf(tb0, fminf(fminf(nextX, nextZ), t1));
        float ya = ro.y + rd.y * tb0, yb = ro.y + rd.y * tb1;
        float bm = G->blockMax[bz * G->nbx + bx] * hs;
        if (fminf(ya, yb) <= bm) {
            // セル DDA（ブロック内）
            float t = tb0;
            float gx = (ro.x + rd.x * t - G->X0) * ics - off, gz = (ro.z + rd.z * t - G->Z0) * ics - off;
            int i = (int)floorf(gx + 1e-4f * stepX), j = (int)floorf(gz + 1e-4f * stepZ);
            int imin = bx * B, imax = bx * B + B - 1, jmin = bz * B, jmax = bz * B + B - 1;
            if (imax >= G->gw) imax = G->gw - 1;
            if (jmax >= G->gh) jmax = G->gh - 1;
            if (cols) {
                if (i < imin) i = imin; if (i > imax) i = imax;
                if (j < jmin) j = jmin; if (j > jmax) j = jmax;
            }
            float cDx = useX ? cs * fabsf(irx) : 1e30f;
            float cDz = useZ ? cs * fabsf(irz) : 1e30f;
            float cnx = useX ? t + ((i + (stepX > 0)) - gx) * cs * irx : 1e30f;
            float cnz = useZ ? t + ((j + (stepZ > 0)) - gz) * cs * irz : 1e30f;
            int la = lastAxis;
            float d0 = 0;
            if (!cols) d0 = ya - Hbil(G, gx + off, gz + off) * hs;
            // 1 ブロックで通るマスの数には上限がある（丸めで進めなくなっても、必ず終わるように）
            for (int guard = 4 * B + 16; t < tb1 && guard > 0; guard--) {
                float te = fmaxf(t, fminf(fminf(cnx, cnz), tb1));
                float y0 = ro.y + rd.y * t, y1 = ro.y + rd.y * te;
                if (cols) {
                    float hc = G->height[(size_t)j * G->gw + i] * hs;
                    if (y0 <= hc) {
                        *tHit = t;
                        if (la == 0) *nHit = V3(-(float)stepX, 0, 0);
                        else if (la == 2) *nHit = V3(0, 0, -(float)stepZ);
                        else *nHit = V3(0, 1, 0);
                        return 1;
                    }
                    if (y1 <= hc && rd.y < 0) {
                        *tHit = t + (y0 - hc) / (y0 - y1) * (te - t);
                        *nHit = V3(0, 1, 0);
                        return 1;
                    }
                } else {
                    float d1 = y1 - Hbil(G, (ro.x + rd.x * te - G->X0) * ics, (ro.z + rd.z * te - G->Z0) * ics) * hs;
                    if (d0 <= 0 || d1 <= 0) {
                        float ta = t, tbb = te;
                        if (d0 <= 0) tbb = t;
                        else if (!anyHit) {
                            // 真下に近い向きでは 1 区間がとても長いので、区間の数ではなく長さで打ち切る
                            for (int k = 0; k < 24 && (k < 6 || tbb - ta > cs * 0.02f); k++) {
                                float tm = 0.5f * (ta + tbb);
                                v3 q = vadd(ro, vmul(rd, tm));
                                float dm = q.y - Hbil(G, (q.x - G->X0) * ics, (q.z - G->Z0) * ics) * hs;
                                if (dm <= 0) tbb = tm; else ta = tm;
                            }
                        }
                        *tHit = tbb;
                        if (!anyHit) {
                            v3 q = vadd(ro, vmul(rd, tbb));
                            float qx = (q.x - G->X0) * ics, qz = (q.z - G->Z0) * ics;
                            float e = p->normalEps > 0.1f ? p->normalEps : 0.75f;
                            float hx = (Hbil(G, qx + e, qz) - Hbil(G, qx - e, qz)) * hs / (2 * e * cs);
                            float hz = (Hbil(G, qx, qz + e) - Hbil(G, qx, qz - e)) * hs / (2 * e * cs);
                            *nHit = vnorm(V3(-hx, 1, -hz));
                        }
                        return 1;
                    }
                    d0 = d1;
                }
                if (cnx < cnz) { i += stepX; cnx += cDx; la = 0; }
                else { j += stepZ; cnz += cDz; la = 2; }
                t = te;
                if (cols && (i < imin || i > imax || j < jmin || j > jmax)) break;
            }
        }
        if (nextX < nextZ) { bx += stepX; tb0 = fmaxf(tb0, nextX); nextX += tDx; lastAxis = 0; }
        else { bz += stepZ; tb0 = fmaxf(tb0, nextZ); nextZ += tDz; lastAxis = 2; }
    }
    return 0;
}

/// レイが地形 w の真上（真下）を通る区間を a〜b に狭める。通らなければ 0
static int clip_grid(const hfgrid *w, v3 ro, v3 rd, float *a, float *b) {
    const float o[2] = {ro.x, ro.z}, d[2] = {rd.x, rd.z}, lo[2] = {w->cX0, w->cZ0}, hi[2] = {w->cX1, w->cZ1};
    for (int k = 0; k < 2; k++) {
        if (fabsf(d[k]) < 1e-12f) {
            if (o[k] < lo[k] || o[k] > hi[k]) return 0;
            continue;
        }
        float ta = (lo[k] - o[k]) / d[k], tb = (hi[k] - o[k]) / d[k];
        if (ta > tb) { float t = ta; ta = tb; tb = t; }
        if (ta > *a) *a = ta;
        if (tb < *b) *b = tb;
    }
    return *a < *b;
}

/// 重なった地形を、手前から順に調べる。k 番目より後ろの地形だけを使う
static int trace_list(const hfctx *H, int k, v3 ro, v3 rd, float t0, float t1, float *tHit, v3 *nHit, int anyHit) {
    const hfgrid *G = H->list[k];
    if (k == H->nl - 1) return trace_grid(H, G, ro, rd, t0, t1, tHit, nHit, anyHit);
    float a = t0, b = t1;
    if (!clip_grid(G, ro, rd, &a, &b)) return trace_list(H, k + 1, ro, rd, t0, t1, tHit, nHit, anyHit);
    if (a > t0 && trace_list(H, k + 1, ro, rd, t0, a, tHit, nHit, anyHit)) return 1;
    if (trace_grid(H, G, ro, rd, a, b, tHit, nHit, anyHit)) return 1;
    return b < t1 && trace_list(H, k + 1, ro, rd, b, t1, tHit, nHit, anyHit);
}

static int trace(const hfctx *H, v3 ro, v3 rd, float tmax, float *tHit, v3 *nHit, int anyHit) {
    return trace_list(H, 0, ro, rd, 0, tmax, tHit, nHit, anyHit);
}

static v3 skyColor(const fc_hf_params *p, v3 rd) {
    if (p->sky) {
        float in[3] = {rd.x, rd.y, rd.z}, out[3];
        p->sky(p->skyCtx, in, out);
        return V3(out[0], out[1], out[2]);
    }
    float t = clampf(rd.y * 0.5f + 0.5f, 0, 1);
    v3 c = vadd(vmul(vload(p->bgBottom), 1 - t), vmul(vload(p->bgTop), t));
    if (p->sunGlow > 0) {
        float s = fmaxf(0, vdot(rd, vload(p->light)));
        float g = p->sunGlow * (powf(s, 600.f) * 8.f + powf(s, 24.f) * 0.25f);
        c = vadd(c, vmul(vload(p->sunColor), g));
    }
    return c;
}

static v3 shade_ground(const hfctx *H, v3 ro, v3 rd, float t, v3 n, int doShadow) {
    const fc_hf_params *p = H->p;
    v3 pos = vadd(ro, vmul(rd, t));
    const hfgrid *G = gridAt(H, pos.x, pos.z);
    float gx = (pos.x - G->X0) / G->cs, gz = (pos.z - G->Z0) / G->cs;
    if (p->columns) {
        // 側面の場合はセルの内側を参照
        gx -= n.x * 0.01f;
        gz -= n.z * 0.01f;
    }
    v3 col = colorAt(G, gx, gz, p->columns);
    if (p->strataAmt > 0.001f) {
        // 地層。崖の面は「当たった高さ」で色を決めないと縦縞になる
        float hv = pos.y * p->strataScale;
        float sv = hv * p->strataN;
        float fl = floorf(sv);
        int li = (int)fl;
        float fi = sv - fl;
        float th = 0.25f + 0.70f * hash2i(li, 7, 1234u);      // 層ごとに厚みが大きく違う
        float e0 = clampf(th - 0.10f, 0.02f, 0.92f);
        float w = smoothf(e0, e0 + 0.16f, fi);
        int i0 = ((li % 4) + 4) % 4, i1 = (((li + 1) % 4) + 4) % 4;
        v3 a = V3(p->strataCol[3 * i0], p->strataCol[3 * i0 + 1], p->strataCol[3 * i0 + 2]);
        v3 b = V3(p->strataCol[3 * i1], p->strataCol[3 * i1 + 1], p->strataCol[3 * i1 + 2]);
        v3 sc = vadd(vmul(a, 1 - w), vmul(b, w));
        float steep = smoothf(0.22f, 0.62f, 1.f - n.y);        // 急な面ほど強く
        col = vadd(vmul(col, 1 - p->strataAmt * steep), vmul(sc, p->strataAmt * steep));
    }
    float ao = aoAt(G, gx, gz);
    v3 L = vload(p->light);
    float diff = fmaxf(0, vdot(n, L));
    float sh = 1.f;
    if (doShadow && p->shadows && diff > 0) {
        float th; v3 nn;
        v3 o2 = vadd(pos, vmul(n, G->cs * 0.6f + 1e-5f));
        if (trace(H, o2, L, 1e30f, &th, &nn, 1)) sh = clampf(p->shadowFill, 0.f, 1.f);
    }
    if (p->columns && n.y < 0.5f) col = vmul(col, 1.f - p->sideDarken);
    v3 hv = vnorm(vsub(L, rd));
    float spec = p->specular * powf(fmaxf(0, vdot(n, hv)), p->shininess > 1 ? p->shininess : 1) * sh;
    v3 skyAmb = skyColor(p, V3(n.x * 0.5f, fmaxf(0.2f, n.y), n.z * 0.5f));
    v3 amb = vmul(skyAmb, p->ambient * ao * (0.6f + 0.4f * n.y));
    if (p->fill > 0) {
        // 形が分かるように、日の反対側の斜め上を向いた面を少し明るくする
        const float back = fmaxf(0, n.y * L.y - n.x * L.x - n.z * L.z);
        // 日の当たっている面は十分明るいので、控えめにする（平らな所が白く飛ばないように）
        const float f = p->fill * ao * (0.6f + 0.2f * n.y + 0.5f * back) * (1.f - 0.8f * diff * sh);
        amb = vadd(amb, V3(f, f, f));
    }
    v3 sun = vmul(vload(p->sunColor), p->diffuse * diff * sh);
    v3 lit = V3(col.x * (amb.x + sun.x), col.y * (amb.y + sun.y), col.z * (amb.z + sun.z));
    lit = vadd(lit, vmul(vload(p->sunColor), spec));
    if (p->brightness > 0 && p->brightness != 1.f) {
        // 白はそのままに、暗い所ほど強く持ち上げる。いちばん強い色で決めるので、色合いは変わらない
        const float m = fminf(1.f, fmaxf(lit.x, fmaxf(lit.y, lit.z)));
        lit = vmul(lit, p->brightness / (1.f + m * (p->brightness - 1.f)));
    }
    return lit;
}

static v3 apply_fog(const fc_hf_params *p, v3 col, v3 ro, v3 rd, float t, float camScale) {
    float f = clampf(1.f - expf(-t * p->fogDensity / camScale), 0, 1);
    v3 fc = vload(p->fogColor);
    col = vadd(vmul(col, 1 - f), vmul(fc, f));
    if (p->heightFog > 0) {
        // 谷にたまる霧（雲海）：高さ yTop より下を通る長さに応じて白くなる
        float yTop = p->heightFog * p->heightScale;
        float dens = p->heightFogFalloff > 0 ? p->heightFogFalloff : 30.f / fmaxf(p->heightScale, 1e-4f);
        float len = 0;
        if (ro.y <= yTop) {
            float tex = rd.y > 1e-5f ? fminf(t, (yTop - ro.y) / rd.y) : t;
            len = tex;
        } else if (rd.y < -1e-5f) {
            float ten = (ro.y - yTop) / -rd.y;
            if (ten < t) len = t - ten;
        }
        if (len > 0) {
            float fh = clampf(1.f - expf(-len * dens), 0, 1);
            // 霧の表面のむら
            v3 hc = vadd(vmul(fc, 0.85f), vmul(vload(p->sunColor), 0.3f));
            col = vadd(vmul(col, 1 - fh), vmul(hc, fh));
        }
    }
    return col;
}

/// まわりの地形の端が見えないように、遠くは背景に溶かす
static v3 fade_far(const hfctx *H, v3 col, v3 ro, v3 rd, float t) {
    if (!H->no) return col;
    const float x = ro.x + rd.x * t, z = ro.z + rd.z * t;
    const float k = smoothf(0.3f, 0.95f, sqrtf(x * x + z * z) / H->EX1);
    return k > 0 ? vadd(vmul(col, 1 - k), vmul(skyColor(H->p, rd), k)) : col;
}

static v3 radiance(const hfctx *H, v3 ro, v3 rd, float camScale, float *depthOut) {
    const fc_hf_params *p = H->p;
    float t; v3 n;
    int hit = trace(H, ro, rd, 1e30f, &t, &n, 0);
    if (depthOut) *depthOut = hit ? t : -1.f;
    float tw = -1;
    if (p->waterOn && rd.y < 0) {
        float yw = p->waterLevel * H->hs;
        if (ro.y > yw) {
            tw = (yw - ro.y) / rd.y;
            v3 pw = vadd(ro, vmul(rd, tw));
            if (pw.x < H->EX0 || pw.x > H->EX1 || pw.z < H->EZ0 || pw.z > H->EZ1) tw = -1;
        }
    }
    if (tw > 0 && (!hit || tw < t)) {
        v3 pw = vadd(ro, vmul(rd, tw));
        const hfgrid *G = gridAt(H, pw.x, pw.z);
        float gx = (pw.x - G->X0) / G->cs, gz = (pw.z - G->Z0) / G->cs;
        float ground = Hbil(G, gx, gz) * H->hs;
        float depth = fmaxf(0, p->waterLevel * H->hs - ground);
        // さざ波・うねり（方向の違う正弦波の和の勾配）
        float wx = sinf(pw.x * 140.f + pw.z * 60.f) * 0.02f + sinf(pw.x * 47.f - pw.z * 110.f) * 0.02f;
        float wz = sinf(pw.z * 150.f - pw.x * 40.f) * 0.02f + sinf(pw.z * 53.f + pw.x * 90.f) * 0.02f;
        if (p->waveAmp > 0) {
            static const float D[8][2] = {{1, 0.2f}, {0.7f, 0.7f}, {0.9f, -0.45f}, {0.2f, 1}, {-0.6f, 0.8f}, {0.95f, 0.3f}, {0.4f, -0.9f}, {-0.3f, 0.95f}};
            float fq = p->waveFreq > 0 ? p->waveFreq : 20.f;
            float a = p->waveAmp;
            for (int k = 0; k < 8; k++) {
                float f = fq * (1.f + k * 0.63f);
                float ph = (pw.x * D[k][0] + pw.z * D[k][1]) * f + k * 2.1f;
                float g = a / (1.f + k * 0.8f) * cosf(ph) * f * 0.05f;
                wx += g * D[k][0];
                wz += g * D[k][1];
            }
        }
        v3 nw = vnorm(V3(-wx, 1, -wz));
        float cosT = fmaxf(0, -vdot(rd, nw));
        float fres = 0.02f + 0.98f * powf(1 - cosT, 5.f);
        v3 r = vsub(rd, vmul(nw, 2 * vdot(rd, nw)));
        v3 refl;
        float tr; v3 nr;
        if (trace(H, vadd(pw, V3(0, 1e-4f, 0)), r, 1e30f, &tr, &nr, 0)) refl = shade_ground(H, pw, r, tr, nr, 0);
        else refl = skyColor(p, r);
        float k = 1.f - expf(-depth / (H->hs * 0.08f + 1e-6f));
        v3 under = vadd(vmul(vload(p->waterShallow), 1 - k), vmul(vload(p->waterDeep), k));
        // 浅いところは底が透ける
        if (depth < H->hs * 0.05f) {
            v3 bottom = vmul(colorAt(G, gx, gz, 0), 0.6f);
            float s = depth / (H->hs * 0.05f);
            under = vadd(vmul(bottom, 1 - s), vmul(under, s));
        }
        v3 L = vload(p->light);
        float diffw = fmaxf(0, L.y) * 0.8f + 0.2f;
        under = vmul(under, diffw);
        v3 col = vadd(vmul(under, 1 - fres), vmul(refl, fres));
        float spec = powf(fmaxf(0, vdot(r, L)), 300.f) * 4.f;
        col = vadd(col, vmul(vload(p->sunColor), spec));
        if (depthOut) *depthOut = tw;
        return fade_far(H, apply_fog(p, col, ro, rd, tw, camScale), ro, rd, tw);
    }
    if (!hit) return skyColor(p, rd);
    v3 col = shade_ground(H, ro, rd, t, n, 1);
    return fade_far(H, apply_fog(p, col, ro, rd, t, camScale), ro, rd, t);
}

static void set_layer(hfgrid *g, const fc_hf_layer *l) {
    g->gw = l->gw; g->gh = l->gh; g->height = l->height; g->color = l->color; g->ao = l->ao; g->blockMax = l->blockMax;
    g->X0 = l->x0; g->Z0 = l->z0; g->cs = l->cell;
    g->X1 = g->X0 + g->gw * g->cs; g->Z1 = g->Z0 + g->gh * g->cs;
}

static void make_ctx(const fc_hf_params *p, hfctx *H) {
    H->p = p;
    H->cs = 2.f / p->gh;
    H->X0 = -(float)p->gw / p->gh;
    H->Z0 = -1.f;
    H->hs = p->heightScale;
    const int B = p->blockSize > 0 ? p->blockSize : 16;
    hfgrid *g = &H->g[0];
    g->gw = p->gw; g->gh = p->gh; g->height = p->height; g->color = p->color; g->ao = p->ao; g->blockMax = p->blockMax;
    g->X0 = H->X0; g->Z0 = H->Z0; g->cs = H->cs;
    g->X1 = -H->X0; g->Z1 = 1.f;
    H->nw = p->columns || p->nWin < 0 ? 0 : (p->nWin > FC_HF_WIN ? FC_HF_WIN : p->nWin);
    for (int k = 0; k < H->nw; k++) set_layer(&H->w[k], &p->win[k]);
    H->no = p->nOuter < 0 ? 0 : (p->nOuter > FC_HF_OUTER ? FC_HF_OUTER : p->nOuter);
    for (int k = 0; k < H->no; k++) set_layer(&H->o[k], &p->outer[k]);
    const hfgrid *e = H->no ? &H->o[H->no - 1] : &H->g[0];
    H->EX0 = e->X0; H->EZ0 = e->Z0; H->EX1 = e->X1; H->EZ1 = e->Z1;
    float m = 0;
    H->nl = 0;
    for (int k = 0; k < 1 + H->nw + H->no; k++) {
        g = k == 0 ? &H->g[0] : (k <= H->nw ? &H->w[k - 1] : &H->o[k - 1 - H->nw]);
        g->B = B;
        const float in = g->cs * (1 + (p->normalEps > 0.75f ? p->normalEps : 0.75f)), near = H->cs * 0.5f;
        g->cX0 = g->X0 > H->EX0 + near ? g->X0 + in : g->X0;
        g->cX1 = g->X1 < H->EX1 - near ? g->X1 - in : g->X1;
        g->cZ0 = g->Z0 > H->EZ0 + near ? g->Z0 + in : g->Z0;
        g->cZ1 = g->Z1 < H->EZ1 - near ? g->Z1 - in : g->Z1;
        g->nbx = (g->gw + B - 1) / B;
        g->nbz = (g->gh + B - 1) / B;
        for (int i = 0, nb = g->blockMax ? g->nbx * g->nbz : 0; i < nb; i++) if (g->blockMax[i] > m) m = g->blockMax[i];
        // 細かい順に並べる。いちばん外側は、どこでも受け止められるように最後に置く
        int at = H->nl++;
        if (g != e) while (at > 0 && H->list[at - 1]->cs > g->cs) { H->list[at] = H->list[at - 1]; at--; }
        H->list[at] = g;
    }
    for (int k = 0; k < H->nl - 1; k++)
        if (H->list[k] == e) { H->list[k] = H->list[k + 1]; H->list[k + 1] = e; }
    H->hmax = m * H->hs;
}

static unsigned char g_lut[4097];
static int g_lut_ready = 0;
static inline unsigned char tosrgb8(float v) {
    if (!g_lut_ready) {
        for (int i = 0; i <= 4096; i++) g_lut[i] = (unsigned char)(lin2srgb(i / 4096.f) * 255.f + 0.5f);
        g_lut_ready = 1;
    }
    int k = (int)(clampf(v, 0, 1) * 4096.f);
    return g_lut[k];
}

void fc_hf_render_rows(const fc_hf_params *p, int W, int Hh, int y0, int y1, uint32_t *out) {
    hfctx H;
    make_ctx(p, &H);
    v3 ro = vload(p->camPos), f = vload(p->camFwd), r = vload(p->camRight), u = vload(p->camUp);
    float aspect = (float)W / Hh;
    float th = p->tanHalf;
    int ss = p->supersample > 1 ? (p->supersample < 4 ? p->supersample : 4) : 1;
    float camScale = sqrtf(vdot(ro, ro)) > 0.5f ? 1.f : 1.f;
    for (int y = y0; y < y1; y++) {
        for (int x = 0; x < W; x++) {
            v3 acc = V3(0, 0, 0);
            for (int s = 0; s < ss * ss; s++) {
                float ox = ((s % ss) + 0.5f) / ss, oy = ((s / ss) + 0.5f) / ss;
                float uu = (x + ox) / W, vv = (y + oy) / Hh;
                v3 rd = vnorm(vadd(f, vadd(vmul(r, (2 * uu - 1) * aspect * th), vmul(u, (1 - 2 * vv) * th))));
                acc = vadd(acc, radiance(&H, ro, rd, camScale, NULL));
            }
            acc = vmul(acc, 1.f / (ss * ss));
            uint32_t R = tosrgb8(acc.x), G = tosrgb8(acc.y), Bc = tosrgb8(acc.z);
            out[(size_t)(y - y0) * W + x] = R | (G << 8) | (Bc << 16) | 0xFF000000u;
        }
    }
}

void fc_hf_lift_camera(fc_hf_params *p, const float *height) {
    const float A = (float)p->gw / p->gh, x = p->camPos[0], z = p->camPos[2];
    fc_hf_layer g = {height, 0, 0, 0, p->gw, p->gh, -A, -1.f, 2.f / p->gh};
    if (!(x >= -A && x < A && z >= -1.f && z < 1.f)) {
        // まわりの地形の上にいるとき
        int k = 0;
        for (; k < p->nOuter; k++) {
            g = p->outer[k];
            if (x >= g.x0 && z >= g.z0 && x < g.x0 + g.gw * g.cell && z < g.z0 + g.gh * g.cell) break;
        }
        if (k >= p->nOuter) return;
    }
    const float gx = (x - g.x0) / g.cell, gz = (z - g.z0) / g.cell;
    const int r = (int)ceilf(0.02f / g.cell), ci = (int)gx, cj = (int)gz;
    float m = 0;
    for (int j = cj - r; j <= cj + r; j++)
        for (int i = ci - r; i <= ci + r; i++) {
            if (i < 0 || j < 0 || i >= g.gw || j >= g.gh) continue;
            const float h = g.height[(size_t)j * g.gw + i];
            if (h > m) m = h;
        }
    const float y = m * p->heightScale + 0.012f;
    if (p->camPos[1] < y) p->camPos[1] = y;
}

float fc_hf_pick(const fc_hf_params *p, int W, int Hh, float uu, float vv) {
    hfctx H;
    make_ctx(p, &H);
    v3 ro = vload(p->camPos), f = vload(p->camFwd), r = vload(p->camRight), u = vload(p->camUp);
    float aspect = (float)W / Hh;
    v3 rd = vnorm(vadd(f, vadd(vmul(r, (2 * uu - 1) * aspect * p->tanHalf), vmul(u, (1 - 2 * vv) * p->tanHalf))));
    float t; v3 n;
    if (trace(&H, ro, rd, 1e30f, &t, &n, 0)) return t;
    return -1.f;
}

// ======================================================================
//  見えている所だけの細かい地形（窓）
//
//  地形全体の点の数は決まっているので、カメラを近づけるほど 1 つの点が大きく見えて粗くなる。
//  そこで、いま大きく見えている範囲だけを細かく計算し直して、全体の地形の上に重ねる。
// ======================================================================
static int cmp_float(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

int fc_hf_plan_window(const fc_hf_params *p, int W, int Hh, float detail, double maxCells, int maxSide,
                      const fc_hf_window *done, int ndone, fc_hf_window *out) {
    if (p->columns || W < 1 || Hh < 1) return 0;
    fc_hf_params q = *p;
    q.nWin = 0;
    hfctx H;
    make_ctx(&q, &H);
    v3 ro = vload(p->camPos), f = vload(p->camFwd), r = vload(p->camRight), u = vload(p->camUp);
    const float aspect = (float)W / Hh, pix = 2 * p->tanHalf / Hh;
    enum { NX = 80, NY = 50 };
    // 位置は単精度（±2 の範囲で約 1e-7 刻み）なので、これより細かい点は表せない。
    // 細かすぎると、光線が 1 マスも進めずに終わらなくなる
    const float MINCELL = 4e-6f;
    float *sx = (float *)malloc(sizeof(float) * NX * NY * 5);
    float *sz = sx + NX * NY, *want = sz + NX * NY, *sorted = want + NX * NY, *cur = sorted + NX * NY;
    int n = 0;
    for (int y = 0; y < NY; y++)
        for (int x = 0; x < NX; x++) {
            float uu = (x + 0.5f) / NX, vv = (y + 0.5f) / NY;
            v3 rd = vnorm(vadd(f, vadd(vmul(r, (2 * uu - 1) * aspect * p->tanHalf), vmul(u, (1 - 2 * vv) * p->tanHalf))));
            float t; v3 nn;
            if (!trace(&H, ro, rd, 1e30f, &t, &nn, 0)) continue;
            sx[n] = ro.x + rd.x * t;
            sz[n] = ro.z + rd.z * t;
            int skip = 0;
            for (int k = 0; k < ndone; k++) {
                const fc_hf_window *w = &done[k];
                if (sx[n] > w->x0 && sz[n] > w->z0 && sx[n] < w->x0 + w->gw * w->cell && sz[n] < w->z0 + w->gh * w->cell) skip = 1;
            }
            if (skip) continue;
            want[n] = fmaxf(MINCELL, t * vdot(rd, f) * pix / detail);      // ほしいセルの大きさ
            cur[n] = baseAt(&H, sx[n], sz[n])->cs;      // いまのセルの大きさ
            n++;
        }
    int found = 0;
    if (n >= (ndone > 0 ? NX * NY / 60 : 8)) {
        memcpy(sorted, want, sizeof(float) * n);
        qsort(sorted, (size_t)n, sizeof(float), cmp_float);
        // 手前から何割を覆うかを変えてみて、全体としていちばん細かくなるものを選ぶ
        static const float part[] = {1.f, 0.85f, 0.7f, 0.55f, 0.4f, 0.28f, 0.18f};
        float best = 0.12f;
        for (int k = 0; k < 7; k++) {
            const float lim = sorted[(int)((n - 1) * part[k])], low = sorted[(int)((n - 1) * part[k] * 0.1f)];
            float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
            for (int i = 0; i < n; i++) {
                if (want[i] > lim) continue;
                x0 = fminf(x0, sx[i]); x1 = fmaxf(x1, sx[i]);
                z0 = fminf(z0, sz[i]); z1 = fmaxf(z1, sz[i]);
            }
            const float core[4] = {x0, z0, x1, z1};
            // 画面の端・つなぎ目・影のための余白
            const float m = 0.05f * fmaxf(x1 - x0, z1 - z0) + 24 * low;
            x0 = fmaxf(H.EX0, x0 - m); x1 = fminf(H.EX1, x1 + m);
            z0 = fmaxf(H.EZ0, z0 - m); z1 = fminf(H.EZ1, z1 + m);
            const double area = (double)(x1 - x0) * (z1 - z0);
            double c = low;
            c = fmax(c, sqrt(area / maxCells));
            c = fmax(c, fmax(x1 - x0, z1 - z0) / maxSide);
            // まわりの地形が無ければ、全体の地形より粗いものを重ねても意味がない（あるときは、細かいほうが使われる）
            if (c > H.cs / 1.25 && !H.no) continue;
            float score = 0;
            for (int i = 0; i < n; i++) {
                if (sx[i] < x0 || sx[i] > x1 || sz[i] < z0 || sz[i] > z1) continue;
                score += fmaxf(0, log2f(cur[i] / fmaxf((float)c, want[i])));
            }
            score /= n;
            if (score <= best) continue;
            best = score;
            out->cell = (float)c;
            out->x0 = x0;
            out->z0 = z0;
            out->gw = (int)fmax(32, floor((x1 - x0) / c));
            out->gh = (int)fmax(32, floor((z1 - z0) / c));
            memcpy(out->core, core, sizeof core);
            found = 1;
        }
    }
    free(sx);
    return found;
}

void fc_hf_finish_window(const fc_hf_params *p, const fc_hf_window *w, float aoStrength, float *height, float *color, float *ao) {
    hfctx H;
    make_ctx(p, &H);
    const hfgrid *G = &H.g[0];
    // 縁では全体の地形と高さ・色をそろえて、つなぎ目が見えないようにする（地形の端に接する辺はそのまま）
    const int band = 20;
    const float eps = H.cs * 0.5f;
    const float X1 = w->x0 + w->gw * w->cell, Z1 = w->z0 + w->gh * w->cell;
    const int openL = w->x0 > H.EX0 + eps, openR = X1 < H.EX1 - eps, openT = w->z0 > H.EZ0 + eps, openB = Z1 < H.EZ1 - eps;
    for (int j = 0; j < w->gh; j++)
        for (int i = 0; i < w->gw; i++) {
            int e = band;
            if (openL && i < e) e = i;
            if (openR && w->gw - 1 - i < e) e = w->gw - 1 - i;
            if (openT && j < e) e = j;
            if (openB && w->gh - 1 - j < e) e = w->gh - 1 - j;
            if (e >= band) continue;
            const float a = (float)e / band;
            const float wx = w->x0 + (i + 0.5f) * w->cell, wz = w->z0 + (j + 0.5f) * w->cell;
            const hfgrid *G = gridAt(&H, wx, wz);
            const float gx = (wx - G->X0) / G->cs, gz = (wz - G->Z0) / G->cs;
            const size_t k = (size_t)j * w->gw + i;
            height[k] = height[k] * a + Hbil(G, gx, gz) * (1 - a);
            const v3 c = colorAt(G, gx, gz, 0);
            color[3 * k] = color[3 * k] * a + c.x * (1 - a);
            color[3 * k + 1] = color[3 * k + 1] * a + c.y * (1 - a);
            color[3 * k + 2] = color[3 * k + 2] * a + c.z * (1 - a);
        }
    // 谷の暗さ。まわりの高さは全体の地形から取る（窓の中だけで求めると、明るさが全体と合わない）
    // 広くぼかすので、先に縮めてからでも結果はほとんど変わらず、ずっと速い
    const int r1 = p->gh / 128 + 1, r2 = p->gh / 24 + 2;
    const int q4 = r1 >= 16 ? 4 : (r1 >= 8 ? 2 : 1);
    const int sw = (p->gw + q4 - 1) / q4, sh = (p->gh + q4 - 1) / q4;
    const size_t n = (size_t)sw * sh;
    float *sm = (float *)malloc(sizeof(float) * n), *b1 = (float *)malloc(sizeof(float) * n), *b2 = (float *)malloc(sizeof(float) * n);
    for (int j = 0; j < sh; j++)
        for (int i = 0; i < sw; i++) {
            float a = 0;
            for (int y = 0; y < q4; y++)
                for (int x = 0; x < q4; x++) a += Hc(G, i * q4 + x, j * q4 + y);
            sm[(size_t)j * sw + i] = a / (q4 * q4);
        }
    ao_blurs(sw, sh, sm, r1 / q4, r2 / q4, b1, b2);
    free(sm);
    hfgrid g1 = *G;
    g1.gw = sw;
    g1.gh = sh;
    hfgrid g2 = g1;
    g1.height = b1;
    g2.height = b2;
    for (int j = 0; j < w->gh; j++)
        for (int i = 0; i < w->gw; i++) {
            const float gx = (w->x0 + (i + 0.5f) * w->cell - H.X0) / H.cs, gz = (w->z0 + (j + 0.5f) * w->cell - H.Z0) / H.cs;
            const size_t k = (size_t)j * w->gw + i;
            if (H.no) {
                // まわりの地形の上では、そちらで求めた暗さを使う
                const float wx = w->x0 + (i + 0.5f) * w->cell, wz = w->z0 + (j + 0.5f) * w->cell;
                const hfgrid *B = baseAt(&H, wx, wz);
                if (B != &H.g[0]) { ao[k] = aoAt(B, (wx - B->X0) / B->cs, (wz - B->Z0) / B->cs); continue; }
            }
            const float d1 = (Hbil(&g1, gx / q4, gz / q4) - height[k]) * H.hs / (r1 * H.cs * 2.f);
            const float d2 = (Hbil(&g2, gx / q4, gz / q4) - height[k]) * H.hs / (r2 * H.cs * 2.f);
            ao[k] = 1.f - aoStrength * clampf(d1 * 0.6f + d2 * 0.6f, 0.f, 1.f);
        }
    free(b1);
    free(b2);
}

// ======================================================================
//  まわりの地形：全体の地形の外側を、遠くほど粗い 3 枚の地形で埋めて、画面いっぱいまで描く
// ======================================================================
static int imin4(int a, int b, int c, int d) {
    if (b < a) a = b;
    if (d < c) c = d;
    return a < c ? a : c;
}

void fc_hf_outer_layout(int gw, int gh, double maxCells, int k, fc_hf_layer *out) {
    static const double radius[FC_HF_OUTER] = {2, 5, 13};
    const double R = radius[k] * fmax(1, (double)gw / gh);
    const int n = (int)fmax(48, floor(sqrt(fmin(0.8 * gw * gh, maxCells))));
    memset(out, 0, sizeof *out);
    out->gw = out->gh = n;
    out->cell = (float)(2 * R / n);
    out->x0 = out->z0 = -(float)R;
}

void fc_hf_finish_outer(const fc_hf_params *p, int k, float aoStrength, float *height, float *color, float *ao) {
    hfctx H;
    fc_hf_params q = *p;
    q.nWin = 0;
    make_ctx(&q, &H);
    const hfgrid *g = &H.o[k];
    const int w = g->gw, h = g->gh;
    const float A = -H.X0;
    hfgrid old = *g;
    float *copy = NULL;
    if (k == 0) {                           // 全体の地形との差を求めるため、直す前の値を取っておく
        const size_t n = (size_t)w * h;
        copy = (float *)malloc(sizeof(float) * n * 4);
        memcpy(copy, height, sizeof(float) * n);
        memcpy(copy + n, color, sizeof(float) * n * 3);
        old.height = copy;
        old.color = copy + n;
    }
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            const float x = g->X0 + (i + 0.5f) * g->cs, z = g->Z0 + (j + 0.5f) * g->cs;
            const hfgrid *G;
            float a;                        // 1 でもとのまま、0 で相手の地形に合わせる
            const int e = imin4(i, j, w - 1 - i, h - 1 - j);
            if (k + 1 < H.no && e < 12) { G = &H.o[k + 1]; a = e / 12.f; }
            else if (k == 0) {
                const float dx = fmaxf(0, fabsf(x) - A), dz = fmaxf(0, fabsf(z) - 1.f);
                G = &H.g[0];
                a = sqrtf(dx * dx + dz * dz) / (8 * g->cs);
            } else continue;
            if (a >= 1) continue;
            const size_t c = (size_t)j * w + i;
            if (k == 0 && a > 0) {
                // 外側は、縁での差だけを少しずつ減らしながら足す（傾きを変えないので、つなぎ目が筋にならない）
                const float ex = clampf(x, -A, A), ez = clampf(z, -1.f, 1.f);
                const float mx = (ex - G->X0) / G->cs, mz = (ez - G->Z0) / G->cs, ox = (ex - g->X0) / g->cs, oz = (ez - g->Z0) / g->cs;
                a = smoothf(0, 1, a);
                height[c] = clampf(height[c] + (Hbil(G, mx, mz) - Hbil(&old, ox, oz)) * (1 - a), 0, 1);
                const v3 d = vsub(colorAt(G, mx, mz, 0), colorAt(&old, ox, oz, 0));
                color[3 * c] = fmaxf(0, color[3 * c] + d.x * (1 - a));
                color[3 * c + 1] = fmaxf(0, color[3 * c + 1] + d.y * (1 - a));
                color[3 * c + 2] = fmaxf(0, color[3 * c + 2] + d.z * (1 - a));
                continue;
            }
            const float gx = (x - G->X0) / G->cs, gz = (z - G->Z0) / G->cs;
            height[c] = height[c] * a + Hbil(G, gx, gz) * (1 - a);
            const v3 o = colorAt(G, gx, gz, 0);
            color[3 * c] = color[3 * c] * a + o.x * (1 - a);
            color[3 * c + 1] = color[3 * c + 1] * a + o.y * (1 - a);
            color[3 * c + 2] = color[3 * c + 2] * a + o.z * (1 - a);
        }
    free(copy);
    // 谷の暗さ。ぼかす幅は、全体の地形と同じ長さにそろえる
    const int r1 = (int)fmaxf(1, (p->gh / 128 + 1) * H.cs / g->cs + 0.5f), r2 = (int)fmaxf(1, (p->gh / 24 + 2) * H.cs / g->cs + 0.5f);
    const size_t n = (size_t)w * h;
    float *b1 = (float *)malloc(sizeof(float) * n), *b2 = (float *)malloc(sizeof(float) * n);
    ao_blurs(w, h, height, r1, r2, b1, b2);
    for (size_t i = 0; i < n; i++) {
        const float d1 = (b1[i] - height[i]) * H.hs / (r1 * g->cs * 2.f), d2 = (b2[i] - height[i]) * H.hs / (r2 * g->cs * 2.f);
        ao[i] = 1.f - aoStrength * clampf(d1 * 0.6f + d2 * 0.6f, 0.f, 1.f);
    }
    free(b1);
    free(b2);
}
