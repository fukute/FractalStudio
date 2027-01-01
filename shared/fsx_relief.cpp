#include "fsx_relief.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

#include "fsx_zoom.h"

extern "C" {
#include "fcore.h"
}

namespace fsx {

static const double kPi = 3.14159265358979323846;

void reliefGridSize(int w, int h, double detail, double maxCells, int &gw, int &gh) {
    double aspect = double(std::max(1, h)) / double(std::max(1, w));
    double g = double(std::max(64, w)) * detail;
    g = std::min(std::min(g, 8192.0), std::sqrt(maxCells / aspect));
    gw = std::max(64, int(g));
    gh = std::max(32, int(double(gw) * aspect));
}

float gradientTintRange(const GradientPalette &g) {
    std::vector<ColorStop> s = g.sorted();
    return s.empty() ? 1.f : float(std::max(0.05, s.back().position));
}

// ------------------------------------------------------------ 高さの加工
/// 3×3 の中央値に近づける（針のような 1 点だけの突起を消す）
static std::vector<float> medianBlend(const std::vector<float> &src, int w, int h, float a) {
    std::vector<float> out(src.size());
    parallelFor(h, [&](int y) {
        float buf[9];
        for (int x = 0; x < w; x++) {
            int n = 0;
            for (int dy = -1; dy <= 1; dy++) {
                int yy = std::min(h - 1, std::max(0, y + dy));
                for (int dx = -1; dx <= 1; dx++) {
                    int xx = std::min(w - 1, std::max(0, x + dx));
                    buf[n++] = src[size_t(yy) * w + xx];
                }
            }
            std::nth_element(buf, buf + 4, buf + 9);
            float v = src[size_t(y) * w + x];
            out[size_t(y) * w + x] = v + (buf[4] - v) * a;
        }
    });
    return out;
}

/// まわり 8 点の最小値 + d を超える点を下げる
static std::vector<float> limitPeaks(const std::vector<float> &src, int w, int h, float d) {
    std::vector<float> out = src;
    parallelFor(h, [&](int y) {
        for (int x = 0; x < w; x++) {
            float mn = FLT_MAX;
            for (int dy = -1; dy <= 1; dy++) {
                int yy = y + dy;
                if (yy < 0 || yy >= h) continue;
                for (int dx = -1; dx <= 1; dx++) {
                    int xx = x + dx;
                    if ((dx == 0 && dy == 0) || xx < 0 || xx >= w) continue;
                    mn = std::min(mn, src[size_t(yy) * w + xx]);
                }
            }
            size_t k = size_t(y) * w + x;
            if (src[k] > mn + d) out[k] = mn + d;
        }
    });
    return out;
}

static std::vector<float> boxBlur(const std::vector<float> &src, int w, int h, int r) {
    std::vector<float> a = src, b(src.size());
    const float n = float(2 * r + 1);
    for (int pass = 0; pass < 2; pass++) {
        parallelFor(h, [&](int y) {
            const float *s = &a[size_t(y) * w];
            float *d = &b[size_t(y) * w];
            float acc = 0;
            for (int k = -r; k <= r; k++) acc += s[std::min(w - 1, std::max(0, k))];
            for (int x = 0; x < w; x++) {
                d[x] = acc / n;
                acc += s[std::min(w - 1, x + r + 1)] - s[std::max(0, x - r)];
            }
        });
        parallelFor(w, [&](int x) {
            float acc = 0;
            for (int k = -r; k <= r; k++) acc += b[size_t(std::min(h - 1, std::max(0, k))) * w + x];
            for (int y = 0; y < h; y++) {
                a[size_t(y) * w + x] = acc / n;
                acc += b[size_t(std::min(h - 1, y + r + 1)) * w + x] - b[size_t(std::max(0, y - r)) * w + x];
            }
        });
    }
    return a;
}

// ---------------------------------------------------------------- 地形を作る
std::shared_ptr<ReliefData> buildRelief(const IterationMap &map, const ColorSettings &c,
                                        const std::vector<uint32_t> &lut, float tintRange,
                                        const ReliefSettings &r, const Region2D &region,
                                        int outWidth, CancelToken *token, const ReliefData *base) {
    if (!map.valid()) return nullptr;
    clearVectorState();
    const int gw = map.width, gh = map.height;
    const size_t N = size_t(gw) * gh;
    const float *vals = map.values.data();
    auto stopped = [&] { return token && token->cancelled(); };
    auto eachRow = [&](const std::function<void(int)> &body) {
        parallelFor(gh, [&](int y) { if (!stopped()) body(y); });
    };

    // 等高線は地形の高さに沿って（色付けの後に）引くので、色のほうには描かない。
    // 陰影も実際の光で付くので、色の陰影は重ねない
    ColorSettings cc = c;
    cc.contours = 0;
    cc.hillshade = 0;
    ReliefData::Stats st;
    if (base) st = base->stats;
    std::vector<uint32_t> packed = colorizePacked(map, cc, lut, 0.0, &st.color);
    if (stopped() || packed.size() != N) return nullptr;

    // 外側の値の分布（間引いた標本）
    std::vector<float> samples;
    samples.reserve(65536 + 16);
    for (size_t i = 0, st = std::max<size_t>(1, N / 65536); i < N; i += st)
        if (vals[i] >= 0) samples.push_back(vals[i]);
    std::sort(samples.begin(), samples.end());
    auto q = [&](double p) { return samples.empty() ? 1.f : samples[std::min(samples.size() - 1, size_t(double(samples.size() - 1) * p))]; };
    if (!base) {
        st.vmin = samples.empty() ? 0.f : samples.front();
        st.p90 = std::max(st.vmin + 1e-3f, q(0.90));
        st.p995 = std::max(st.vmin + 1e-3f, q(0.995));
    }
    const float vmin = st.vmin, p90 = st.p90, p995 = st.p995;
    const float gradK = map.gradK;               // 一部だけの細かい地形では、隣との差が小さく出るぶんを戻す
    const float interior = float(r.interior), steep = float(std::max(0.1, r.steepness));
    const bool invert = r.invert;

    std::vector<float> h(N, 0.f);
    if (r.mapping == HeightMapping::Potential) {
        // 1 - G^k（G はポテンシャル）。境界に近いほど高く、上は細かな凹凸の台地になる
        const float den = std::log(1 + (p90 - vmin));
        const float top = 1 - std::exp(-steep * std::log(1 + (p995 - vmin) * 4) / den);
        eachRow([&](int y) {
            for (size_t k = size_t(y) * gw, e = k + gw; k < e; k++) {
                float v = vals[k];
                if (v < 0) { h[k] = interior; continue; }
                float x = std::log(1 + std::max(0.f, v - vmin)) / den;
                float t = std::min(1.f, std::max(0.f, (1 - std::exp(-steep * x)) / std::max(1e-3f, top)));
                h[k] = invert ? 1 - t : t;
            }
        });
    } else if (r.mapping == HeightMapping::Distance) {
        // 境界までの距離の見積もり d ≈ 1 / (ln2·|∇ν|)。近いほど高い
        std::vector<float> dist(N, 0.f);
        eachRow([&](int y) {
            for (int x = 0; x < gw; x++) {
                size_t k = size_t(y) * gw + x;
                float v = vals[k];
                if (v < 0) continue;
                auto at = [&](int xx, int yy) {
                    float u = vals[size_t(std::min(gh - 1, std::max(0, yy))) * gw + std::min(gw - 1, std::max(0, xx))];
                    return u < 0 ? v + 8 : u;
                };
                float gx = (at(x + 1, y) - at(x - 1, y)) * 0.5f, gy = (at(x, y + 1) - at(x, y - 1)) * 0.5f;
                dist[k] = 1 / (0.693147f * std::max(1e-5f, std::sqrt(gx * gx + gy * gy) * gradK));
            }
        });
        if (stopped()) return nullptr;
        std::vector<float> ds;
        for (size_t i = 0, st = std::max<size_t>(1, N / 65536); i < N; i += st) ds.push_back(dist[i]);
        std::sort(ds.begin(), ds.end());
        const float dref = std::max(1.f, ds.empty() ? 1.f : ds[size_t(double(ds.size() - 1) * 0.9)]);
        if (!base) st.lref = std::log(1 + dref);
        const float lref = st.lref;
        eachRow([&](int y) {
            for (size_t k = size_t(y) * gw, e = k + gw; k < e; k++) {
                if (vals[k] < 0) { h[k] = interior; continue; }
                float t = 1 - std::min(1.f, std::log(1 + dist[k]) / lref);
                t = std::pow(t, 1 / steep * 2.2f);
                h[k] = invert ? 1 - t : t;
            }
        });
    } else {
        // 上位 0.5% を基準にし、それより上は対数でゆるやかに伸ばして最大で割る
        const float span = std::max(1e-3f, p995 - vmin);
        std::vector<float> rowMax(size_t(gh), 1.f);
        eachRow([&](int y) {
            float m = 1;
            for (size_t k = size_t(y) * gw, e = k + gw; k < e; k++) {
                if (vals[k] < 0) continue;
                float x = (vals[k] - vmin) / span;
                if (x > 1) x = 1 + 0.35f * std::log(x);
                m = std::max(m, x);
            }
            rowMax[size_t(y)] = m;
        });
        if (!base) st.xmax = *std::max_element(rowMax.begin(), rowMax.end());
        const float xmax = st.xmax;
        eachRow([&](int y) {
            for (size_t k = size_t(y) * gw, e = k + gw; k < e; k++) {
                float v = vals[k];
                if (v < 0) { h[k] = interior; continue; }
                float x = std::max(0.f, (v - vmin) / span);
                if (x > 1) x = 1 + 0.35f * std::log(x);
                x /= xmax;
                float t;
                switch (r.mapping) {
                case HeightMapping::Linear: t = x; break;
                case HeightMapping::Log: t = std::log(1 + x * 30) / std::log(31.f); break;
                case HeightMapping::Sqrt: t = std::sqrt(x); break;
                default: t = 1 - std::exp(-x * 2.5f * steep / 2.2f); break;
                }
                t = std::min(1.f, std::max(0.f, t));
                h[k] = invert ? 1 - t : t;
            }
        });
    }
    if (stopped()) return nullptr;

    // 色付けは尖りを抑える前の高さで（色の境目が変わらないように）
    const float tint = float(r.heightTint);
    const std::vector<float> hTint = tint > 0 ? h : std::vector<float>();

    if (r.despike > 0) {
        const int passes = 1 + int(r.despike * 2.5);
        const float a = float(std::min(1.0, r.despike * 1.2));
        for (int i = 0; i < passes && !stopped(); i++) h = medianBlend(h, gw, gh, a);
    }
    if (r.maxSlope > 0) {
        // 遠くの地形はマスが粗い。そのままだと、細い突起の幅がマスの大きさまで太り、
        // 上限（マスの幅 × 傾斜）も上がるので、奥へ行くほど高くそびえて見える。
        // 3 マスより細い突起は、全体の地形の細かさで作ってから粗くしたときと同じ高さにそろえる（係数は比べて決めた）
        if (gradK < 0.9f && !r.previous) {
            const float one = float(r.maxSlope) * (2.f / float(base ? base->gw : gw)) / std::max(0.01f, float(r.heightScale));
            const float rise = one * std::min(1.5f, std::max(1.f, 0.25f + 0.25f / gradK));
            std::vector<float> lo(N), open(N);
            eachRow([&](int y) { fc_hf_extreme_rows(gw, gh, h.data(), 0, lo.data(), y, y + 1); });
            eachRow([&](int y) { fc_hf_extreme_rows(gw, gh, lo.data(), 1, open.data(), y, y + 1); });
            for (size_t k = 0; k < N; k++) h[k] = std::min(h[k], open[k] + rise);
        }
        const float d = float(r.maxSlope) * (2.f / float(base ? base->gw : gw) / gradK) / std::max(0.01f, float(r.heightScale));
        for (int i = 0; i < 6 && !stopped(); i++) h = limitPeaks(h, gw, gh, d);
    }
    if (r.topRound > 0) {
        // 膝より上の高低差だけを縮める
        const float knee = 0.6f, k = float(r.topRound);
        for (float &v : h) {
            if (v <= knee) continue;
            float t = (v - knee) / (1 - knee);
            float soft = t / (1 + k * 3 * t) * (1 + k * 3) * 0.5f + t * 0.5f;
            v = knee + (1 - knee) * std::min(t, soft) * (1 - 0.7f * k);
        }
    }
    if (r.smoothing > 0) h = boxBlur(h, gw, gh, r.smoothing);
    if (r.terraces > 0) {
        const float k = float(r.terraces);
        for (float &v : h) v = std::floor(v * k) / k;
    }
    if (stopped()) return nullptr;

    // 色（線形 RGB）
    std::vector<float> col(N * 3, 0.f);
    const int wire = r.wireframe > 0 ? std::max(2, gw / r.wireframe) : 0;
    auto unpack = [](uint32_t p) { return RGB(float(p & 0xFF) / 255, float((p >> 8) & 0xFF) / 255, float((p >> 16) & 0xFF) / 255); };
    // 8 ビットの値 → 線形の値は 256 通りしかないので、先に表にしておく
    float lin[256];
    for (int i = 0; i < 256; i++) lin[i] = std::pow(float(i) / 255, 2.2f);
    eachRow([&](int y) {
        for (int x = 0; x < gw; x++) {
            size_t k = size_t(y) * gw + x;
            uint32_t p = packed[k];
            RGB l;
            if (tint > 0 && !lut.empty()) {
                int li = std::min(int(lut.size()) - 1, std::max(0, int(hTint[k] * tintRange * float(lut.size() - 1))));
                l = unpack(p).mix(unpack(lut[size_t(li)]), tint).linear();
            } else {
                l = RGB(lin[p & 0xFF], lin[(p >> 8) & 0xFF], lin[(p >> 16) & 0xFF]);
            }
            const float m = wire > 0 && (x % wire == 0 || y % wire == 0) ? 0.25f : 1.f;
            col[3 * k] = l.r * m;
            col[3 * k + 1] = l.g * m;
            col[3 * k + 2] = l.b * m;
        }
    });
    if (stopped()) return nullptr;

    // 柱状にする：区画ごとに平均
    if (r.columns && r.columnSize > 1) {
        const int bs = r.columnSize;
        const float gap = float(r.columnGap);
        parallelFor((gh + bs - 1) / bs, [&](int j) {
            const int by = j * bs, ye = std::min(gh, by + bs);
            for (int bx = 0; bx < gw; bx += bs) {
                const int xe = std::min(gw, bx + bs);
                float sh = 0, sr = 0, sg = 0, sb = 0, n = 0;
                for (int y = by; y < ye; y++)
                    for (int x = bx; x < xe; x++) {
                        size_t k = size_t(y) * gw + x;
                        sh += h[k]; sr += col[3 * k]; sg += col[3 * k + 1]; sb += col[3 * k + 2]; n += 1;
                    }
                for (int y = by; y < ye; y++)
                    for (int x = bx; x < xe; x++) {
                        size_t k = size_t(y) * gw + x;
                        const bool edge = (x == bx || y == by) && gap > 0;   // 柱の間の溝
                        h[k] = edge ? sh / n * (1 - gap) : sh / n;
                        col[3 * k] = sr / n; col[3 * k + 1] = sg / n; col[3 * k + 2] = sb / n;
                    }
            }
        });
    }

    // 等高線：地形の高さに沿って引く
    if (c.contours > 0 && c.contourStrength > 0.001) {
        const float n = float(c.contours);
        const float lw = std::max(1.f, map.lineScale > 1 ? map.lineScale : float(gw) / float(std::max(1, outWidth)) * 1.5f);
        const float cS = float(std::min(1.0, std::max(0.0, c.contourStrength)));
        eachRow([&](int y) {
            const size_t ym = size_t(std::max(0, y - 1)) * gw, yp = size_t(std::min(gh - 1, y + 1)) * gw, yc = size_t(y) * gw;
            for (int x = 0; x < gw; x++) {
                size_t k = yc + x;
                if (vals[k] < 0) continue;            // 集合の内部には引かない
                float gx = (h[yc + std::min(gw - 1, x + 1)] - h[yc + std::max(0, x - 1)]) * 0.5f;
                float gy = (h[yp + x] - h[ym + x]) * 0.5f;
                float grad = std::sqrt(gx * gx + gy * gy);
                // 線の間隔。線の太さの 1.5 倍より詰まったら引かない（全面が暗くなるため）
                float spacing = 1 / std::max(1e-6f, grad * n);
                float fade = std::min(1.f, std::max(0.f, (spacing - 1.5f * lw) / (2 * lw)));
                if (fade <= 0) continue;
                float f = h[k] * n - std::floor(h[k] * n);
                float d2 = std::min(f, 1 - f) * spacing;
                if (d2 >= lw) continue;
                float mul = 1 - cS * fade * (1 - d2 / lw);
                col[3 * k] *= mul; col[3 * k + 1] *= mul; col[3 * k + 2] *= mul;
            }
        });
    }
    if (stopped()) return nullptr;

    auto d = std::make_shared<ReliefData>();
    d->gw = gw;
    d->gh = gh;
    d->region = region;
    d->height = std::move(h);
    d->color = std::move(col);
    d->stats = std::move(st);
    d->ao.assign(N, 1.f);
    if (base) return d;                 // 残りは buildReliefWindow で、全体の地形に合わせて仕上げる
    d->blockMax.assign(size_t(fc_hf_block_count(gw, gh, d->blockSize)), 0.f);
    fc_hf_build_blocks(gw, gh, d->height.data(), d->blockSize, d->blockMax.data());
    fc_hf_compute_ao(gw, gh, d->height.data(), float(r.heightScale), float(r.ao), d->ao.data());
    return stopped() ? nullptr : d;
}

// ------------------------------------------------------------------ 描く
static void setOuter(fc_hf_params &p, const ReliefData &d) {
    p.nOuter = int(d.outer.size());
    for (int k = 0; k < p.nOuter; k++) {
        const ReliefData &o = *d.outer[size_t(k)];
        p.outer[k] = {o.height.data(), o.color.data(), o.ao.data(), o.blockMax.data(), o.gw, o.gh, o.x0, o.z0, o.cell};
    }
}

static fc_hf_params makeParams(const ReliefData &d, const ReliefSettings &r, const Camera3D &cam) {
    fc_hf_params p = {};
    p.gw = d.gw;
    p.gh = d.gh;
    p.blockSize = d.blockSize;
    p.height = d.height.data();
    p.color = d.color.data();
    p.ao = d.ao.data();
    p.blockMax = d.blockMax.data();
    p.heightScale = float(r.heightScale);
    p.columns = r.columns ? 1 : 0;
    auto put = [](float *o, double x, double y, double z) { o[0] = float(x); o[1] = float(y); o[2] = float(z); };
    Camera3D::Basis b = cam.basis();
    put(p.camPos, b.pos.x, b.pos.y, b.pos.z);
    setOuter(p, d);
    fc_hf_lift_camera(&p, p.height);
    put(p.camFwd, b.fwd.x, b.fwd.y, b.fwd.z);
    put(p.camRight, b.right.x, b.right.y, b.right.z);
    put(p.camUp, b.up.x, b.up.y, b.up.z);
    p.tanHalf = float(std::tan(cam.fov * kPi / 360));
    const double az = r.lightAzimuth * kPi / 180, el = r.lightElevation * kPi / 180;
    Vec3 L = Vec3(std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az)).unit();
    put(p.light, L.x, L.y, L.z);
    put(p.sunColor, 1.0, 0.96, 0.88);
    p.ambient = 0.55f;
    p.diffuse = 1.0f;
    p.specular = float(r.specular);
    p.shininess = float(r.shininess);
    p.normalEps = float(0.5 + r.shadeSoftness * 3.5);
    p.shadows = r.shadows ? 1 : 0;
    p.fill = float(r.fill);
    p.brightness = float(r.brightness);
    p.fogDensity = float(r.fog) / float(std::max(0.05, cam.distance));
    RGB top = r.bgTop.linear(), bot = r.bgBottom.linear();
    put(p.fogColor, bot.r, bot.g, bot.b);
    put(p.bgTop, top.r, top.g, top.b);
    put(p.bgBottom, bot.r, bot.g, bot.b);
    p.waterOn = r.water ? 1 : 0;
    p.waterLevel = float(r.waterLevel);
    put(p.waterDeep, 0.01, 0.05, 0.12);
    put(p.waterShallow, 0.05, 0.25, 0.35);
    p.sideDarken = 0.3f;
    p.supersample = r.supersample ? 2 : 1;
    return p;
}

static bool windowFits(const ReliefData *old, const fc_hf_window &win) {
    return old && old->cell < win.cell * 1.3f && old->cell > win.cell * 0.5f && old->x0 <= win.core[0] &&
           old->z0 <= win.core[1] && old->x0 + old->cell * old->gw >= win.core[2] &&
           old->z0 + old->cell * old->gh >= win.core[3];
}

/// win は手前から順（要らないものは gw が 0）
static int planWindow(const ReliefData &base, const ReliefSettings &r, const Camera3D &cam, int w, int h, double maxCells,
                      const ReliefData *old, fc_hf_params &p, fc_hf_window win[FC_HF_WIN]) {
    // 柱・格子線は 1 マスの大きさに意味があるので、細かくしない
    if (!r.refines() || w < 1 || h < 1) return 0;
    p = makeParams(base, r, cam);
    const double want = double(w) * h * r.detail * r.detail;
    const float detail = float(std::max(0.25, r.detail));
    int n = 0;
    bool fits = true;
    for (int k = 0; k < FC_HF_WIN; k++) win[k] = fc_hf_window{};
    for (; n < (r.extend ? FC_HF_WIN : 1); n++) {
        const double cells = n == 0 ? std::min(maxCells, 1.2 * want) : std::min(std::min(maxCells, 6e6), want) * 0.6;
        if (!fc_hf_plan_window(&p, w, h, detail, cells, 8192, win, n, &win[n])) break;
        fits = fits && windowFits(old, win[n]);
        if (old) old = old->far.get();
    }
    return n == 0 ? 0 : (fits ? 1 : 2);
}

int reliefWindowNeed(const ReliefData &base, const ReliefSettings &r, const Camera3D &cam, int w, int h, double maxCells,
                     const ReliefData *old) {
    fc_hf_params p;
    fc_hf_window win[FC_HF_WIN];
    return planWindow(base, r, cam, w, h, maxCells, old, p, win);
}

static fc_hf_layer layerOf(const ReliefData &d) {
    return {d.height.data(), d.color.data(), d.ao.data(), d.blockMax.data(), d.gw, d.gh, d.x0, d.z0, d.cell};
}

std::shared_ptr<const ReliefData> buildReliefWindow(const ReliefData &base, const CompiledFormula &f, const Settings2D &s2,
                                                    double baseScale, const ColorSettings &c,
                                                    const std::vector<uint32_t> &lut, float tintRange,
                                                    const ReliefSettings &r, const Camera3D &cam, int w, int h,
                                                    double maxCells, CancelToken *token,
                                                    std::shared_ptr<const ReliefData> old) {
    fc_hf_params p;
    fc_hf_window wins[FC_HF_WIN];
    const int need = planWindow(base, r, cam, w, h, maxCells, old.get(), p, wins);
    if (need < 2) return need == 1 ? old : nullptr;

    Settings2D s = s2;
    s.autoIter = false;                 // 反復の上限は全体と同じにする（内側と外側の境目を変えないため）
    s.maxIter = s2.effectiveIter(base.region.scale, baseScale);
    auto make = [&](const fc_hf_window &win) -> std::shared_ptr<ReliefData> {
        Region2D reg = base.region;
        double dx0 = 0, dy0 = 0, dx1 = 0, dy1 = 0;
        reliefToComplex(base, win.x0, win.z0, dx0, dy0);
        reliefToComplex(base, double(win.x0) + double(win.cell) * win.gw, double(win.z0) + double(win.cell) * win.gh, dx1, dy1);
        reg.scale = dx1 - dx0;
        const int dg = reg.digits();
        reg.cx = bigOffset(base.region.cx, (dx0 + dx1) / 2, dg);
        reg.cy = bigOffset(base.region.cy, (dy0 + dy1) / 2, dg);
        IterationMap map;
        if (!compute(f, s, reg, baseScale, win.gw, win.gh, token, &c, map)) return nullptr;
        map.gradK = 2.f / float(base.gh) / win.cell;
        map.lineScale = float(1.5 * std::max(1.0, r.detail));
        std::shared_ptr<ReliefData> d = buildRelief(map, c, lut, tintRange, r, reg, w, token, &base);
        if (!d) return nullptr;
        d->x0 = win.x0;
        d->z0 = win.z0;
        d->cell = win.cell;
        std::copy(win.core, win.core + 4, d->core);
        fc_hf_finish_window(&p, &win, float(r.ao), d->height.data(), d->color.data(), d->ao.data());
        d->blockMax.assign(size_t(fc_hf_block_count(d->gw, d->gh, d->blockSize)), 0.f);
        fc_hf_build_blocks(d->gw, d->gh, d->height.data(), d->blockSize, d->blockMax.data());
        return token && token->cancelled() ? nullptr : d;
    };
    // 奥から順に作る。縁は、1 つ奥の細かい地形になじませる
    std::shared_ptr<const ReliefData> near;
    for (int k = FC_HF_WIN - 1; k >= 0; k--) {
        if (wins[k].gw <= 0) continue;
        std::shared_ptr<ReliefData> d = make(wins[k]);
        if (!d) return nullptr;
        d->far = near;
        near = d;
        if (k > 0) p.win[p.nWin++] = layerOf(*near);
    }
    return near;
}

bool addReliefOuter(ReliefData &d, const CompiledFormula &f, const Settings2D &s2, double baseScale, const ColorSettings &c,
                    const std::vector<uint32_t> &lut, float tintRange, const ReliefSettings &r, int outWidth,
                    double maxCells, CancelToken *token, std::vector<IterationMap> *maps) {
    d.outer.clear();
    if (!r.extend) return true;
    const float cs = 2.f / float(d.gh);
    Settings2D s = s2;
    s.autoIter = false;                 // 反復の上限は全体と同じ（内側と外側の境目を変えないため）
    s.maxIter = s2.effectiveIter(d.region.scale, baseScale);
    std::vector<std::shared_ptr<ReliefData>> out;
    for (int k = 0; k < FC_HF_OUTER; k++) {
        fc_hf_layer l;
        // 見えている所はあとで細かくするので、ふだんは粗くてよい
        fc_hf_outer_layout(d.gw, d.gh, maxCells * (r.refines() ? 0.4 : 0.8), k, &l);
        Region2D reg = d.region;
        reg.scale = d.region.scale * (double(l.cell) * l.gw / 2) / (double(d.gw) / d.gh);
        IterationMap own;
        if (maps && maps->size() <= size_t(k)) maps->resize(size_t(k) + 1);
        IterationMap &map = maps ? (*maps)[size_t(k)] : own;
        if (!map.valid() || map.width != l.gw || map.height != l.gh) {
            IterationMap m;
            if (!compute(f, s, reg, baseScale, l.gw, l.gh, token, &c, m)) return false;
            map = std::move(m);
        }
        const float fine = cs / l.cell;     // 全体の地形の 1 マスが、こちらの何マスか
        map.gradK = fine;
        map.lineScale = std::max(1.01f, float(1.5 * std::max(1.0, r.detail)) * fine);
        // 柱・ぼかし・格子線は、実際の大きさを全体の地形とそろえる
        ReliefSettings q = r;
        q.columnSize = std::max(1, int(float(r.columnSize) * fine + 0.5f));
        q.smoothing = int(float(r.smoothing) * fine + 0.5f);
        if (r.wireframe > 0) {
            const int step = int(float(std::max(2, d.gw / r.wireframe)) * fine + 0.5f);
            q.wireframe = step >= 2 ? l.gw / step : 0;
        }
        std::shared_ptr<ReliefData> o = buildRelief(map, c, lut, tintRange, q, reg, outWidth, token, &d);
        if (!o) return false;
        o->x0 = l.x0;
        o->z0 = l.z0;
        o->cell = l.cell;
        out.push_back(o);
    }
    d.outer = std::move(out);
    fc_hf_params p = {};
    p.gw = d.gw;
    p.gh = d.gh;
    p.blockSize = d.blockSize;
    p.height = d.height.data();
    p.color = d.color.data();
    p.heightScale = float(r.heightScale);
    setOuter(p, d);
    for (int k = FC_HF_OUTER - 1; k >= 0; k--) {
        ReliefData &o = *d.outer[size_t(k)];
        fc_hf_finish_outer(&p, k, float(r.ao), o.height.data(), o.color.data(), o.ao.data());
        o.blockMax.assign(size_t(fc_hf_block_count(o.gw, o.gh, o.blockSize)), 0.f);
        fc_hf_build_blocks(o.gw, o.gh, o.height.data(), o.blockSize, o.blockMax.data());
    }
    return !(token && token->cancelled());
}

bool renderRelief(const ReliefData &d, const ReliefSettings &r, const Camera3D &cam, int w, int h,
                  CancelToken *token, bool draft, std::vector<uint32_t> &out, const ReliefData *window, int samples) {
    clearVectorState();
    fc_hf_params p = makeParams(d, r, cam);
    if (window && !r.columns) {
        for (const ReliefData *q = window; q && p.nWin < FC_HF_WIN; q = q->far.get()) p.win[p.nWin++] = layerOf(*q);
    }
    if (samples > 0) p.supersample = samples;
    if (draft) p.supersample = 1;
    out.assign(size_t(w) * h, 0xFF000000u);
    parallelFor(h, [&](int y) {
        if (token && token->cancelled()) return;
        fc_hf_render_rows(&p, w, h, y, y + 1, out.data() + size_t(y) * w);
        if (token) token->step(h);
    });
    return !(token && token->cancelled());
}

bool pickRelief(const ReliefData &d, const ReliefSettings &r, const Camera3D &cam, int w, int h,
                double u, double v, Vec3 &hit) {
    fc_hf_params p = makeParams(d, r, cam);
    float t = fc_hf_pick(&p, w, h, float(u), float(v));
    if (!(t > 0)) return false;
    hit = Vec3(p.camPos[0], p.camPos[1], p.camPos[2]) + cam.rayDirection(u, v, double(w) / double(h)) * double(t);
    return true;
}

void reliefToComplex(const ReliefData &d, double x, double z, double &dx, double &dy) {
    const double A = double(d.gw) / double(d.gh);
    const double u = (x / A + 1) / 2, v = (z + 1) / 2;
    const double spanY = d.region.scale * double(d.gh) / double(d.gw);
    dx = (u - 0.5) * d.region.scale;
    dy = (0.5 - v) * spanY;
}

}  // namespace fsx
