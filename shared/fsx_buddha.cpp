#include "fsx_buddha.h"

#include <cstdio>

extern "C" {
#include "fcore.h"
}

namespace fsx {

std::unique_ptr<BuddhaSession> BuddhaSession::create(const CompiledFormula &f, const BuddhaSettings &s, const Settings2D &s2,
                                                     const Region2D &region, int w, int h, uint32_t seed) {
    clearVectorState();
    fc_bb_params p = {};
    p.width = w;
    p.height = h;
    p.cx = region.cxDouble();
    p.cy = region.cyDouble();
    p.scale = region.scale;
    p.layers = s.nebula ? 3 : 1;
    if (s.nebula) {
        p.maxIter[0] = s.maxR; p.maxIter[1] = s.maxG; p.maxIter[2] = s.maxB;
        p.minIter[0] = p.minIter[1] = p.minIter[2] = s.minIter;
    } else {
        p.maxIter[0] = s.maxIter;
        p.minIter[0] = s.minIter;
    }
    p.anti = s.anti ? 1 : 0;
    p.sampling = s.sampling;
    p.bailout = 4;
    p.sampleRadius = 2.2;
    p.julia = s2.julia ? 1 : 0;
    p.cRe = s2.cRe;
    p.cIm = s2.cIm;
    fc_bb *bb = fc_bb_create(static_cast<const fc_formula *>(f.raw()), &p, seed);
    if (!bb) return nullptr;
    std::unique_ptr<BuddhaSession> o(new BuddhaSession);
    o->ptr_ = bb;
    o->w_ = w;
    o->h_ = h;
    o->layers_ = p.layers;
    return o;
}

std::string BuddhaSession::key(const BuddhaSettings &s, const Settings2D &s2, const Region2D &r, int w, int h) {
    char b[400];
    std::snprintf(b, sizeof b, "%d|%d|%d|%d|%d|%d|%d|%d|%d|%.17g|%.17g|%.17g|%dx%d", s.nebula, s.maxR, s.maxG, s.maxB,
                  s.minIter, s.maxIter, s.anti, s.sampling, s2.julia, s2.cRe, s2.cIm, r.scale, w, h);
    return s2.formula + "\x1f" + s2.z0 + "|" + r.cx + "|" + r.cy + "|" + b;
}

BuddhaSession::~BuddhaSession() { fc_bb_free(static_cast<fc_bb *>(ptr_)); }

void BuddhaSession::run(long long samples, CancelToken *token) {
    clearVectorState();
    static const volatile int never = 0;
    fc_bb_run(static_cast<fc_bb *>(ptr_), samples, token ? &token->flag : &never);
}

long long BuddhaSession::samples() const { return fc_bb_samples(static_cast<const fc_bb *>(ptr_)); }

const char *BuddhaSession::methodName() const {
    return fc_bb_method(static_cast<const fc_bb *>(ptr_)) == 2 ? "メトロポリス法" : "一様サンプリング";
}

std::vector<uint32_t> BuddhaSession::image(const BuddhaSettings &s, const std::vector<uint32_t> &lut) const {
    clearVectorState();
    fc_bb_look lk = {};
    auto put = [](float *o, const RGB &c) { o[0] = c.r; o[1] = c.g; o[2] = c.b; };
    put(lk.color[0], s.colorR);
    put(lk.color[1], layers_ == 3 ? s.colorG : s.colorR);
    put(lk.color[2], layers_ == 3 ? s.colorB : s.colorR);
    lk.exposure = float(s.exposure);
    lk.gamma = float(s.gamma);
    lk.blackPoint = float(s.blackPoint);
    put(lk.bg, s.background);
    if (layers_ == 1 && s.useGradient && !lut.empty()) {
        lk.lut = lut.data();
        lk.lutN = int(lut.size());
    }
    std::vector<uint32_t> out(size_t(w_) * h_);
    fc_bb_render(static_cast<const fc_bb *>(ptr_), &lk, out.data());
    return out;
}

}  // namespace fsx
