// 1 枚の絵・1 本の動画を描くのに必要なものをまとめたもの
// （macOS 版 Fractal/FractalModel.swift の「書き出し」に対応）
#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "fsx_buddha.h"
#include "fsx_modes.h"
#include "fsx_relief.h"
#include "fsx_render.h"
#include "fsx_space.h"

namespace fsx {

/// 画面の状態のうち、絵を決めるもの全部
struct Scene {
    Mode mode = Mode::Plane;
    Settings2D settings;
    Region2D region;
    double baseScale = 3.6;
    ColorSettings colors;
    GradientPalette gradient;
    ReliefSettings relief;
    Camera3D reliefCamera = reliefDefaultCamera();
    Settings3D settings3D;
    Camera3D camera = spaceDefaultCamera(SpaceType::Mandelbulb);
    BuddhaSettings buddha;
};

struct FrameOptions {
    int width = 1280, height = 720;
    double reliefCells = 24e6;         // 地形の点の数の上限
    long long buddhaSamples = 60000000;
    int spaceAA = 1;
    bool reliefDraft = false;          // 高低差を 1 画素 1 点で描く
    int reliefSamples = 0;          // 高低差：1 画素を n×n 点で描く（0 なら設定どおり）
};

/// 書き出し用に 1 枚描く（途中経過は出さない）。
/// 何枚も描くときは、同じものを使い回せるように FrameRenderer を作っておく
class FrameRenderer {
public:
    /// space は立体の描き方（null なら CPU）
    explicit FrameRenderer(SpaceRenderer *space = nullptr) : space_(space) {}
    /// 描けたら true。止めた・式が誤りなら false（誤りのときは error() に理由）
    bool render(const Scene &s, const FrameOptions &o, CancelToken *token, std::vector<uint32_t> &px);
    const std::string &error() const { return error_; }

private:
    SpaceRenderer *space_ = nullptr;
    SpaceRenderer cpu_;
    std::unique_ptr<CompiledFormula> formula_;
    std::string formulaKey_, error_;
};

// ------------------------------------------------------------------ 動画
struct MovieJob {
    Scene scene;
    AnimationSettings anim;
    std::vector<Region2D> keys2D;
    std::vector<Camera3D> keys3D;
    double reliefCells = 24e6;

    bool ready() const { return (scene.mode == Mode::Space ? keys3D.size() : keys2D.size()) >= 2; }
    /// 実際に書き出す大きさ（下書きなら半分。必ず偶数）
    int width() const;
    int height() const;
    int frames() const;                 // 1 本のコマ数
    int passes() const { return anim.direction == ZoomDirection::Both ? 2 : 1; }
    int blur() const;                   // 1 コマに重ねる枚数
};

/// 動画のコマを順に描く
class MovieRenderer {
public:
    MovieRenderer(MovieJob job, SpaceRenderer *space);
    /// pass 本目の frame コマ目（モーションブラー込み）
    bool frame(int pass, int frame, CancelToken *token, std::vector<uint32_t> &px);
    /// 経路の上の位置 t（0〜1）の絵を 1 枚。所要時間の見積もりにも使う
    bool at(double t, double colorShift, CancelToken *token, std::vector<uint32_t> &px);
    const MovieJob &job() const { return job_; }
    const std::string &error() const { return frames_.error(); }

private:
    MovieJob job_;
    std::vector<double> weights_;
    FrameRenderer frames_;
};

}  // namespace fsx
