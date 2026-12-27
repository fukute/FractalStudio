#include "fsx_zoom.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

#include "fsx_l10n.h"

extern "C" {
#include "fcore.h"
}

namespace fsx {

static const double kPi = 3.14159265358979323846;

// ------------------------------------------------------------ 多倍長の文字列
std::string bigOffset(const std::string &v, double delta, int digits) {
    std::vector<char> b(size_t(digits) + 80);
    if (fc_bf_offset(v.c_str(), delta, digits, b.data(), int(b.size()))) return b.data();
    char d[64];
    std::snprintf(d, sizeof d, "%.17g", std::atof(v.c_str()) + delta);
    return d;
}

std::string bigLerp(const std::string &a, const std::string &b, double w, int digits) {
    std::vector<char> o(size_t(digits) + 80);
    if (fc_bf_lerp(a.c_str(), b.c_str(), w, digits, o.data(), int(o.size()))) return o.data();
    char d[64];
    double x = std::atof(a.c_str()), y = std::atof(b.c_str());
    std::snprintf(d, sizeof d, "%.17g", x + (y - x) * w);
    return d;
}

double bigDiff(const std::string &a, const std::string &b) { return fc_bf_diff(a.c_str(), b.c_str()); }

// ------------------------------------------------------------------ 乱数
ZoomRNG::ZoomRNG(int seed) {
    uint64_t s = uint64_t(seed);
    if (seed <= 0) {
        std::random_device rd;
        s = (uint64_t(rd()) << 32) ^ rd();
    }
    state_ = s + 0x9E3779B97F4A7C15ULL;
}

uint64_t ZoomRNG::next() {
    state_ += 0x9E3779B97F4A7C15ULL;
    uint64_t z = state_;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

/// 64 ビット同士の掛け算（MSVC には 128 ビットの整数が無いので、32 ビットずつに分ける）
static void mul64(uint64_t a, uint64_t b, uint64_t &hi, uint64_t &lo) {
    uint64_t al = a & 0xFFFFFFFFu, ah = a >> 32, bl = b & 0xFFFFFFFFu, bh = b >> 32;
    uint64_t ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
    uint64_t mid = (ll >> 32) + (lh & 0xFFFFFFFFu) + (hl & 0xFFFFFFFFu);
    lo = (ll & 0xFFFFFFFFu) | (mid << 32);
    hi = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
}

/// 0..<bound（Swift の next(upperBound:) と同じ、偏りの無い方法）
uint64_t ZoomRNG::upTo(uint64_t bound) {
    uint64_t hi, lo;
    mul64(next(), bound, hi, lo);
    if (lo < bound) {
        const uint64_t t = (0 - bound) % bound;
        while (lo < t) mul64(next(), bound, hi, lo);
    }
    return hi;
}

double ZoomRNG::halfOpen(double a, double b) {
    for (;;) {
        double unit = double(next() & ((uint64_t(1) << 53) - 1)) * 1.1102230246251565e-16;
        double r = (b - a) * unit + a;
        if (r != b) return r;
    }
}

double ZoomRNG::closed(double a, double b) {
    const uint64_t top = uint64_t(1) << 53;
    uint64_t r = upTo(top + 1);
    if (r == top) return b;
    return (b - a) * (double(r) * 1.1102230246251565e-16) + a;
}

int ZoomRNG::integer(int a, int b) { return a + int(upTo(uint64_t(int64_t(b) - int64_t(a)) + 1)); }
bool ZoomRNG::boolean() { return ((next() >> 17) & 1) == 0; }

// ------------------------------------------------------------ キーフレーム
/// 画面の上で止まって見える点を中心にした、指数的なズーム
Region2D interpolate(const Region2D &a, const Region2D &b, double u) {
    const double la = std::log(a.scale), lb = std::log(b.scale);
    const double s = std::exp(la + (lb - la) * u);
    double w = u;
    if (std::fabs(lb - la) > 1e-9) w = (1 - s / a.scale) / (1 - b.scale / a.scale);
    const int dg = std::max(a.digits(), b.digits());
    return Region2D(bigLerp(a.cx, b.cx, w, dg), bigLerp(a.cy, b.cy, w, dg), s);
}

Camera3D interpolate(const Camera3D &a, const Camera3D &b, double u) {
    const double d = std::exp(std::log(a.distance) + (std::log(b.distance) - std::log(a.distance)) * u);
    double w = u;
    if (std::fabs(b.distance - a.distance) > 1e-12 * std::max(a.distance, b.distance))
        w = (d - a.distance) / (b.distance - a.distance);
    double dyaw = b.yaw - a.yaw;
    while (dyaw > kPi) dyaw -= 2 * kPi;
    while (dyaw < -kPi) dyaw += 2 * kPi;
    Camera3D c = a;
    c.setTarget(a.target() + (b.target() - a.target()) * w);
    c.distance = d;
    c.yaw = a.yaw + dyaw * u;
    c.pitch = a.pitch + (b.pitch - a.pitch) * u;
    c.fov = std::exp(std::log(a.fov) + (std::log(b.fov) - std::log(a.fov)) * u);
    return c;
}

std::vector<double> keyWeights(const std::vector<Region2D> &k, bool constant) {
    std::vector<double> o;
    for (size_t i = 0; i + 1 < k.size(); i++) {
        if (!constant) { o.push_back(1); continue; }
        double z = std::fabs(std::log(k[i + 1].scale / k[i].scale));
        double pan = std::hypot(bigDiff(k[i + 1].cx, k[i].cx), bigDiff(k[i + 1].cy, k[i].cy)) / std::min(k[i].scale, k[i + 1].scale);
        o.push_back(std::max(0.25, z + std::min(pan, 3.0) * 0.5));
    }
    return o;
}

std::vector<double> keyWeights(const std::vector<Camera3D> &k, bool constant) {
    std::vector<double> o;
    for (size_t i = 0; i + 1 < k.size(); i++) {
        if (!constant) { o.push_back(1); continue; }
        o.push_back(std::max(0.25, std::fabs(std::log(k[i + 1].distance / k[i].distance)) +
                                       std::fabs(k[i + 1].yaw - k[i].yaw) + std::fabs(k[i + 1].pitch - k[i].pitch)));
    }
    return o;
}

void locateKey(double t, const std::vector<double> &weights, int &segment, double &u) {
    double total = 0, acc = 0;
    for (double w : weights) total += w;
    for (size_t i = 0; i < weights.size(); i++) {
        const double n = weights[i] / total;
        if (t <= acc + n || i + 1 == weights.size()) {
            segment = int(i);
            u = std::min(1.0, std::max(0.0, n > 0 ? (t - acc) / n : 0));
            return;
        }
        acc += n;
    }
    segment = 0;
    u = 1;
}

double zoomWarp(double t, double dynamics, int pulses) {
    const double x = std::min(1.0, std::max(0.0, t));
    const double s = x * x * (3 - 2 * x);
    double u = x + (s - x) * 0.65;                       // 出だしと終わりをなめらかに
    const double d = std::min(0.92, std::max(0.0, dynamics));
    if (d > 0.001 && pulses > 0) {
        const double k = 2 * kPi * pulses;
        u += d * std::sin(k * u) / k;                    // 速さに波を付ける（逆戻りしない範囲）
    }
    return std::min(1.0, std::max(0.0, u));
}

double zoomTimeline(double frame, int total, ZoomDirection dir, int pass, double dynamics, int pulses) {
    const double t = std::min(1.0, std::max(0.0, frame / double(std::max(1, total - 1))));
    switch (dir) {
    case ZoomDirection::Inward: return zoomWarp(t, dynamics, pulses);
    case ZoomDirection::Outward: return 1 - zoomWarp(t, dynamics, pulses);
    case ZoomDirection::RoundTrip:
        return zoomWarp(t < 0.5 ? t * 2 : (1 - t) * 2, dynamics, std::max(1, pulses / 2));
    default: {
        const double w = zoomWarp(t, dynamics, pulses);
        return pass == 0 ? w : 1 - w;
    }
    }
}

// ================================================================ 核探し
double Nucleus::scale(double K) const { return K * std::pow(10, sizeLog10); }

int nucleusPower(const Settings2D &s) {
    if (s.julia) return 0;
    auto squeeze = [](const std::string &v) {
        std::string o;
        for (char c : v) if (c != ' ') o.push_back(c >= 'A' && c <= 'Z' ? char(c + 32) : c);
        return o;
    };
    std::string z0 = squeeze(s.z0);
    if (!z0.empty() && z0 != "0") return 0;
    std::string t = squeeze(s.formula);
    for (size_t p; (p = t.find("z*z")) != std::string::npos;) t.replace(p, 3, "z^2");
    if (t.size() < 3 || t.compare(t.size() - 2, 2, "+c") != 0) return 0;
    std::string head = t.substr(0, t.size() - 2);
    if (head == "z²") return 2;
    if (head.size() != 3 || head.compare(0, 2, "z^") != 0) return 0;
    int d = head[2] - '0';
    return d >= 2 && d <= 8 ? d : 0;
}

bool findNucleus(const std::string &cx, const std::string &cy, double radius, int power, int maxPeriod,
                 CancelToken *token, Nucleus &out) {
    clearVectorState();
    static const volatile int never = 0;
    std::vector<char> bx(2048), by(2048);
    double size = 0, angle = 0;
    int period = fc_nucleus_find(cx.c_str(), cy.c_str(), radius, power, maxPeriod, bx.data(), by.data(), int(bx.size()),
                                 &size, &angle, token ? &token->flag : &never);
    // 10^size が倍精度で表せる範囲だけを使う（0 になると倍率が無限大になる）
    if (period <= 0 || !bx[0] || !by[0] || !std::isfinite(size) || size >= -0.3 || size <= -290) return false;
    out.cx = bx.data();
    out.cy = by.data();
    out.period = period;
    out.sizeLog10 = size;
    return true;
}

std::vector<Nucleus> nucleusChain(int power, const Region2D &start, const Region2D &seed, double depth, int maxPeriod,
                                  ZoomRNG &rng, CancelToken *token,
                                  const std::function<void(double, const std::string &)> &progress) {
    auto stopped = [&] { return token && token->cancelled(); };
    std::vector<Nucleus> found;
    const double baseLog = std::log10(start.scale), tooDeep = depth + 1.0;
    auto reachOf = [&](const Nucleus &n) { return baseLog - std::log10(n.scale()); };

    // 入口：境界ぞいの点のまわりで最初の核を探す。見つからないことがあるので、半径と場所を変えて粘る
    Nucleus cur;
    bool have = false, done = false;
    for (double r : {0.3, 0.18, 0.1, 0.055, 0.03}) {
        for (int jitter = 0; jitter < 3 && !done; jitter++) {
            if (stopped()) { done = true; break; }
            std::string px = seed.cx, py = seed.cy;
            if (jitter > 0) {
                const int dg = seed.digits() + 8;
                px = bigOffset(px, rng.closed(-0.25, 0.25) * seed.scale, dg);
                py = bigOffset(py, rng.closed(-0.25, 0.25) * seed.scale, dg);
            }
            Nucleus n;
            if (findNucleus(px, py, seed.scale * r, power, std::min(maxPeriod, 8000), token, n)) {
                // いきなり目標より深い核に当たったら、覚えておくだけにして浅い核を探し続ける
                if (!have || reachOf(n) < reachOf(cur)) { cur = n; have = true; }
                if (reachOf(n) <= tooDeep) done = true;
            }
        }
        if (done) break;
    }
    if (!have) return found;
    found.push_back(cur);

    for (int step = 0; step < 24; step++) {
        if (stopped()) break;
        const double reached = reachOf(cur);
        if (progress)
            progress(std::min(1.0, std::max(0.0, reached / std::max(1.0, depth))),
                     TF("周期 %d ／ ×%.3g", cur.period, std::pow(10, reached)));
        if (reached >= depth) break;
        const double size = std::pow(10, cur.sizeLog10);
        Nucleus best;
        bool any = false;
        // 今の核のすぐ外側を見て、もっと周期の大きい（＝小さい）核を拾う
        for (int attempt = 0; attempt < 40; attempt++) {
            if (stopped()) break;
            const double r = size * rng.closed(1.2, 3.0);
            const double th = rng.halfOpen(0, 2 * kPi);
            const int dg = int(-cur.sizeLog10 * 3) + 60;
            std::string px = bigOffset(cur.cx, r * std::cos(th), dg), py = bigOffset(cur.cy, r * std::sin(th), dg);
            Nucleus n;
            if (!findNucleus(px, py, r * rng.closed(0.15, 0.4), power, maxPeriod, token, n)) continue;
            if (n.period <= cur.period || n.sizeLog10 >= cur.sizeLog10 - 0.8) continue;
            if (reachOf(n) > tooDeep) continue;                       // 目標より深い所へは降りない
            if (!any || n.sizeLog10 > best.sizeLog10) { best = n; any = true; }   // 降り方がゆるやかなもの
            if (attempt > 10 && any) break;
        }
        if (!any) break;
        cur = best;
        found.push_back(cur);
    }
    return found;
}

/// 目的の深さにいちばん近い段（1 段の降り幅が大きいので、行き過ぎた段は使わない）
static const Nucleus *pickNucleus(const std::vector<Nucleus> &levels, double baseScale, double depth, double K) {
    auto reach = [&](const Nucleus &n) { return std::log10(baseScale) - std::log10(n.scale(K)); };
    const Nucleus *best = nullptr;
    for (int under = 1; under >= 0 && !best; under--)
        for (const Nucleus &n : levels) {
            if (under && reach(n) > depth + 0.75) continue;
            if (!best || std::fabs(reach(n) - depth) < std::fabs(reach(*best) - depth)) best = &n;
        }
    return best;
}

// ============================================================ 拡大先を探す
namespace {

struct Target { double dx = 0, dy = 0; };     // 横幅を 1 としたときの、中心からのずれ

/// 半径 r の移動平均（端は端の値を繰り返す）
std::vector<double> boxMean(const std::vector<double> &src, int w, int h, int r) {
    std::vector<double> tmp(src.size()), out(src.size());
    const double d = 2 * r + 1;
    auto cl = [](int v, int n) { return std::min(n - 1, std::max(0, v)); };
    for (int y = 0; y < h; y++) {
        const size_t row = size_t(y) * w;
        double sum = 0;
        for (int x = -r; x <= r; x++) sum += src[row + cl(x, w)];
        for (int x = 0; x < w; x++) {
            tmp[row + x] = sum / d;
            sum += src[row + cl(x + r + 1, w)] - src[row + cl(x - r, w)];
        }
    }
    for (int x = 0; x < w; x++) {
        double sum = 0;
        for (int y = -r; y <= r; y++) sum += tmp[size_t(cl(y, h)) * w + x];
        for (int y = 0; y < h; y++) {
            out[size_t(y) * w + x] = sum / d;
            sum += tmp[size_t(cl(y + r + 1, h)) * w + x] - tmp[size_t(cl(y - r, h)) * w + x];
        }
    }
    return out;
}

/// 画面の様子。detail は「脱出した画素だけ」で測る（内部を混ぜると水増しされる）
void quality(const std::vector<float> &v, double &interior, double &detail) {
    interior = 1;
    detail = 0;
    if (v.empty()) return;
    double inside = 0, n = 0, sum = 0, sum2 = 0;
    for (float x : v) {
        if (x < 0) { inside++; continue; }
        double l = std::log1p(double(x));
        n++;
        sum += l;
        sum2 += l * l;
    }
    interior = inside / double(v.size());
    if (n <= 10) return;
    const double mean = sum / n;
    detail = std::sqrt(std::max(sum2 / n - mean * mean, 0.0));
}

Settings2D probeSettings(const Settings2D &s, double scale, double base) {
    Settings2D p = s;
    p.supersample = 1;
    if (s.effectiveIter(scale, base) > 60000) {
        p.autoIter = false;
        p.maxIter = 60000;
    }
    return p;
}

/// 次に寄っていく画素を選ぶ
///   ・集合の内部は選ばない（拡大しても真っ黒にならない）
///   ・まわりに内部が 3 割ほどある＝境界ぞいを好む
///   ・反復回数のばらつきが大きい＝模様が細かい所を好む
///   ・画面の端は選ばない
///   ・上位の候補から重み付きの抽選（毎回ちがう経路になる）
bool pickTarget(const std::vector<float> &values, int w, int h, double itMax, double minibrot,
                const Target *avoid, ZoomRNG &rng, Target &out) {
    const double edge = 0.34;
    const size_t n = size_t(w) * h;
    if (n == 0 || values.size() < n) return false;
    std::vector<double> inside(n), lv(n), lv2(n);
    for (size_t i = 0; i < n; i++) {
        const double v = values[i];
        inside[i] = v < 0 ? 1 : 0;
        lv[i] = std::log1p(std::max(v < 0 ? itMax : v, 0.0));
        lv2[i] = lv[i] * lv[i];
    }
    const std::vector<double> inFrac = boxMean(inside, w, h, 2), wide = boxMean(inside, w, h, 6);
    const std::vector<double> mean = boxMean(lv, w, h, 2), sq = boxMean(lv2, w, h, 2);
    std::vector<double> sd(n);
    double sdMax = 1e-9;
    for (size_t i = 0; i < n; i++) {
        sd[i] = std::sqrt(std::max(sq[i] - mean[i] * mean[i], 0.0));
        sdMax = std::max(sdMax, sd[i]);
    }
    const double aspect = double(h) / double(w), logIt = std::log1p(std::max(itMax, 2.0));
    struct Cand { double score; Target t; };
    std::vector<Cand> cands;
    auto cl = [](double x) { return std::min(std::max(x, 0.0), 1.0); };
    for (int y = 0; y < h; y++) {
        const double gy = (0.5 - (y + 0.5) / h) * aspect;
        if (std::fabs(gy) > edge * aspect) continue;
        for (int x = 0; x < w; x++) {
            const size_t i = size_t(y) * w + x;
            if (values[i] < 0) continue;
            const double gx = (x + 0.5) / w - 0.5;
            if (std::fabs(gx) > edge) continue;
            if (avoid && (gx - avoid->dx) * (gx - avoid->dx) + (gy - avoid->dy) * (gy - avoid->dy) < 0.0036) continue;
            const double bell = std::exp(-std::pow((inFrac[i] - 0.30) / 0.24, 2));
            const double blob = cl((inFrac[i] - 0.05) / 0.25) * cl((0.55 - wide[i]) / 0.35);
            const double high = cl(lv[i] / logIt);       // 反復回数が多い＝入り組んだ所
            const double dist2 = (gx * gx + gy * gy) / (edge * edge);
            cands.push_back({bell + 1.15 * (sd[i] / sdMax) + high - 0.35 * dist2 + minibrot * blob, Target{gx, gy}});
        }
    }
    if (cands.empty()) return false;
    std::stable_sort(cands.begin(), cands.end(), [](const Cand &a, const Cand &b) { return a.score > b.score; });
    const size_t k = std::min<size_t>(12, cands.size());
    const double lo = cands[k - 1].score;
    double weight[12], total = 0;
    for (size_t i = 0; i < k; i++) {
        weight[i] = std::pow(cands[i].score - lo + 0.05, 2);
        total += weight[i];
    }
    double pick = rng.halfOpen(0, total);
    for (size_t i = 0; i < k; i++) {
        pick -= weight[i];
        if (pick <= 0) { out = cands[i].t; return true; }
    }
    out = cands[0].t;
    return true;
}

}  // namespace

std::vector<Region2D> findZoomPath(const CompiledFormula &f, const Settings2D &s, const Region2D &start, double baseScale,
                                   double aspect, int videoWidth, const AutoZoomSettings &o, ZoomRNG &rng,
                                   CancelToken *token, const std::function<void(double)> &progress) {
    const int pw = std::max(32, std::min(160, o.probeWidth));
    const int ph = std::max(20, int(double(pw) / std::max(0.3, aspect)));
    const double target = start.scale / std::pow(10, std::max(0.5, o.depthExponent));
    const double step = std::max(1.4, o.stepFactor);
    const double zoomW = std::max(320, videoWidth);
    std::vector<Region2D> path{start};
    std::vector<double> pixelDetail{1.0};     // 各段の「動画の画素で見たときの細かさ」
    Region2D cur = start;
    Target avoid;
    bool hasAvoid = false;
    int fails = 0;

    for (int steps = 0; cur.scale > target && steps < 600; steps++) {
        if (token && token->cancelled()) break;
        const Settings2D ps = probeSettings(s, cur.scale, baseScale);
        IterationMap m;
        if (!compute(f, ps, cur, baseScale, pw, ph, token, nullptr, m)) break;
        const double prog = std::log(start.scale / cur.scale) / std::max(1e-9, std::log(start.scale / target));
        const double mini = o.minibrotLanding ? 1.6 * std::max(0.0, prog - 0.55) / 0.45 : 0;
        Target t;
        if (!pickTarget(m.values, pw, ph, ps.effectiveIter(cur.scale, baseScale), mini, hasAvoid ? &avoid : nullptr, rng, t)) {
            if (path.size() <= 1) break;
            path.pop_back();                  // 行き止まり：1 つ戻ってやり直す
            pixelDetail.pop_back();
            cur = path.back();
            hasAvoid = false;
            continue;
        }
        const int dg = cur.digits() + 8;
        Region2D next(bigOffset(cur.cx, t.dx * cur.scale, dg), bigOffset(cur.cy, t.dy * cur.scale, dg), cur.scale / step);
        const Settings2D ps2 = probeSettings(s, next.scale, baseScale);
        IterationMap m2, m3;
        if (!compute(f, ps2, next, baseScale, pw, ph, token, nullptr, m2)) break;
        double interior, detail, in3, px;
        quality(m2.values, interior, detail);
        // 動画の 1 画素の細かさで中央をのぞき、砂嵐・のっぺりを見分ける
        Region2D zoomed(next.cx, next.cy, next.scale * 48 / zoomW);
        Settings2D ps3 = probeSettings(s, next.scale, baseScale);
        ps3.autoIter = false;                 // 反復回数は動画の 1 コマと同じにそろえる
        ps3.maxIter = ps2.effectiveIter(next.scale, baseScale);
        if (!compute(f, ps3, zoomed, baseScale, 48, 48, token, nullptr, m3)) break;
        quality(m3.values, in3, px);
        // 真っ黒（内部に落ちた）／のっぺり／砂嵐なら選び直す
        if (interior > 0.78 || detail < 0.10 || px > 1.0 || px < 0.04) {
            avoid = t;
            hasAvoid = true;
            if (++fails > 25) break;          // これ以上きれいな拡大先が無い
            continue;
        }
        hasAvoid = false;
        fails = 0;
        path.push_back(next);
        pixelDetail.push_back(px);
        cur = next;
        if (progress) progress(std::min(1.0, prog));
    }
    // のっぺりした所で終わらないように、見ごたえの無い末尾を落とす
    while (path.size() > 2 && pixelDetail.back() < 0.12) {
        path.pop_back();
        pixelDetail.pop_back();
    }
    if (o.centered && path.size() >= 2) {
        // 最深部を中心に固定したまま寄る経路にする
        Region2D last = path.back();
        return {Region2D(last.cx, last.cy, start.scale), last};
    }
    return path;
}

// ================================================================ 自動生成
namespace {

struct ZoomFormula { const char *name, *formula, *z0; double cx, cy, scale, weight; };
/// 深い拡大まで模様が続くことを確かめた式だけを候補にする
const ZoomFormula kFormulas[] = {
    {"マンデルブロ集合", "z^2 + c", "0", -0.6, 0, 3.6, 5.0},
    {"トリコーン（マンデルバー）", "conj(z)^2 + c", "0", -0.3, 0, 4, 1.5},
    {"マルチブロ 3次", "z^3 + c", "0", 0, 0, 3.2, 2.0},
    {"マルチブロ 4次", "z^4 + c", "0", 0, 0, 3.0, 1.5},
    {"マルチブロ 5次", "z^5 + c", "0", 0, 0, 3.0, 1.5},
};
/// 動画向きの着色方式（ヒストグラム均等化はコマごとに色が変わってちらつくので外す）
const struct { ColorMethod m; double weight; } kMethods[] = {
    {ColorMethod::Smooth, 3.0}, {ColorMethod::Stripe, 1.6}, {ColorMethod::Tia, 1.4}, {ColorMethod::Curvature, 1.0},
    {ColorMethod::ExpSmooth, 1.0}, {ColorMethod::Distance, 1.2}, {ColorMethod::FieldLines, 0.8},
    {ColorMethod::OrbitLength, 0.8}, {ColorMethod::PointTrap, 0.8}, {ColorMethod::Stalks, 0.8},
    {ColorMethod::RingTrap, 0.6}, {ColorMethod::StainedGlass, 0.7}, {ColorMethod::Flowers, 0.5}, {ColorMethod::Spheres, 0.4},
};

template <class A, size_t N> size_t weightedIndex(const A (&items)[N], ZoomRNG &rng) {
    double total = 0;
    for (const A &a : items) total += a.weight;
    double x = rng.halfOpen(0, total);
    for (size_t i = 0; i < N; i++) {
        x -= items[i].weight;
        if (x <= 0) return i;
    }
    return N - 1;
}

/// 式・配色をくじで決める。くじを引く順番も macOS 版と同じ
void randomize(const AutoZoomSettings &o, ZoomRNG &rng, AutoZoomResult &r, std::string &fname, std::string &cname) {
    fname = T("現在の式");
    if (o.randomFormula) {
        const ZoomFormula &fm = kFormulas[weightedIndex(kFormulas, rng)];
        r.settings.formula = fm.formula;
        r.settings.z0 = fm.z0;
        r.settings.julia = false;
        r.settings.convergence = false;
        r.settings.bailout = 1000;
        r.start = Region2D(fm.cx, fm.cy, fm.scale);
        fname = T(fm.name);
    }
    r.settings.autoIter = true;
    r.settings.maxIter = std::min(4000, std::max(400, int(380 + 36 * o.depthExponent)));
    r.settings.precision = Precision::Auto;

    cname = T("現在の配色");
    if (!o.randomColor) return;
    ColorSettings &c = r.colors;
    c.method = kMethods[weightedIndex(kMethods, rng)].m;
    if (c.method == ColorMethod::Stripe) {
        r.settings.bailout = 1e5;
        c.stripeDensity = rng.closed(2, 8);
    } else if (c.method == ColorMethod::Tia || c.method == ColorMethod::Curvature || c.method == ColorMethod::FieldLines) {
        r.settings.bailout = 1e4;
    }
    if (colorMethodUsesTrap(c.method)) {
        const double a = rng.halfOpen(0, 2 * kPi), rr = rng.closed(0, 0.6);
        c.trapX = std::cos(a) * rr;
        c.trapY = std::sin(a) * rr;
        c.trapRadius = rng.closed(0.2, 0.8);
    }
    c.mapping = ColorMapping::Log;
    c.density = rng.closed(0.35, 1.2);
    c.offset = rng.closed(0, 1);
    const bool pattern = colorMethodIsPattern(c.method);
    // 4 割くらいは陰影を強めにして、立体感のある見た目にする
    if (pattern) c.hillshade = 0;
    else if (rng.closed(0, 1) < 0.4) c.hillshade = rng.closed(0.55, 1.0);
    else c.hillshade = rng.closed(0, 0.45);
    if (!pattern && o.useContours) {
        const double dice = rng.closed(0, 1);
        c.contours = dice < 0.75 ? rng.integer(6, 22) : rng.integer(3, 5);
        c.contourStrength = rng.closed(0.3, 0.75);
    } else {
        c.contours = 0;
    }
    c.grain = 0.7;
    if (pattern) {
        c.patternCells = rng.integer(1, 3);
        c.petals = rng.integer(5, 9);
        c.patternSize = rng.closed(0.75, 0.95);
    }
    const auto &ps = GradientPalette::presets();
    r.gradient = ps[size_t(rng.integer(0, int(ps.size()) - 1))];
    if (rng.closed(0, 1) < 0.75) {
        c.interior = RGB(0, 0, 0);
    } else {
        const std::vector<RGB> lut = r.gradient.lut(64);
        const RGB b = lut[size_t(rng.integer(0, int(lut.size()) - 1))];
        c.interior = RGB(b.r * 0.25f, b.g * 0.25f, b.b * 0.25f);
    }
    // 色はゆっくり流す
    const double sign = rng.boolean() ? 1 : -1;
    r.colorCycle = sign * rng.closed(0.015, 0.08);
    cname = std::string(T(colorMethodName(c.method))) + "／" + T(r.gradient.name.c_str());
}

}  // namespace

AutoZoomResult autoZoom(const Settings2D &current, const ColorSettings &colors, const GradientPalette &gradient,
                        const Region2D &base, int videoWidth, int videoHeight, const AutoZoomSettings &o,
                        CancelToken *token, const std::function<void(double, const std::string &)> &progress) {
    auto stopped = [&] { return token && token->cancelled(); };
    auto tell = [&](double p, const std::string &s) { if (progress) progress(p, s); };
    AutoZoomResult r;
    r.settings = current;
    r.colors = colors;
    r.gradient = gradient;
    r.start = base;
    ZoomRNG rng(o.seed);
    std::string fname, cname, err;
    randomize(o, rng, r, fname, cname);
    std::unique_ptr<CompiledFormula> f(CompiledFormula::compile(r.settings.formula, r.settings.z0, err));
    if (!f) {
        r.message = TF("式のエラー: %s", err.c_str());
        return r;
    }
    tell(0, T("拡大先を探しています…"));
    // 摂動法が使えない式は 4 倍精度の限界まで
    AutoZoomSettings opts = o;
    if (!f->perturbable()) opts.depthExponent = std::min(o.depthExponent, 26.0);
    const int vw = std::max(16, videoWidth);
    const double aspect = double(vw) / double(std::max(16, videoHeight));

    std::string note;
    const int power = o.useNucleus ? nucleusPower(r.settings) : 0;
    if (power) {
        tell(0, T("核（ミニマンデルブロの中心）を探しています…"));
        // まず境界ぞいを少し降りて、核がありそうな所まで行く
        AutoZoomSettings so = opts;
        so.depthExponent = 3.0;
        so.minibrotLanding = false;
        so.centered = false;
        const std::vector<Region2D> seed = findZoomPath(*f, r.settings, r.start, r.start.scale, aspect, vw, so, rng, token, nullptr);
        const std::vector<Nucleus> chain = nucleusChain(power, r.start, seed.empty() ? r.start : seed.back(), opts.depthExponent,
                                                        std::max(100, o.maxPeriod), rng, token,
                                                        [&](double p, const std::string &s) { tell(p, T("核を探しています… ") + s); });
        const double K = std::max(2.0, o.landingFill);
        if (const Nucleus *n = pickNucleus(chain, r.start.scale, opts.depthExponent, K)) {
            const double end = std::max(1e-290, n->scale(K));
            r.path = {Region2D(n->cx, n->cy, r.start.scale), Region2D(n->cx, n->cy, end)};
            // 反復回数は周期で決める（少ないと、まだ発散していない点が黒い斑点として残る）
            const double depth = std::log10(r.start.scale / end);
            const double want = double(n->period) * std::max(4.0, o.iterPerPeriod);
            r.settings.maxIter = int(std::max(300.0, std::min(4e6, want / (1 + 0.45 * depth))));
            note = TF("核：周期 %d ／ 反復 %d（%d 段）", n->period, int(want), int(chain.size()));
        }
    }
    if (r.path.empty() && !stopped()) {
        if (o.useNucleus) note = T("核が見つからず境界ぞいの探索に切り替えました");
        r.path = findZoomPath(*f, r.settings, r.start, r.start.scale, aspect, vw, opts, rng, token,
                              [&](double p) { tell(p, T("拡大先を探しています…")); });
    }
    if (stopped()) {
        r.message = T("自動生成を中断しました");
        return r;
    }
    if (r.path.size() < 2) {
        r.message = T("拡大先が見つかりませんでした。もう一度試してください");
        return r;
    }
    r.ok = true;
    const double mag = r.start.scale / r.path.back().scale;
    if (o.fitDuration) {
        const double sec = std::log10(mag) / std::max(0.05, o.decadesPerSecond);
        r.duration = std::min(300.0, std::max(6.0, std::round(sec * 2) / 2));
    }
    const std::string tail = note.empty() ? TF("（キーフレーム %d）", int(r.path.size())) : " ／ " + note;
    r.message = TF("自動生成：%s ／ %s ／ ×%.3g%s", fname.c_str(), cname.c_str(), mag, tail.c_str());
    return r;
}

std::string timeText(double sec) {
    const int s = int(std::lround(sec));
    if (s < 60) return TF("%d秒", s);
    if (s < 3600) return TF("%d分%d秒", s / 60, s % 60);
    return TF("%d時間%d分", s / 3600, s % 3600 / 60);
}

}  // namespace fsx
