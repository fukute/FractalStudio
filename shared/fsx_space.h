// 立体フラクタル（macOS 版 Fractal/Renderer3D.swift に対応）
//
// 描き方は shared/space3d.glsl に 1 つだけ書いてあり、GPU（port/qt/SpaceGL）でも
// CPU（ここの renderSpaceCPU）でも同じものを使う。
#pragma once
#include <cstdint>
#include <vector>

#include "fsx_modes.h"
#include "fsx_render.h"

namespace fsx {

/// シェーダに渡す値。並びと意味は space3d.glsl の先頭を参照
struct SpaceParams {
    float camPos[4], camFwd[4], camRight[4], camUp[4];
    float julia[4], light[4], bgTop[4], bgBottom[4];
    float misc[4], misc2[4], misc3[4];
    int   ints[4];      // 種類, 反復回数, 最大ステップ数
    int   size[4];      // 幅, 高さ, アンチエイリアス
};
SpaceParams makeSpaceParams(const Settings3D &s, const Camera3D &cam, int w, int h, int aa);

/// 256 色ぶんの線形の色（RGBA の float）
std::vector<float> spaceGradient(const GradientPalette &g);

/// 描いた結果。depth は目からその点までの距離（背景は -1）
struct SpaceImage {
    int width = 0, height = 0;
    std::vector<uint32_t> px;
    std::vector<float> depth;
};

/// CPU で描く。止めたら false
bool renderSpaceCPU(const SpaceParams &p, const std::vector<float> &grad, CancelToken *token, SpaceImage &out);

/// 描き方を差し替えられるようにしておく（GPU が使えるときは画面側が GPU 版を渡す）
class SpaceRenderer {
public:
    virtual ~SpaceRenderer() = default;
    virtual bool render(const SpaceParams &p, const std::vector<float> &grad, CancelToken *token, SpaceImage &out) {
        return renderSpaceCPU(p, grad, token, out);
    }
    virtual const char *methodName() const { return "CPU レイマーチング"; }
};

/// 画面の位置 (u, v) に見えている点。背景なら false。cam は絵を描いたときのカメラ
bool pickSpace(const std::vector<float> &depth, int w, int h, const Camera3D &cam, double u, double v, Vec3 &hit);

}  // namespace fsx
