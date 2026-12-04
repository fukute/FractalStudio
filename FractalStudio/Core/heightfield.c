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

void fc_hf_compute_ao(int gw, int gh, const float *h, float heightScale, float strength, float *out) {
    size_t n = (size_t)gw * gh;
    float *b1 = (float *)malloc(sizeof(float) * n), *b2 = (float *)malloc(sizeof(float) * n);
    int r1 = gh / 128 + 1, r2 = gh / 24 + 2;
    blur1(h, b1, gw, gh, r1);
    blur1(b1, b1, gw, gh, r1);
    blur1(h, b2, gw, gh, r2);
    blur1(b2, b2, gw, gh, r2);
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
typedef struct {
    const fc_hf_params *p;
    float X0, Z0, cs, hs, hmax;
    int nbx, nbz;
} hfctx;

static inline float Hc(const fc_hf_params *p, int i, int j) {
    if (i < 0) i = 0; if (j < 0) j = 0;
    if (i >= p->gw) i = p->gw - 1;
    if (j >= p->gh) j = p->gh - 1;
    return p->height[(size_t)j * p->gw + i];
}
/// グリッド座標 (gx,gz)（セル単位）での双線形高さ（サンプルはセル中心）
static inline float Hbil(const fc_hf_params *p, float gx, float gz) {
    float x = gx - 0.5f, z = gz - 0.5f;
    int i = (int)floorf(x), j = (int)floorf(z);
    float u = x - i, v = z - j;
    float a = Hc(p, i, j), b = Hc(p, i + 1, j), c = Hc(p, i, j + 1), d = Hc(p, i + 1, j + 1);
    return (a * (1 - u) + b * u) * (1 - v) + (c * (1 - u) + d * u) * v;
}
static inline v3 colorAt(const fc_hf_params *p, float gx, float gz, int nearest) {
    if (nearest) {
        int i = (int)gx, j = (int)gz;
        if (i < 0) i = 0; if (j < 0) j = 0;
        if (i >= p->gw) i = p->gw - 1;
        if (j >= p->gh) j = p->gh - 1;
        const float *c = p->color + 3 * ((size_t)j * p->gw + i);
        return V3(c[0], c[1], c[2]);
    }
    float x = gx - 0.5f, z = gz - 0.5f;
    int i = (int)floorf(x), j = (int)floorf(z);
    float u = x - i, v = z - j;
    v3 r = V3(0, 0, 0);
    for (int k = 0; k < 4; k++) {
        int ii = i + (k & 1), jj = j + (k >> 1);
        if (ii < 0) ii = 0; if (jj < 0) jj = 0;
        if (ii >= p->gw) ii = p->gw - 1;
        if (jj >= p->gh) jj = p->gh - 1;
        float w = ((k & 1) ? u : 1 - u) * ((k >> 1) ? v : 1 - v);
        const float *c = p->color + 3 * ((size_t)jj * p->gw + ii);
        r = vadd(r, V3(c[0] * w, c[1] * w, c[2] * w));
    }
    return r;
}
static inline float aoAt(const fc_hf_params *p, float gx, float gz) {
    if (!p->ao) return 1.f;
    int i = (int)gx, j = (int)gz;
    if (i < 0) i = 0; if (j < 0) j = 0;
    if (i >= p->gw) i = p->gw - 1;
    if (j >= p->gh) j = p->gh - 1;
    return p->ao[(size_t)j * p->gw + i];
}

/// レイとハイトフィールドの交差。成功で 1
static int trace(const hfctx *H, v3 ro, v3 rd, float tmaxLimit, float *tHit, v3 *nHit, int anyHit) {
    const fc_hf_params *p = H->p;
    float X1 = -H->X0, Z1 = 1.f;
    float bmin[3] = {H->X0, 0.f, H->Z0}, bmax[3] = {X1, H->hmax * 1.001f + 1e-6f, Z1};
    float o[3] = {ro.x, ro.y, ro.z}, d[3] = {rd.x, rd.y, rd.z};
    float t0 = 0, t1 = tmaxLimit;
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
    const float cs = H->cs, hs = H->hs;
    const int B = p->blockSize > 0 ? p->blockSize : 16;
    const float bcs = cs * B;
    // ブロック DDA
    float sx = ro.x + rd.x * t0, sz = ro.z + rd.z * t0;
    int bx = (int)floorf((sx - H->X0) / bcs), bz = (int)floorf((sz - H->Z0) / bcs);
    if (bx < 0) bx = 0; if (bz < 0) bz = 0;
    if (bx >= H->nbx) bx = H->nbx - 1;
    if (bz >= H->nbz) bz = H->nbz - 1;
    int stepX = rd.x > 0 ? 1 : -1, stepZ = rd.z > 0 ? 1 : -1;
    float tDx = fabsf(rd.x) > 1e-12f ? bcs / fabsf(rd.x) : 1e30f;
    float tDz = fabsf(rd.z) > 1e-12f ? bcs / fabsf(rd.z) : 1e30f;
    float nextX = fabsf(rd.x) > 1e-12f ? ((H->X0 + (bx + (stepX > 0)) * bcs) - ro.x) / rd.x : 1e30f;
    float nextZ = fabsf(rd.z) > 1e-12f ? ((H->Z0 + (bz + (stepZ > 0)) * bcs) - ro.z) / rd.z : 1e30f;
    float tb0 = t0;
    int lastAxis = entryAxis == 1 ? -1 : (entryAxis == 0 ? 0 : (entryAxis == 2 ? 2 : -1));
    while (tb0 < t1 && bx >= 0 && bz >= 0 && bx < H->nbx && bz < H->nbz) {
        float tb1 = fminf(fminf(nextX, nextZ), t1);
        float ya = ro.y + rd.y * tb0, yb = ro.y + rd.y * tb1;
        float bm = p->blockMax[bz * H->nbx + bx] * hs;
        if (fminf(ya, yb) <= bm) {
            // セル DDA（ブロック内）
            float t = tb0;
            float gx = (ro.x + rd.x * (t + 1e-6f) - H->X0) / cs, gz = (ro.z + rd.z * (t + 1e-6f) - H->Z0) / cs;
            int i = (int)floorf(gx), j = (int)floorf(gz);
            int imin = bx * B, imax = bx * B + B - 1, jmin = bz * B, jmax = bz * B + B - 1;
            if (imax >= p->gw) imax = p->gw - 1;
            if (jmax >= p->gh) jmax = p->gh - 1;
            if (i < imin) i = imin; if (i > imax) i = imax;
            if (j < jmin) j = jmin; if (j > jmax) j = jmax;
            float cDx = fabsf(rd.x) > 1e-12f ? cs / fabsf(rd.x) : 1e30f;
            float cDz = fabsf(rd.z) > 1e-12f ? cs / fabsf(rd.z) : 1e30f;
            float cnx = fabsf(rd.x) > 1e-12f ? ((H->X0 + (i + (stepX > 0)) * cs) - ro.x) / rd.x : 1e30f;
            float cnz = fabsf(rd.z) > 1e-12f ? ((H->Z0 + (j + (stepZ > 0)) * cs) - ro.z) / rd.z : 1e30f;
            int la = lastAxis;
            while (t < tb1) {
                float te = fminf(fminf(cnx, cnz), tb1);
                float y0 = ro.y + rd.y * t, y1 = ro.y + rd.y * te;
                if (cols) {
                    float hc = p->height[(size_t)j * p->gw + i] * hs;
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
                    float g0x = (ro.x + rd.x * t - H->X0) / cs, g0z = (ro.z + rd.z * t - H->Z0) / cs;
                    float g1x = (ro.x + rd.x * te - H->X0) / cs, g1z = (ro.z + rd.z * te - H->Z0) / cs;
                    float d0 = y0 - Hbil(p, g0x, g0z) * hs;
                    float d1 = y1 - Hbil(p, g1x, g1z) * hs;
                    if (d0 <= 0 || d1 <= 0) {
                        float ta = t, tbb = te;
                        if (d0 <= 0) tbb = t;
                        else {
                            for (int k = 0; k < 6; k++) {
                                float tm = 0.5f * (ta + tbb);
                                v3 q = vadd(ro, vmul(rd, tm));
                                float dm = q.y - Hbil(p, (q.x - H->X0) / cs, (q.z - H->Z0) / cs) * hs;
                                if (dm <= 0) tbb = tm; else ta = tm;
                            }
                        }
                        *tHit = tbb;
                        if (!anyHit) {
                            v3 q = vadd(ro, vmul(rd, tbb));
                            float qx = (q.x - H->X0) / cs, qz = (q.z - H->Z0) / cs;
                            float e = p->normalEps > 0.1f ? p->normalEps : 0.75f;
                            float hx = (Hbil(p, qx + e, qz) - Hbil(p, qx - e, qz)) * hs / (2 * e * cs);
                            float hz = (Hbil(p, qx, qz + e) - Hbil(p, qx, qz - e)) * hs / (2 * e * cs);
                            *nHit = vnorm(V3(-hx, 1, -hz));
                        }
                        return 1;
                    }
                }
                if (cnx < cnz) { i += stepX; cnx += cDx; la = 0; }
                else { j += stepZ; cnz += cDz; la = 2; }
                t = te;
                if (i < imin || i > imax || j < jmin || j > jmax) break;
            }
        }
        if (nextX < nextZ) { bx += stepX; tb0 = nextX; nextX += tDx; lastAxis = 0; }
        else { bz += stepZ; tb0 = nextZ; nextZ += tDz; lastAxis = 2; }
    }
    return 0;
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
    float gx = (pos.x - H->X0) / H->cs, gz = (pos.z - H->Z0) / H->cs;
    if (p->columns) {
        // 側面の場合はセルの内側を参照
        gx -= n.x * 0.01f;
        gz -= n.z * 0.01f;
    }
    v3 col = colorAt(p, gx, gz, p->columns);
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
    float ao = aoAt(p, gx, gz);
    v3 L = vload(p->light);
    float diff = fmaxf(0, vdot(n, L));
    float sh = 1.f;
    if (doShadow && p->shadows && diff > 0) {
        float th; v3 nn;
        v3 o2 = vadd(pos, vmul(n, H->cs * 0.6f + 1e-5f));
        if (trace(H, o2, L, 1e30f, &th, &nn, 1)) sh = clampf(p->shadowFill, 0.f, 1.f);
    }
    if (p->columns && n.y < 0.5f) col = vmul(col, 1.f - p->sideDarken);
    v3 hv = vnorm(vsub(L, rd));
    float spec = p->specular * powf(fmaxf(0, vdot(n, hv)), p->shininess > 1 ? p->shininess : 1) * sh;
    v3 skyAmb = skyColor(p, V3(n.x * 0.5f, fmaxf(0.2f, n.y), n.z * 0.5f));
    v3 amb = vmul(skyAmb, p->ambient * ao * (0.6f + 0.4f * n.y));
    v3 sun = vmul(vload(p->sunColor), p->diffuse * diff * sh);
    v3 lit = V3(col.x * (amb.x + sun.x), col.y * (amb.y + sun.y), col.z * (amb.z + sun.z));
    lit = vadd(lit, vmul(vload(p->sunColor), spec));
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
            if (pw.x < H->X0 || pw.x > -H->X0 || pw.z < H->Z0 || pw.z > 1.f) tw = -1;
        }
    }
    if (tw > 0 && (!hit || tw < t)) {
        v3 pw = vadd(ro, vmul(rd, tw));
        float gx = (pw.x - H->X0) / H->cs, gz = (pw.z - H->Z0) / H->cs;
        float ground = Hbil(p, gx, gz) * H->hs;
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
            v3 bottom = vmul(colorAt(p, gx, gz, 0), 0.6f);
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
        return apply_fog(p, col, ro, rd, tw, camScale);
    }
    if (!hit) return skyColor(p, rd);
    v3 col = shade_ground(H, ro, rd, t, n, 1);
    return apply_fog(p, col, ro, rd, t, camScale);
}

static void make_ctx(const fc_hf_params *p, hfctx *H) {
    H->p = p;
    H->cs = 2.f / p->gh;
    H->X0 = -(float)p->gw / p->gh;
    H->Z0 = -1.f;
    H->hs = p->heightScale;
    int B = p->blockSize > 0 ? p->blockSize : 16;
    H->nbx = (p->gw + B - 1) / B;
    H->nbz = (p->gh + B - 1) / B;
    float m = 0;
    int nb = H->nbx * H->nbz;
    for (int i = 0; i < nb; i++) if (p->blockMax[i] > m) m = p->blockMax[i];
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
    int ss = p->supersample > 1 ? 2 : 1;
    float camScale = sqrtf(vdot(ro, ro)) > 0.5f ? 1.f : 1.f;
    for (int y = y0; y < y1; y++) {
        for (int x = 0; x < W; x++) {
            v3 acc = V3(0, 0, 0);
            for (int s = 0; s < ss * ss; s++) {
                float ox = ss == 1 ? 0.5f : 0.25f + 0.5f * (s & 1);
                float oy = ss == 1 ? 0.5f : 0.25f + 0.5f * (s >> 1);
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
