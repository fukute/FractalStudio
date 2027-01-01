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

    // 高さと色の基準。見えている所だけを細かく作り直すときに、全体とそろえるために使う
    struct Stats { float vmin = 0, p90 = 1, p995 = 1, xmax = 1, lref = 1; ColorNorm color; } stats;
    // 全体の一部だけを細かくした地形のときの、置き場所（ワールド座標）
    float x0 = 0, z0 = 0, cell = 0;
    float core[4] = {0, 0, 0, 0};
    // 見えている所だけの細かい地形は、手前から奥へ 3 枚まで重ねる。その次の 1 枚。無ければ null
    std::shared_ptr<const ReliefData> far;
    // まわりの地形（内側から順。画面いっぱいに描かないときは空）
    std::vector<std::shared_ptr<ReliefData>> outer;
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
                                        int outWidth, CancelToken *token, const ReliefData *base = nullptr);

/// まわりの地形を作って d.outer に入れる（r.extend がオフなら何もしない）。maps は反復計算の結果の使い回し用：
/// 同じ範囲・同じ大きさのものが入っていれば計算を省き、無ければ計算して入れる。止めたら false
bool addReliefOuter(ReliefData &d, const CompiledFormula &f, const Settings2D &s2, double baseScale, const ColorSettings &c,
                    const std::vector<uint32_t> &lut, float tintRange, const ReliefSettings &r, int outWidth,
                    double maxCells, CancelToken *token, std::vector<IterationMap> *maps = nullptr);

/// いまのカメラで細かい地形が要るか。0：要らない、1：old がそのまま使える、2：作る必要がある
int reliefWindowNeed(const ReliefData &base, const ReliefSettings &r, const Camera3D &cam, int w, int h, double maxCells,
                     const ReliefData *old);

/// カメラを近づけて 1 点 1 点が大きく見えているとき、見えている所だけを細かく計算し直した地形を作る。
/// 要らないときは null。old がそのまま使えるときは old を返す（同じ base から作ったものに限る）
std::shared_ptr<const ReliefData> buildReliefWindow(const ReliefData &base, const CompiledFormula &f, const Settings2D &s2,
                                                    double baseScale, const ColorSettings &c,
                                                    const std::vector<uint32_t> &lut, float tintRange,
                                                    const ReliefSettings &r, const Camera3D &cam, int w, int h,
                                                    double maxCells, CancelToken *token,
                                                    std::shared_ptr<const ReliefData> old = nullptr);

/// 描く。draft は下見用（1 画素 1 点）。samples は 1 画素を n×n 点で描くときの n（0 なら設定どおり）。止めたら false
bool renderRelief(const ReliefData &d, const ReliefSettings &r, const Camera3D &cam, int w, int h,
                  CancelToken *token, bool draft, std::vector<uint32_t> &out, const ReliefData *window = nullptr,
                  int samples = 0);

/// 画面の位置 (u, v) に見えている地形の点。何も無ければ false
bool pickRelief(const ReliefData &d, const ReliefSettings &r, const Camera3D &cam, int w, int h,
                double u, double v, Vec3 &hit);

/// 地形の上の位置 (x, z) → 複素平面での、範囲の中心からのずれ
void reliefToComplex(const ReliefData &d, double x, double z, double &dx, double &dy);

}  // namespace fsx
