// 連続ズーム（macOS 版 Fractal/AutoZoom.swift・NucleusSearch.swift と、
// FractalModel.swift のキーフレームの部分に対応）
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "fsx_modes.h"
#include "fsx_render.h"

namespace fsx {

/// 多倍長 10 進文字列の計算
std::string bigOffset(const std::string &v, double delta, int digits);
std::string bigLerp(const std::string &a, const std::string &b, double w, int digits);
double bigDiff(const std::string &a, const std::string &b);

/// 乱数。macOS 版と同じ種から同じ並びが出る（Swift の Double.random などと同じ取り出し方）
class ZoomRNG {
public:
    /// 種が 0 以下なら毎回ちがう並びになる
    explicit ZoomRNG(int seed);
    uint64_t next();
    double halfOpen(double a, double b);   // a..<b
    double closed(double a, double b);     // a...b
    int    integer(int a, int b);          // a...b
    bool   boolean();

private:
    uint64_t upTo(uint64_t bound);
    uint64_t state_;
};

// ------------------------------------------------------------ キーフレーム
Region2D interpolate(const Region2D &a, const Region2D &b, double u);
Camera3D interpolate(const Camera3D &a, const Camera3D &b, double u);
std::vector<double> keyWeights(const std::vector<Region2D> &k, bool constantSpeed);
std::vector<double> keyWeights(const std::vector<Camera3D> &k, bool constantSpeed);
/// 全体の時刻 t（0〜1）が、何番目の区間のどこかを返す
void locateKey(double t, const std::vector<double> &weights, int &segment, double &u);

/// 0〜1 の時間を、ゆっくり始まって波のように揺れる進み方に変える
double zoomWarp(double t, double dynamics, int pulses);
/// 書き出すコマ（コマの間も可）が、経路の上のどこか
double zoomTimeline(double frame, int total, ZoomDirection dir, int pass, double dynamics, int pulses);

// ---------------------------------------------------------------- 核探し
/// 核 = ミニマンデルブロの中心
struct Nucleus {
    std::string cx, cy;
    int period = 0;
    double sizeLog10 = 0;       // ミニ集合の大きさ（全体を 1 としたとき）の常用対数
    /// ミニ集合が画面の 1/K の幅に見える表示範囲
    double scale(double K = 10) const;
};
/// 式が z^d + c の形なら d（2〜8）。核探しはこの形のときだけ使える。違えば 0
int nucleusPower(const Settings2D &s);
/// 中心 (cx, cy)・半径 radius の正方形の中にある、いちばん周期の小さい核
bool findNucleus(const std::string &cx, const std::string &cy, double radius, int power, int maxPeriod,
                 CancelToken *token, Nucleus &out);
/// 核から核へ乗り継いで、10^depth 倍まで降りていく
std::vector<Nucleus> nucleusChain(int power, const Region2D &start, const Region2D &seed, double depth, int maxPeriod,
                                  ZoomRNG &rng, CancelToken *token,
                                  const std::function<void(double, const std::string &)> &progress);

// ---------------------------------------------------------------- 自動生成
/// 集合の内部に落ちないように、模様の細かい所へ寄っていく経路。先頭が全体、最後が最深部
std::vector<Region2D> findZoomPath(const CompiledFormula &f, const Settings2D &s, const Region2D &start, double baseScale,
                                   double aspect, int videoWidth, const AutoZoomSettings &o, ZoomRNG &rng,
                                   CancelToken *token, const std::function<void(double)> &progress);

struct AutoZoomResult {
    bool ok = false;
    std::string message;             // 結果の説明（訳したもの）
    Settings2D settings;
    ColorSettings colors;
    GradientPalette gradient;
    Region2D start;
    std::vector<Region2D> path;
    double colorCycle = 0;
    double duration = 0;             // 0 なら変えない
};
/// 式・配色・拡大先をまとめて決める。時間がかかるので別スレッドで呼ぶ
AutoZoomResult autoZoom(const Settings2D &current, const ColorSettings &colors, const GradientPalette &gradient,
                        const Region2D &base, int videoWidth, int videoHeight, const AutoZoomSettings &o,
                        CancelToken *token, const std::function<void(double, const std::string &)> &progress);

/// 秒数を「1分20秒」のような文字にする
std::string timeText(double sec);

}  // namespace fsx
