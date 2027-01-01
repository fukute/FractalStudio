// 反復回数マップの計算と着色（macOS 版 Fractal/FormulaEngine.swift に対応）
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "fsx_types.h"

namespace fsx {

/// 行や画素を並列に処理する（macOS 版の DispatchQueue.concurrentPerform に相当）
void parallelFor(int n, const std::function<void(int)> &body);

/// 計算を始める前に呼ぶ（x86 の CPU だけで意味がある。ほかでは何もしない）。
/// Qt の中の AVX の命令がレジスタの上半分を使ったまま戻ってくることがあり、その状態で
/// ふつうの（SSE の）計算をすると CPU の都合で 2〜10 倍遅くなる。新しく作るスレッドにも
/// 引き継がれるので、計算の入口で片付けておく
void clearVectorState();
int  hardwareThreads();

/// 反復回数マップ（着色前）。値 < 0 は集合の内部。aux は収束判定時の偏角 (0..1)
struct IterationMap {
    int width = 0;
    int height = 0;
    std::vector<float> values;
    std::vector<float> aux;
    std::vector<float> feat;        // 軌道統計（着色方式用。不要なときは空）
    bool convergence = false;
    int  method = 0;
    int  digits = 0;
    int  ss = 1;                    // 1画素あたりの標本数（縦横それぞれ）
    std::vector<double> orbitKey{0.0};
    bool gpu = false;
    float lineScale = 1;            // 出力1画素あたりの格子セル数
    float gradK = 1;                // 隣との差に掛ける値。一部だけ細かく計算した地形で、全体と同じ色・陰影にするため

    bool valid() const { return width > 0 && height > 0 && values.size() == size_t(width) * size_t(height); }
};

/// 着色のときに絵全体から求める基準。一部だけを計算し直したときも、全体と同じ基準で塗るために取っておく
struct ColorNorm {
    bool valid = false;
    float lo = 0, hi = 1;
    std::vector<float> histogram;
};

/// 計算の中断を伝える
struct CancelToken {
    volatile int flag = 0;
    void cancel() { flag = 1; }
    bool cancelled() const { return flag != 0; }

    // 進み具合（書き出しのときだけ使う。report を入れなければ何もしない）
    std::function<void(double)> report;      // 0〜1。どのスレッドから呼ばれるか分からない
    /// ここからの仕事が、全体の何割から何割に当たるか
    void stage(double a, double b) {
        if (!report) return;
        from_ = a; to_ = b; done_ = 0;
        report(a);
    }
    /// いまの仕事 total 個のうち 1 個が終わった
    void step(int total) {
        if (!report) return;
        const int n = ++done_, unit = total / 100 + 1;
        if (n % unit == 0) report(from_ + (to_ - from_) * (n < total ? double(n) / total : 1.0));
    }

private:
    double from_ = 0, to_ = 1;
    std::atomic<int> done_{0};
};

/// コンパイル済みの数式（C コアの fc_formula を持つ）
class CompiledFormula {
public:
    static CompiledFormula *compile(const std::string &formula, const std::string &z0, std::string &err);
    ~CompiledFormula();
    void *raw() const { return ptr_; }
    bool perturbable() const { return perturbable_; }
    const std::string &key() const { return key_; }

private:
    CompiledFormula() = default;
    void *ptr_ = nullptr;
    bool perturbable_ = false;
    std::string key_;
};

/// 反復回数マップを計算する
bool compute(const CompiledFormula &f, const Settings2D &s, const Region2D &region, double baseScale,
             int width, int height, CancelToken *token, const ColorSettings *colors, IterationMap &out);

/// 平面表示用：n×n の細かさで計算する（結果の画像は width×height）
bool computeAA(const CompiledFormula &f, const Settings2D &s, const Region2D &region, double baseScale,
               int width, int height, CancelToken *token, const ColorSettings *colors, IterationMap &out);

/// 平滑化反復値 → グラデーション位置
float colorPosition(float v, float a, bool convergence, float density, float offset, ColorMapping mapping);

/// 着色（RGBX 32bit の並びを返す）。縮小・仕上げまで行う
/// outW / outH に実際の出力サイズが入る
std::vector<uint32_t> colorize(const IterationMap &map, const ColorSettings &c,
                               const std::vector<uint32_t> &packedLut, double phase,
                               int &outW, int &outH);

/// 着色だけ（縮小・ざらつき取り・仕上げをしない）。出力はマップと同じ大きさ。地形の色に使う
std::vector<uint32_t> colorizePacked(const IterationMap &map, const ColorSettings &c,
                                     const std::vector<uint32_t> &packedLut, double phase,
                                     ColorNorm *norm = nullptr);

/// 仕上げ：明るさ・コントラスト・彩度・ガンマをかけ、最後に階調の段差を散らす
void finish(std::vector<uint32_t> &px, int width, int height, const ColorSettings &c);

}  // namespace fsx
