#include "fsx_scene.h"

#include <algorithm>

#include "fsx_l10n.h"
#include "fsx_zoom.h"

namespace fsx {

bool FrameRenderer::render(const Scene &s, const FrameOptions &o, CancelToken *token, std::vector<uint32_t> &px) {
    error_.clear();
    px.clear();
    const int w = o.width, h = o.height;
    if (s.mode == Mode::Space) {
        SpaceRenderer &r = space_ ? *space_ : cpu_;
        SpaceImage img;
        if (!r.render(makeSpaceParams(s.settings3D, s.camera, w, h, o.spaceAA), spaceGradient(s.gradient), token, img)) return false;
        px = std::move(img.px);
        return !px.empty();
    }

    const std::string key = s.settings.formula + "\x1f" + s.settings.z0;
    if (!formula_ || key != formulaKey_) {
        std::string err;
        formula_.reset(CompiledFormula::compile(s.settings.formula, s.settings.z0, err));
        formulaKey_ = key;
        if (!formula_) {
            error_ = TF("式のエラー: %s", err.c_str());
            return false;
        }
    }
    const std::vector<uint32_t> lut = s.gradient.packedLut(2048);
    IterationMap map;
    if (s.mode == Mode::Plane) {
        if (!computeAA(*formula_, s.settings, s.region, s.baseScale, w, h, token, &s.colors, map)) return false;
        int ow = 0, oh = 0;
        px = colorize(map, s.colors, lut, 0.0, ow, oh);
        return ow == w && oh == h && !(token && token->cancelled());
    }
    if (s.mode == Mode::Buddha) {
        std::unique_ptr<BuddhaSession> b = BuddhaSession::create(*formula_, s.buddha, s.settings, s.region, w, h);
        if (!b) return false;
        // 進み具合を出すときは小分けにする
        const int parts = token && token->report ? 40 : 1;
        for (int i = 0; i < parts && !(token && token->cancelled()); i++) {
            b->run(o.buddhaSamples * (i + 1) / parts - o.buddhaSamples * i / parts, token);
            if (token) token->step(parts);
        }
        if (token && token->cancelled()) return false;
        px = b->image(s.buddha, s.gradient);
        return true;
    }
    int gw = 0, gh = 0;
    reliefGridSize(w, h, s.relief.detail, o.reliefCells, gw, gh);
    if (token) token->stage(0, 0.3);
    if (!compute(*formula_, s.settings, s.region, s.baseScale, gw, gh, token, &s.colors, map)) return false;
    std::shared_ptr<ReliefData> d = buildRelief(map, s.colors, lut, gradientTintRange(s.gradient), s.relief, s.region, w, token);
    if (!d) return false;
    // 大きく書き出すときもメモリが増えすぎないように、まわりの地形は点の数を抑える
    if (!addReliefOuter(*d, *formula_, s.settings, s.baseScale, s.colors, lut, gradientTintRange(s.gradient), s.relief, w,
                        std::min(o.reliefCells, 3e6), token)) return false;
    std::shared_ptr<const ReliefData> win;
    if (token) token->stage(0.35, 0.5);
    if (!o.reliefDraft)
        win = buildReliefWindow(*d, *formula_, s.settings, s.baseScale, s.colors, lut, gradientTintRange(s.gradient), s.relief,
                                s.reliefCamera, w, h, o.reliefCells, token);
    if (token) token->stage(0.55, 1);
    return !(token && token->cancelled()) && renderRelief(*d, s.relief, s.reliefCamera, w, h, token, o.reliefDraft, px, win.get(), s.relief.classic ? 0 : o.reliefSamples);
}

// ------------------------------------------------------------------ 動画
int MovieJob::width() const { return std::max(16, anim.draft ? std::max(160, anim.width / 2) : anim.width) & ~1; }
int MovieJob::height() const { return std::max(16, anim.draft ? std::max(90, anim.height / 2) : anim.height) & ~1; }
int MovieJob::frames() const { return std::max(2, int(anim.duration * double(anim.fps))); }
int MovieJob::blur() const { return anim.draft ? 1 : std::max(1, std::min(8, anim.motionBlur)); }

MovieRenderer::MovieRenderer(MovieJob job, SpaceRenderer *space) : job_(std::move(job)), frames_(space) {
    weights_ = job_.scene.mode == Mode::Space ? keyWeights(job_.keys3D, job_.anim.constantSpeed)
                                              : keyWeights(job_.keys2D, job_.anim.constantSpeed);
    if (job_.anim.draft) job_.scene.settings.supersample = 1;
}

bool MovieRenderer::at(double t, double colorShift, CancelToken *token, std::vector<uint32_t> &px) {
    if (weights_.empty()) return false;
    int seg = 0;
    double u = 0;
    locateKey(t, weights_, seg, u);
    if (job_.anim.easing) u = u * u * (3 - 2 * u);
    Scene s = job_.scene;
    s.colors.offset += colorShift;
    s.settings3D.colorOffset += colorShift;
    if (s.mode == Mode::Space) s.camera = interpolate(job_.keys3D[size_t(seg)], job_.keys3D[size_t(seg) + 1], u);
    else s.region = interpolate(job_.keys2D[size_t(seg)], job_.keys2D[size_t(seg) + 1], u);
    FrameOptions o;
    o.width = job_.width();
    o.height = job_.height();
    o.reliefCells = job_.reliefCells;
    o.buddhaSamples = (long long)(s.buddha.animMillions * 1e6);
    o.spaceAA = job_.anim.draft ? 1 : job_.anim.antialias3D;
    o.reliefDraft = job_.anim.draft;
    return frames_.render(s, o, token, px);
}

bool MovieRenderer::frame(int pass, int frame, CancelToken *token, std::vector<uint32_t> &px) {
    const AnimationSettings &a = job_.anim;
    const bool backward = a.direction == ZoomDirection::Outward || (a.direction == ZoomDirection::Both && pass == 1);
    const double cycle = backward ? -a.colorCycle : a.colorCycle;
    const int sub = job_.blur();
    std::vector<uint32_t> one;
    std::vector<uint16_t> sum;
    for (int k = 0; k < sub; k++) {
        const double off = sub == 1 ? 0 : (k + 0.5) / sub - 0.5;
        const double t = zoomTimeline(frame + off, job_.frames(), a.direction, pass, a.dynamics, a.pulses);
        if (!at(t, cycle * (frame + off) / a.fps, token, sub == 1 ? px : one)) return false;
        if (sub == 1) return true;
        if (sum.empty()) sum.assign(one.size() * 3, 0);
        for (size_t i = 0; i < one.size(); i++) {
            sum[3 * i] += uint16_t(one[i] & 0xFF);
            sum[3 * i + 1] += uint16_t((one[i] >> 8) & 0xFF);
            sum[3 * i + 2] += uint16_t((one[i] >> 16) & 0xFF);
        }
    }
    px.resize(one.size());
    for (size_t i = 0; i < px.size(); i++) {
        auto avg = [&](int c) { return uint32_t((sum[3 * i + size_t(c)] + sub / 2) / sub); };
        px[i] = avg(0) | (avg(1) << 8) | (avg(2) << 16) | 0xFF000000u;
    }
    return true;
}

}  // namespace fsx
