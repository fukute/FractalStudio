// 共有エンジン（shared/）の確認用。画像を RGBX の生データで吐く。
//   render_cli fractal <preset#> <palette#> <method#> <W> <H> <out.raw>
//   render_cli nature  <engine> <mode> <W> <H> <out.raw>
//   render_cli scene   <表示方式 0-3> <種類・スタイル#> <W> <H> <out.raw>   高低差・立体・ブッダブロ（すべて CPU）
//   render_cli auto    <種> <深さ> <W> <H> <out.raw>                       自動生成した経路の最深部
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "fsx_render.h"
#include "fsx_scene.h"
#include "fsx_types.h"
#include "fsx_zoom.h"

extern "C" {
#include "fcore.h"
}

static void writeRaw(const char *path, const std::vector<uint32_t> &px) {
    FILE *f = fopen(path, "wb");
    if (!f) { std::fprintf(stderr, "cannot write %s\n", path); std::exit(1); }
    fwrite(px.data(), 4, px.size(), f);
    fclose(f);
}

int main(int argc, char **argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: render_cli fractal|nature ...\n"); return 1; }

    if (std::strcmp(argv[1], "fractal") == 0) {
        if (argc < 8) { std::fprintf(stderr, "fractal <preset#> <palette#> <method#> <W> <H> <out>\n"); return 1; }
        int pi = atoi(argv[2]), gi = atoi(argv[3]), mi = atoi(argv[4]);
        int W = atoi(argv[5]), H = atoi(argv[6]);
        const auto &presets = fsx::formulaPresets();
        if (pi < 0 || pi >= int(presets.size())) { std::fprintf(stderr, "bad preset\n"); return 1; }
        const fsx::FormulaPreset &fp = presets[size_t(pi)];

        fsx::Settings2D s;
        s.formula = fp.formula;
        s.z0 = fp.z0;
        s.julia = fp.julia;
        s.cRe = fp.cRe;
        s.cIm = fp.cIm;
        s.convergence = fp.convergence;
        s.bailout = fp.bailout;
        s.maxIter = fp.maxIter;
        s.supersample = 2;

        fsx::Region2D region(fp.cx, fp.cy, fp.scale);
        fsx::ColorSettings cs;
        cs.method = fsx::ColorMethod(mi);

        std::string err;
        fsx::CompiledFormula *cf = fsx::CompiledFormula::compile(s.formula, s.z0, err);
        if (!cf) { std::fprintf(stderr, "compile: %s\n", err.c_str()); return 1; }

        fsx::IterationMap map;
        if (!fsx::computeAA(*cf, s, region, fp.scale, W, H, nullptr, &cs, map)) {
            std::fprintf(stderr, "compute failed\n");
            return 1;
        }
        const auto &pal = fsx::GradientPalette::presets();
        auto lut = pal[size_t(gi % int(pal.size()))].packedLut(2048);
        int ow = 0, oh = 0;
        auto px = fsx::colorize(map, cs, lut, 0.0, ow, oh);
        std::fprintf(stderr, "%s / %s / %s  %dx%d method=%s digits=%d\n",
                     fp.name, pal[size_t(gi % int(pal.size()))].name.c_str(),
                     fsx::colorMethodName(cs.method), ow, oh,
                     fsx::methodName(map.method), map.digits);
        writeRaw(argv[7], px);
        delete cf;
        std::printf("%d %d\n", ow, oh);
        return 0;
    }

    if (std::strcmp(argv[1], "nature") == 0) {
        if (argc < 7) { std::fprintf(stderr, "nature <engine> <mode> <W> <H> <out>\n"); return 1; }
        const char *engine = argv[2];
        int mode = atoi(argv[3]), W = atoi(argv[4]), H = atoi(argv[5]);
        std::vector<uint32_t> px(size_t(W) * size_t(H), 0u);
        float pal[30];
        for (int i = 0; i < 30; i++) pal[i] = float((i * 41) % 100) / 100.f;
        const char *keys[1] = {"seed"};
        double vals[1] = {3};
        int ok = fc_nature_render(engine, mode, 1, keys, vals, 10, pal, W, H, px.data(), nullptr);
        std::fprintf(stderr, "nature %s mode=%d ok=%d\n", engine, mode, ok);
        if (!ok) return 1;
        writeRaw(argv[6], px);
        std::printf("%d %d\n", W, H);
        return 0;
    }

    if (std::strcmp(argv[1], "scene") == 0 && argc >= 7) {
        fsx::Scene s;
        fsx::FrameOptions o;
        s.mode = fsx::Mode(atoi(argv[2]));
        const int k = atoi(argv[3]);
        o.width = atoi(argv[4]);
        o.height = atoi(argv[5]);
        s.gradient = fsx::GradientPalette::presets()[0];
        if (s.mode == fsx::Mode::Relief) fsx::applyReliefStyle(k, s.relief, s.reliefCamera, s.colors, s.gradient);
        if (s.mode == fsx::Mode::Buddha) { fsx::applyBuddhaPreset(k, s.buddha); o.buddhaSamples = 20000000; }
        if (s.mode == fsx::Mode::Space) {
            s.settings3D.type = fsx::SpaceType(k);
            s.settings3D.maxIter = fsx::spaceDefaultIter(s.settings3D.type);
            s.camera = fsx::spaceDefaultCamera(s.settings3D.type);
        }
        fsx::FrameRenderer r;
        std::vector<uint32_t> px;
        if (!r.render(s, o, nullptr, px)) { std::fprintf(stderr, "NG %s\n", r.error().c_str()); return 1; }
        writeRaw(argv[6], px);
        return 0;
    }

    if (std::strcmp(argv[1], "auto") == 0 && argc >= 7) {
        fsx::AutoZoomSettings a;
        a.seed = atoi(argv[2]);
        a.depthExponent = atof(argv[3]);
        fsx::Scene s;
        s.gradient = fsx::GradientPalette::presets()[0];
        fsx::FrameOptions o;
        o.width = atoi(argv[4]);
        o.height = atoi(argv[5]);
        fsx::AutoZoomResult z = fsx::autoZoom(s.settings, s.colors, s.gradient, s.region, o.width, o.height, a, nullptr, nullptr);
        std::printf("%s\n", z.message.c_str());
        if (!z.ok) return 1;
        s.settings = z.settings;
        s.colors = z.colors;
        s.gradient = z.gradient;
        s.baseScale = z.start.scale;
        s.region = z.path.back();
        std::printf("%s\n%s\n%.6g  長さ %.1f 秒\n", s.region.cx.c_str(), s.region.cy.c_str(), s.region.scale, z.duration);
        fsx::FrameRenderer r;
        std::vector<uint32_t> px;
        if (!r.render(s, o, nullptr, px)) return 1;
        writeRaw(argv[6], px);
        return 0;
    }

    std::fprintf(stderr, "unknown mode\n");
    return 1;
}
