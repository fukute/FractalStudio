// 高低差 3D：反復回数を高さとみなした地形（macOS 版 Fractal/ReliefRenderer.swift に対応）
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

#include "fsx_modes.h"
#include "fsx_render.h"

namespace fsx {

/// 地形 1 つ分。作ったあとは書き換えないので、画面側と計算側で共有してよい
struct ReliefData {
    int gw = 0, gh = 0;
    std::vector<float> height;     // 0〜1
    std::vector<float> color;      // 線形 RGB
    std::vector<float> ao;
    std::vector<float> blockMax;
    int blockSize = 16;
    Region2D region;
    bool coarse = false;           // すぐに出すための粗い地形か
};

/// 地形の点の数：出力の画素数 × 細かさ（maxCells を超えないように縮める）
void reliefGridSize(int w, int h, double detail, double maxCells, int &gw, int &gh);

/// グラデーションの範囲（最後の色の位置まで）。高さで色付けするときに使う
float gradientTintRange(const GradientPalette &g);

/// 反復回数マップから地形を作る。outWidth は描く絵の幅（等高線の太さを合わせるため）。
/// 途中で止めたら null
std::shared_ptr<ReliefData> buildRelief(const IterationMap &map, const ColorSettings &c,
                                        const std::vector<uint32_t> &lut, float tintRange,
                                        const ReliefSettings &r, const Region2D &region,
                                        int outWidth, CancelToken *token);

/// 描く。draft は下見用（1 画素 1 点）。止めたら false
bool renderRelief(const ReliefData &d, const ReliefSettings &r, const Camera3D &cam, int w, int h,
                  CancelToken *token, bool draft, std::vector<uint32_t> &out);

/// 画面の位置 (u, v) に見えている地形の点。何も無ければ false
bool pickRelief(const ReliefData &d, const ReliefSettings &r, const Camera3D &cam, int w, int h,
                double u, double v, Vec3 &hit);

/// 地形の上の位置 (x, z) → 複素平面での、範囲の中心からのずれ
void reliefToComplex(const ReliefData &d, double x, double z, double &dx, double &dy);

}  // namespace fsx
