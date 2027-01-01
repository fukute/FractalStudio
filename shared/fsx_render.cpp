// 反復回数マップの計算と着色。
// macOS 版 Fractal/FormulaEngine.swift の移植。計算式はそのまま写してある。
#include "fsx_render.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <thread>

extern "C" {
#include "fcore.h"
}

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#if defined(_MSC_VER)
#include <intrin.h>
#endif
#define FSX_X86 1
#endif

namespace fsx {

#if defined(FSX_X86) && defined(_MSC_VER)
void clearVectorState() {
    static const bool avx = [] {
        int r[4];
        __cpuid(r, 1);
        return (r[2] & (1 << 28)) && (r[2] & (1 << 27));   // AVX があり、OS も対応している
    }();
    if (avx) _mm256_zeroupper();
}
#elif defined(FSX_X86)
__attribute__((target("avx"))) static void zeroUpper() { _mm256_zeroupper(); }
void clearVectorState() {
    static const bool avx = __builtin_cpu_supports("avx");
    if (avx) zeroUpper();
}
#else
void clearVectorState() {}
#endif

// ------------------------------------------------------------ 並列処理
int hardwareThreads() {
    unsigned n = std::thread::hardware_concurrency();
    if (n == 0) n = 4;
    if (n > 64) n = 64;
    return int(n);
}

void parallelFor(int n, const std::function<void(int)> &body) {
    if (n <= 0) return;
    int t = hardwareThreads();
    if (t > n) t = n;
    if (t <= 1) {
        for (int i = 0; i < n; i++) body(i);
        return;
    }
    std::atomic<int> next{0};
    std::vector<std::thread> th;
    th.reserve(size_t(t - 1));
    auto worker = [&]() {
        for (;;) {
            int i = next.fetch_add(1, std::memory_order_relaxed);
            if (i >= n) break;
            body(i);
        }
    };
    for (int i = 0; i < t - 1; i++) th.emplace_back(worker);
    worker();
    for (auto &x : th) x.join();
}

// --------------------------------------------------------- 小さな道具
static inline float clampf(float x, float a, float b) { return std::min(std::max(x, a), b); }
static inline float fractf(float x) { return x - std::floor(x); }

static inline uint32_t scalePacked(uint32_t p, float s) {
    auto ch = [&](int sh) {
        return uint32_t(clampf(float((p >> sh) & 0xFF) * s, 0.f, 255.f));
    };
    return ch(0) | (ch(8) << 8) | (ch(16) << 16) | 0xFF000000u;
}

static inline uint32_t mixPacked(uint32_t a, uint32_t b, float t) {
    if (t >= 1) return b;
    if (t <= 0) return a;
    auto ch = [&](int sh) {
        return uint32_t(float((a >> sh) & 0xFF) * (1 - t) + float((b >> sh) & 0xFF) * t);
    };
    return ch(0) | (ch(8) << 8) | (ch(16) << 16) | 0xFF000000u;
}

static inline uint32_t addPacked(uint32_t a, float add) {
    float d = add * 255;
    auto ch = [&](int sh) {
        return uint32_t(std::min(255.f, float((a >> sh) & 0xFF) + d));
    };
    return ch(0) | (ch(8) << 8) | (ch(16) << 16) | 0xFF000000u;
}

/// 境界付近で値が乱れる方式は、標準の色へなめらかに切り替える
static inline uint32_t fadeNoise(uint32_t a, uint32_t b, float gx, float gy) {
    float s = std::sqrt(gx * gx + gy * gy);
    float wa = clampf(1.6f - s * 1.2f, 0.f, 1.f);
    if (wa >= 1) return a;
    if (wa <= 0) return b;
    auto ch = [](uint32_t p, int sh) { return float((p >> sh) & 0xFF); };
    uint32_t r  = uint32_t(ch(a, 0) * wa + ch(b, 0) * (1 - wa));
    uint32_t gg = uint32_t(ch(a, 8) * wa + ch(b, 8) * (1 - wa));
    uint32_t bb = uint32_t(ch(a, 16) * wa + ch(b, 16) * (1 - wa));
    return r | (gg << 8) | (bb << 16) | 0xFF000000u;
}

/// マス目ごとの乱数（0..1）
static inline float cellHash(int32_t a, int32_t b) {
    uint32_t x = uint32_t(a) * 73856093u ^ uint32_t(b) * 19349663u;
    x = (x ^ (x >> 13)) * 1274126177u;
    x ^= x >> 16;
    return float(x & 0xFFFFu) / 65535.f;
}

// --------------------------------------------------------- 数式のコンパイル
CompiledFormula *CompiledFormula::compile(const std::string &formula, const std::string &z0, std::string &err) {
    char buf[256] = {0};
    fc_formula *p = fc_formula_compile(formula.c_str(), z0.c_str(), buf, int(sizeof buf));
    if (!p) { err = buf; return nullptr; }
    CompiledFormula *c = new CompiledFormula();
    c->ptr_ = p;
    c->perturbable_ = fc_formula_perturbable(p) != 0;
    c->key_ = formula + "\x01" + z0;
    err.clear();
    return c;
}

CompiledFormula::~CompiledFormula() {
    if (ptr_) fc_formula_free((fc_formula *)ptr_);
}

// --------------------------------------------------------------- 計算
bool compute(const CompiledFormula &f, const Settings2D &s, const Region2D &region, double baseScale,
             int w, int h, CancelToken *token, const ColorSettings *colors, IterationMap &out) {
    if (w <= 0 || h <= 0) return false;
    clearVectorState();

    fc_params p;
    std::memset(&p, 0, sizeof p);
    p.julia = s.julia ? 1 : 0;
    p.cRe = s.cRe;
    p.cIm = s.cIm;
    p.convergence = s.convergence ? 1 : 0;
    p.bailout = s.bailout;
    p.epsilon = s.epsilon;
    p.maxIter = s.effectiveIter(region.scale, baseScale);
    p.precision = int(s.precision);
    int stat = colors ? colorMethodOrbitStat(colors->method) : 0;
    p.orbitStat = stat;
    p.trapX = colors ? colors->trapX : 0;
    p.trapY = colors ? colors->trapY : 0;
    p.trapR = colors ? colors->trapRadius : 0.5;
    p.stripe = colors ? colors->stripeDensity : 5;
    p.periodicity = s.periodicity ? 1 : 0;

    const volatile int *cancel = token ? &token->flag : nullptr;
    fc_job *job = fc_job_create((const fc_formula *)f.raw(), &p, region.cx.c_str(), region.cy.c_str(),
                                region.scale, w, h, cancel);
    if (!job) return false;
    if (token && token->cancelled()) { fc_job_free(job); return false; }

    out.width = w;
    out.height = h;
    out.values.assign(size_t(w) * size_t(h), -1.f);
    out.aux.assign(size_t(w) * size_t(h), 0.f);
    out.feat.assign(stat != 0 ? size_t(w) * size_t(h) : 0, 0.f);
    out.convergence = s.convergence;
    out.ss = 1;
    out.gpu = false;
    out.lineScale = 1;
    out.gradK = 1;
    out.orbitKey = colors ? colors->orbitKey() : std::vector<double>{0.0};

    float *vp = out.values.data();
    float *ap = out.aux.data();
    float *fp = out.feat.empty() ? nullptr : out.feat.data();
    parallelFor(h, [&](int y) {
        if (token && token->cancelled()) return;
        fc_job_row2(job, y, vp + size_t(y) * w, ap + size_t(y) * w, fp ? fp + size_t(y) * w : nullptr);
        if (token) token->step(h);
    });

    out.method = fc_job_method(job);
    out.digits = fc_job_digits(job);
    fc_job_free(job);
    if (token && token->cancelled()) return false;
    return true;
}

bool computeAA(const CompiledFormula &f, const Settings2D &s, const Region2D &region, double baseScale,
               int w, int h, CancelToken *token, const ColorSettings *colors, IterationMap &out) {
    int n = std::max(1, std::min(4, s.supersample));
    while (n > 1 && (long long)w * n * (long long)h * n > 40000000LL) n--;
    if (!compute(f, s, region, baseScale, w * n, h * n, token, colors, out)) return false;
    out.ss = n;
    return true;
}

// ------------------------------------------------------------ 色の位置
float colorPosition(float v, float a, bool convergence, float density, float offset, ColorMapping mapping) {
    if (convergence) return a + offset + v * 0.01f * density;
    float m = 0;
    switch (mapping) {
        case ColorMapping::Linear: m = v / 32.f; break;
        case ColorMapping::Sqrt:   m = std::sqrt(v) / 4.f; break;
        case ColorMapping::Log:    m = std::log(1 + v) / 1.5f; break;
    }
    return m * density + offset;
}

// --------------------------------------------------------- 百分位数
static std::vector<float> percentiles(const std::vector<float> &src,
                                      const std::function<bool(size_t)> &mask,
                                      const std::vector<double> &qs) {
    std::vector<float> samples;
    size_t stride = std::max<size_t>(1, src.size() / 60000);
    samples.reserve(src.size() / stride + 1);
    for (size_t i = 0; i < src.size(); i += stride)
        if (mask(i) && std::isfinite(src[i])) samples.push_back(src[i]);
    if (samples.empty()) return std::vector<float>(qs.size(), 0.f);
    std::sort(samples.begin(), samples.end());
    std::vector<float> out;
    out.reserve(qs.size());
    for (double q : qs) {
        long long k = (long long)(q * double(samples.size() - 1));
        k = std::max(0LL, std::min<long long>(k, (long long)samples.size() - 1));
        out.push_back(samples[size_t(k)]);
    }
    return out;
}

// ------------------------------------------------------- ざらつきの抑制
static std::vector<uint32_t> reduceGrain(const std::vector<uint32_t> &px, const IterationMap &map,
                                         const ColorSettings &c, double phase) {
    const int w = map.width, h = map.height;
    if (w <= 4 || h <= 4) return px;
    const int ss = std::max(1, map.ss), r = ss + 1;
    const float density = float(c.density), offset = float(c.offset + phase);
    const ColorMapping mapping = c.mapping;
    const float grain = float(c.grain), ssF = float(ss);

    std::vector<uint32_t> tmp(size_t(w) * h), blur(size_t(w) * h), out = px;
    const uint32_t *pp = px.data();
    uint32_t *tp = tmp.data(), *bp = blur.data(), *op = out.data();
    const float *vp = map.values.data();

    // 横 → 縦の箱ぼかし
    auto pass = [&](const uint32_t *src, uint32_t *dst, bool horizontal) {
        const int outer = horizontal ? h : w, inner = horizontal ? w : h;
        parallelFor(outer, [&](int o) {
            long long sr = 0, sg = 0, sb = 0;
            int cnt = 0;
            auto idx = [&](int k) { return horizontal ? size_t(o) * w + k : size_t(k) * w + o; };
            for (int k = 0; k < std::min(inner, r + 1); k++) {
                uint32_t p = src[idx(k)];
                sr += p & 0xFF; sg += (p >> 8) & 0xFF; sb += (p >> 16) & 0xFF; cnt++;
            }
            for (int k = 0; k < inner; k++) {
                dst[idx(k)] = uint32_t(sr / cnt) | (uint32_t(sg / cnt) << 8) |
                              (uint32_t(sb / cnt) << 16) | 0xFF000000u;
                int add = k + r + 1, rem = k - r;
                if (add < inner) {
                    uint32_t p = src[idx(add)];
                    sr += p & 0xFF; sg += (p >> 8) & 0xFF; sb += (p >> 16) & 0xFF; cnt++;
                }
                if (rem >= 0) {
                    uint32_t p = src[idx(rem)];
                    sr -= p & 0xFF; sg -= (p >> 8) & 0xFF; sb -= (p >> 16) & 0xFF; cnt--;
                }
            }
        });
    };
    pass(pp, tp, true);
    pass(tp, bp, false);

    parallelFor(h, [&](int y) {
        for (int x = 0; x < w; x++) {
            const size_t i = size_t(y) * w + x;
            const float v = vp[i];
            if (v < 0) continue;
            const float p0 = colorPosition(v, 0, false, density, offset, mapping);
            auto pos = [&](int xx, int yy) {
                int cy = std::min(h - 1, std::max(0, yy));
                int cx = std::min(w - 1, std::max(0, xx));
                float u = vp[size_t(cy) * w + cx];
                return u < 0 ? p0 : colorPosition(u, 0, false, density, offset, mapping);
            };
            float gx = pos(x + 1, y) - pos(x - 1, y);
            float gy = pos(x, y + 1) - pos(x, y - 1);
            float g = std::sqrt(gx * gx + gy * gy) * 0.5f * ssF;   // 色の周期／出力画素
            float wgt = grain * clampf((g - 0.08f) / 0.25f, 0.f, 1.f);
            if (wgt <= 0) continue;
            uint32_t a = pp[i], b = bp[i];
            auto mixc = [&](int sh) {
                return uint32_t(float((a >> sh) & 0xFF) * (1 - wgt) + float((b >> sh) & 0xFF) * wgt);
            };
            op[i] = mixc(0) | (mixc(8) << 8) | (mixc(16) << 16) | 0xFF000000u;
        }
    });
    return out;
}

// ------------------------------------------------------------- 着色本体
std::vector<uint32_t> colorizePacked(const IterationMap &map, const ColorSettings &c,
                                            const std::vector<uint32_t> &lutIn, double phase, ColorNorm *norm) {
    const int n = int(lutIn.size());
    if (n <= 0) return {};
    const uint32_t *lp = lutIn.data();
    const uint32_t interior = c.interior.packed();
    const int w = map.width, h = map.height;
    std::vector<uint32_t> px(size_t(w) * size_t(h), 0u);

    const float density = float(c.density), offset = float(c.offset + phase);
    const ColorMapping mapping = c.mapping;
    const bool conv = map.convergence;
    const float nf = float(n);

    // 軌道統計が今の設定と合っていなければ標準の着色にする
    const bool statOK = map.feat.size() == size_t(w) * size_t(h) && map.orbitKey == c.orbitKey();
    const ColorMethod method = (colorMethodOrbitStat(c.method) != 0 && !statOK) ? ColorMethod::Smooth : c.method;
    const std::vector<float> &values = map.values;

    // 軌道統計の値を 0..1 に正規化（対数を取るものは先に変換）
    std::vector<float> featWork = map.feat;
    if (method == ColorMethod::ExpSmooth || method == ColorMethod::OrbitLength)
        for (auto &x : featWork) x = std::log(1 + std::max(0.f, x));
    const std::vector<float> &feat = featWork;

    float fLo = 0, fHi = 1;
    const bool given = norm && norm->valid;
    if (given) {
        fLo = norm->lo;
        fHi = norm->hi;
    } else if (colorMethodOrbitStat(method) != 0 && method != ColorMethod::Binary &&
        method != ColorMethod::FieldLines && !colorMethodIsPattern(method)) {
        const bool incl = c.interiorByMethod && colorMethodCanColorInterior(method);
        std::vector<float> q = percentiles(feat, [&](size_t i) { return incl || values[i] >= 0; }, {0.01, 0.99});
        fLo = q[0];
        fHi = std::max(q[0] + 1e-6f, q[1]);
    }
    const float lo = fLo, span = fHi - fLo;

    // ヒストグラム
    std::vector<float> histogram;
    if (given) {
        histogram = norm->histogram;
    } else if (method == ColorMethod::Histogram) {
        size_t stride = std::max<size_t>(1, values.size() / 100000);
        for (size_t i = 0; i < values.size(); i += stride)
            if (values[i] >= 0) histogram.push_back(values[i]);
        std::sort(histogram.begin(), histogram.end());
    }
    if (norm && !given) *norm = {true, fLo, fHi, histogram};

    const float gradK = map.gradK;
    const float ln2 = 0.693147f;
    const float la = float(c.slopeAngle * M_PI / 180.0);
    const float lx = -std::cos(la) * 0.7f, ly = -std::sin(la) * 0.7f, lz = 0.71f;
    const float slopeK = float(c.slopeStrength) * 12;
    const bool colorIn = c.interiorByMethod && colorMethodCanColorInterior(method);
    const float hill = float(c.hillshade), contours = float(c.contours);
    const float specK = float(std::max(0.0, c.specular));
    const float shinK = float(std::min(200.0, std::max(1.0, c.shininess)));
    const float cStrength = float(std::min(1.0, std::max(0.0, c.contourStrength)));
    const float lineW = std::max(1.f, map.lineScale);
    const float ssF = float(std::max(1, map.ss));

    float hlx = -std::cos(la) * 0.8f, hly = -std::sin(la) * 0.8f, hlz = 0.58f;
    {
        float inv = 1.f / std::sqrt(hlx * hlx + hly * hly + hlz * hlz);
        hlx *= inv; hly *= inv; hlz *= inv;
    }
    float hhx = hlx * 0.5f, hhy = hly * 0.5f, hhz = hlz + 1;
    {
        float inv = 1.f / std::sqrt(hhx * hhx + hhy * hhy + hhz * hhz);
        hhx *= inv; hhy *= inv; hhz *= inv;
    }

    const bool doRelief = (hill > 0.001f || contours > 0) && method != ColorMethod::Slope &&
                          method != ColorMethod::Distance && !conv && !colorMethodIsPattern(method);
    const float patK = float(std::max(1, c.patternCells) * (method == ColorMethod::StainedGlass ? 2 : 1));
    const int   patR = std::max(1, int(std::lround(c.patternLine * double(std::max(1, map.ss)) * double(map.gradK))));
    const float petalsF = float(std::max(2, c.petals));
    const float patSize = float(std::max(0.2, c.patternSize));

    const float *vp = values.data();
    const float *ap = map.aux.data();
    const float *fp = feat.empty() ? nullptr : feat.data();
    const float *hp = histogram.empty() ? nullptr : histogram.data();
    const int hn = int(histogram.size());
    uint32_t *out = px.data();

    auto look = [&](float t) {
        int idx = int(fractf(t) * nf);
        if (idx >= n) idx = n - 1;
        if (idx < 0) idx = 0;
        return lp[idx];
    };

    parallelFor(h, [&](int y) {
        const size_t row = size_t(y) * w;
        for (int x = 0; x < w; x++) {
            const size_t i = row + x;
            const float v = vp[i];
            if (v < 0 && !colorIn) { out[i] = interior; continue; }

            auto grad = [&](int gxp, int gyp, float &ogx, float &ogy) {
                const float c0 = vp[size_t(gyp) * w + gxp];
                auto at = [&](int xx, int yy) {
                    int cy = std::min(h - 1, std::max(0, yy));
                    int cx = std::min(w - 1, std::max(0, xx));
                    float u = vp[size_t(cy) * w + cx];
                    return u < 0 ? c0 : u;
                };
                ogx = (at(gxp + 1, gyp) - at(gxp - 1, gyp)) * 0.5f * gradK;
                ogy = (at(gxp, gyp + 1) - at(gxp, gyp - 1)) * 0.5f * gradK;
            };
            auto normFeat = [&](size_t j) {
                if (!fp) return 0.f;
                return clampf((fp[j] - lo) / span, 0.f, 0.999f);
            };

            const float base = colorPosition(std::max(0.f, v), ap[i], conv, density, offset, mapping);
            float gx = 0, gy = 0;

            switch (method) {
                case ColorMethod::Smooth:
                    out[i] = conv ? scalePacked(look(base), 1.f / (1 + v * 0.05f * density)) : look(base);
                    break;
                case ColorMethod::Banded:
                    out[i] = look(std::floor(v) / 24.f * density + offset);
                    break;
                case ColorMethod::Histogram: {
                    if (!hp || hn <= 0) { out[i] = look(base); break; }
                    int a = 0, b = hn;
                    while (a < b) { int m = (a + b) >> 1; if (hp[m] < v) a = m + 1; else b = m; }
                    out[i] = look(float(a) / float(hn) * 0.999f * density + offset);
                    break;
                }
                case ColorMethod::Distance: {
                    grad(x, y, gx, gy);
                    float d = 1.f / (ln2 * std::max(1e-6f, std::sqrt(gx * gx + gy * gy)));
                    float t = std::log2(1 + d) * 0.12f * density + offset;
                    out[i] = scalePacked(look(t), std::tanh(d / 1.5f));
                    break;
                }
                case ColorMethod::Slope: {
                    grad(x, y, gx, gy);
                    float k = slopeK / (1 + std::max(0.f, v));
                    float nx = -gx * k, ny = -gy * k;
                    float inv = 1.f / std::sqrt(nx * nx + ny * ny + 1);
                    float lam = std::max(0.f, (nx * lx + ny * ly + lz) * inv);
                    out[i] = scalePacked(look(base), 0.3f + 0.95f * lam);
                    break;
                }
                case ColorMethod::Binary: {
                    float fv = fp ? fp[i] : 0.f;
                    float t = base + (fv > 0.5f ? 0.5f : 0.f);
                    grad(x, y, gx, gy);
                    out[i] = fadeNoise(look(t), look(base), gx, gy);
                    break;
                }
                case ColorMethod::FieldLines: {
                    float t = (fp ? fp[i] : 0.f) * density + offset;
                    grad(x, y, gx, gy);
                    out[i] = fadeNoise(look(t), look(base), gx, gy);
                    break;
                }
                case ColorMethod::OrbitLength: {
                    float t = normFeat(i) * density + offset;
                    if (v < 0) { out[i] = look(t); break; }
                    grad(x, y, gx, gy);
                    out[i] = fadeNoise(look(t), look(base), gx, gy);
                    break;
                }
                case ColorMethod::Stalks: {
                    // 線に近いほど明るい側の色へ
                    float fv = normFeat(i);
                    out[i] = look(-std::log(fv * fv + 1e-4f) * 0.12f * density + offset);
                    break;
                }
                case ColorMethod::StainedGlass:
                case ColorMethod::Flowers:
                case ColorMethod::Spheres: {
                    if (!fp || v < 0) { out[i] = interior; break; }
                    // マス目：反復回数の帯 n × 偏角の区画 s
                    const float ang = fp[i] * patK;
                    const int32_t ni = int32_t(std::floor(v)), sct = int32_t(std::floor(ang));
                    grad(x, y, gx, gy);
                    const float g = std::sqrt(gx * gx + gy * gy) * ssF * patK;  // 出力1画素あたりのマス目の数
                    const uint32_t bg = look(base);
                    const float t = cellHash(ni, sct);
                    if (method == ColorMethod::StainedGlass) {
                        float wgt = clampf((0.22f - g) / 0.14f, 0.f, 1.f);
                        if (wgt <= 0) { out[i] = scalePacked(bg, 0.55f); break; }
                        auto cid = [&](int dx, int dy) -> int64_t {
                            int cy = std::min(h - 1, std::max(0, y + dy));
                            int cx = std::min(w - 1, std::max(0, x + dx));
                            size_t j = size_t(cy) * w + cx;
                            float u = vp[j];
                            if (u < 0) return -1;
                            return int64_t(std::floor(u)) * 4096 + int64_t(std::floor(fp[j] * patK));
                        };
                        const int rr = patR;
                        bool edge = cid(rr, 0) != cid(-rr, 0) || cid(0, rr) != cid(0, -rr) ||
                                    cid(rr, rr) != cid(-rr, -rr) || cid(rr, -rr) != cid(-rr, rr);
                        uint32_t cell = 0xFF050505u;
                        if (!edge) {
                            float fr = v - std::floor(v);
                            cell = scalePacked(look(t + offset),
                                               (0.7f + 0.4f * cellHash(int32_t(sct + 7), int32_t(ni * 3))) *
                                               (0.8f + 0.35f * std::sin(fr * float(M_PI))));
                        }
                        out[i] = mixPacked(scalePacked(bg, 0.55f), cell, wgt);
                    } else {
                        float wgt = clampf((0.12f - g) / 0.08f, 0.f, 1.f);
                        uint32_t dim = scalePacked(bg, 0.6f);
                        if (wgt <= 0) { out[i] = dim; break; }
                        float pxx = (ang - std::floor(ang) - 0.5f) * 2 / patSize;
                        float pyy = (v - std::floor(v) - 0.5f) * 2 / patSize;
                        float rr = std::sqrt(pxx * pxx + pyy * pyy);
                        if (method == ColorMethod::Flowers) {
                            float th = std::atan2(pyy, pxx) + t * 6.2832f;
                            float cs = std::fabs(std::cos(th * petalsF * 0.5f));
                            float e = rr / (0.3f + 0.7f * std::pow(cs, 0.7f));
                            if (e >= 1) { out[i] = dim; break; }
                            uint32_t fc;
                            if (rr < 0.2f) fc = scalePacked(look(t + 0.5f + offset), 1.25f);  // 花芯
                            else fc = scalePacked(look(t + offset), 0.45f + 0.75f * (1 - e) + 0.15f * cs);
                            if (e > 0.86f || (rr >= 0.2f && rr < 0.24f)) fc = scalePacked(fc, 0.25f);  // 縁取り
                            out[i] = mixPacked(bg, fc, wgt);
                        } else {
                            if (rr >= 1) { out[i] = dim; break; }
                            float nz = std::sqrt(1 - rr * rr);
                            float lit = 0.2f + 0.75f * std::max(0.f, -0.5f * pxx - 0.55f * pyy + 0.67f * nz);
                            float sp = std::pow(std::max(0.f, -0.3f * pxx - 0.35f * pyy + 0.89f * nz), 40.f) * 0.8f;
                            uint32_t fc = addPacked(
                                scalePacked(look(t + offset), lit * (0.6f + 0.4f * std::min(1.f, nz / 0.3f))), sp);
                            out[i] = mixPacked(bg, fc, wgt);
                        }
                    }
                    break;
                }
                default:
                    out[i] = look(normFeat(i) * density + offset);
                    break;
            }

            if (doRelief && v >= 0) {
                // 隣の画素との色位置の差（内部に接する所は傾き 0）
                auto pos = [&](int xx, int yy) {
                    int cy = std::min(h - 1, std::max(0, yy));
                    int cx = std::min(w - 1, std::max(0, xx));
                    float u = vp[size_t(cy) * w + cx];
                    return u < 0 ? base : colorPosition(u, 0, false, density, offset, mapping);
                };
                float rgx = (pos(x + 1, y) - pos(x - 1, y)) * 0.5f * ssF;
                float rgy = (pos(x, y + 1) - pos(x, y - 1)) * 0.5f * ssF;
                float g = std::sqrt(rgx * rgx + rgy * rgy);
                float mul = 1, add = 0;
                if (hill > 0.001f) {
                    float kx = -rgx * 6, ky = -rgy * 6;
                    float inv = 1.f / std::sqrt(kx * kx + ky * ky + 1);
                    float lam = (kx * hlx + ky * hly + hlz) * inv;
                    mul = clampf(1 + hill * (lam / hlz - 1), 0.15f, 1.8f);
                    float sp = std::max(0.f, (kx * hhx + ky * hhy + hhz) * inv);
                    add = std::pow(sp, shinK) * hill * specK * 255.f;
                }
                if (contours > 0) {
                    // 等高線。線の間隔（格子セル）を見て、
                    // 線幅の1.5倍より詰まったら線を出さない（全面が暗くなるのを防ぐ）
                    float spacing = 1.f / std::max(1e-6f, g * contours);
                    float fade = clampf((spacing - 1.5f * lineW) / (2 * lineW), 0.f, 1.f);
                    if (fade > 0) {
                        float fr = fractf(base * contours);
                        float d = std::min(fr, 1 - fr) * spacing;   // 線までの距離（格子セル）
                        if (d < lineW) mul *= 1 - cStrength * fade * (1 - d / lineW);
                    }
                }
                const uint32_t p0 = out[i];
                float r  = std::min(255.f, float(p0 & 0xFF) * mul + add);
                float gg = std::min(255.f, float((p0 >> 8) & 0xFF) * mul + add);
                float b  = std::min(255.f, float((p0 >> 16) & 0xFF) * mul + add);
                out[i] = uint32_t(r) | (uint32_t(gg) << 8) | (uint32_t(b) << 16) | 0xFF000000u;
            }
        }
    });
    return px;
}

// ------------------------------------------------------------- 仕上げ
void finish(std::vector<uint32_t> &px, int width, int height, const ColorSettings &c) {
    const float ex = float(c.exposure), ct = float(c.contrast), sa = float(c.saturation);
    const float gm = float(std::min(4.0, std::max(0.2, c.gamma)));
    const bool needsTone = std::fabs(ex) > 0.001f || std::fabs(ct) > 0.001f ||
                           std::fabs(sa) > 0.001f || std::fabs(gm - 1) > 0.001f;
    if (!needsTone && !c.dither) return;
    const float gain = std::pow(2.f, ex);
    // 8×8 の規則的な散らし（バンディングが縞に見えないように）
    static const float bayer[64] = {
        0, 32, 8, 40, 2, 34, 10, 42, 48, 16, 56, 24, 50, 18, 58, 26,
        12, 44, 4, 36, 14, 46, 6, 38, 60, 28, 52, 20, 62, 30, 54, 22,
        3, 35, 11, 43, 1, 33, 9, 41, 51, 19, 59, 27, 49, 17, 57, 25,
        15, 47, 7, 39, 13, 45, 5, 37, 63, 31, 55, 23, 61, 29, 53, 21};
    uint32_t *p = px.data();
    const bool dith = c.dither;
    parallelFor(height, [&](int y) {
        for (int x = 0; x < width; x++) {
            const size_t i = size_t(y) * width + x;
            const uint32_t v = p[i];
            float r = float(v & 0xFF) / 255.f, g = float((v >> 8) & 0xFF) / 255.f,
                  b = float((v >> 16) & 0xFF) / 255.f;
            if (needsTone) {
                r *= gain; g *= gain; b *= gain;
                if (std::fabs(ct) > 0.001f) {
                    auto curve = [&](float t) {
                        float u = clampf(t, 0.f, 1.f);
                        float s = u * u * (3 - 2 * u);
                        return u + (s - u) * ct;
                    };
                    r = curve(r); g = curve(g); b = curve(b);
                }
                if (std::fabs(sa) > 0.001f) {
                    float l = 0.299f * r + 0.587f * g + 0.114f * b;
                    float k = 1 + sa;
                    r = l + (r - l) * k; g = l + (g - l) * k; b = l + (b - l) * k;
                }
                if (std::fabs(gm - 1) > 0.001f) {
                    r = std::pow(std::max(0.f, r), 1 / gm);
                    g = std::pow(std::max(0.f, g), 1 / gm);
                    b = std::pow(std::max(0.f, b), 1 / gm);
                }
            }
            float dz = dith ? (bayer[(y & 7) * 8 + (x & 7)] / 64.f - 0.5f) / 255.f : 0.f;
            auto pack = [&](float t) { return uint32_t(clampf((t + dz) * 255 + 0.5f, 0.f, 255.f)); };
            p[i] = pack(r) | (pack(g) << 8) | (pack(b) << 16) | 0xFF000000u;
        }
    });
}

// --------------------------------------------------------------- 着色
std::vector<uint32_t> colorize(const IterationMap &map, const ColorSettings &c,
                               const std::vector<uint32_t> &packedLut, double phase,
                               int &outW, int &outH) {
    clearVectorState();
    outW = outH = 0;
    if (!map.valid()) return {};
    std::vector<uint32_t> px = colorizePacked(map, c, packedLut, phase);
    if (px.empty()) return {};
    if (c.grain > 0.001 && !map.convergence && !colorMethodIsPattern(c.method))
        px = reduceGrain(px, map, c, phase);

    const int n = std::max(1, map.ss);
    if (n == 1) {
        finish(px, map.width, map.height, c);
        outW = map.width;
        outH = map.height;
        return px;
    }
    // n×n 画素を平均して縮小（アンチエイリアス）
    const int w = map.width / n, h = map.height / n, sw = map.width;
    if (w <= 0 || h <= 0) return {};
    std::vector<uint32_t> out(size_t(w) * size_t(h));
    const uint32_t div = uint32_t(n * n);
    const uint32_t *sp = px.data();
    uint32_t *op = out.data();
    parallelFor(h, [&](int y) {
        for (int x = 0; x < w; x++) {
            uint32_t r = 0, g = 0, b = 0;
            for (int j = 0; j < n; j++) {
                const size_t rw = size_t(y * n + j) * sw + size_t(x) * n;
                for (int k = 0; k < n; k++) {
                    uint32_t p = sp[rw + k];
                    r += p & 0xFF; g += (p >> 8) & 0xFF; b += (p >> 16) & 0xFF;
                }
            }
            op[size_t(y) * w + x] = (r / div) | ((g / div) << 8) | ((b / div) << 16) | 0xFF000000u;
        }
    });
    finish(out, w, h, c);
    outW = w;
    outH = h;
    return out;
}

}  // namespace fsx
