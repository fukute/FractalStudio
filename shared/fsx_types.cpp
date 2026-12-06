#include "fsx_types.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace fsx {

// --------------------------------------------------------------- 精度
const char *precisionName(Precision p) {
    switch (p) {
        case Precision::Auto:         return "自動（拡大率に応じて切替）";
        case Precision::Double:       return "倍精度（高速・約10¹³倍まで）";
        case Precision::DoubleDouble: return "4倍精度（約10²⁸倍まで）";
        case Precision::Perturbation: return "摂動法＋多倍長（約10³⁰⁰倍まで）";
    }
    return "";
}

const char *methodName(int m) {
    switch (m) {
        case 1:  return "倍精度";
        case 2:  return "4倍精度";
        case 3:  return "摂動法";
        default: return "-";
    }
}

// --------------------------------------------------- 色の割り当て方
const char *colorMappingName(ColorMapping m) {
    switch (m) {
        case ColorMapping::Linear: return "線形";
        case ColorMapping::Sqrt:   return "平方根";
        case ColorMapping::Log:    return "対数";
    }
    return "";
}

// --------------------------------------------------------- 着色方式
const char *colorMethodName(ColorMethod m) {
    switch (m) {
        case ColorMethod::Smooth:       return "平滑化反復回数（標準）";
        case ColorMethod::Banded:       return "反復回数の帯（等高線）";
        case ColorMethod::Histogram:    return "ヒストグラム均等化";
        case ColorMethod::Distance:     return "距離推定（境界線を強調）";
        case ColorMethod::Slope:        return "スロープ（陰影で立体感）";
        case ColorMethod::PointTrap:    return "オービットトラップ：点";
        case ColorMethod::Stalks:       return "ピックオーバーの茎（十字トラップ）";
        case ColorMethod::RingTrap:     return "オービットトラップ：円環";
        case ColorMethod::GaussianTrap: return "ガウス整数トラップ";
        case ColorMethod::Stripe:       return "ストライプ平均";
        case ColorMethod::Tia:          return "三角不等式平均 (TIA)";
        case ColorMethod::Curvature:    return "曲率平均";
        case ColorMethod::ExpSmooth:    return "指数平滑化";
        case ColorMethod::Binary:       return "二値分解";
        case ColorMethod::FieldLines:   return "外角（フィールドライン）";
        case ColorMethod::OrbitLength:  return "軌道の総移動距離";
        case ColorMethod::StainedGlass: return "模様：ステンドグラス（黒い縁取り）";
        case ColorMethod::Flowers:      return "模様：花";
        case ColorMethod::Spheres:      return "模様：球（ビーズ）";
    }
    return "";
}

const char *colorMethodHelp(ColorMethod m) {
    switch (m) {
        case ColorMethod::Smooth:       return "脱出までの反復回数を連続値にして色を付けます。";
        case ColorMethod::Banded:       return "反復回数を整数のまま使い、等高線のような帯にします。";
        case ColorMethod::Histogram:    return "画面内の反復回数の分布を均等にして、色が偏らないようにします。";
        case ColorMethod::Distance:     return "境界までの距離を推定し、細い糸状の部分を浮かび上がらせます。";
        case ColorMethod::Slope:        return "反復回数を高さとみなして光を当て、浮き彫りのような陰影を付けます。";
        case ColorMethod::PointTrap:    return "軌道がトラップの点にどれだけ近づいたかで色を付けます。内部も着色されます。";
        case ColorMethod::Stalks:       return "軌道が縦横の線に近づく度合い。茎や触手のような模様が出ます。";
        case ColorMethod::RingTrap:     return "軌道と円との最短距離で着色します。";
        case ColorMethod::GaussianTrap: return "軌道と最も近い格子点（ガウス整数）との距離で着色します。";
        case ColorMethod::Stripe:       return "偏角の正弦の平均。流れるような縞模様（Härkönen, 2007）。脱出半径を大きく（1e4 以上）すると滑らかです。";
        case ColorMethod::Tia:          return "三角不等式平均（Kerry Mitchell）。炎のような模様が外側に広がります。";
        case ColorMethod::Curvature:    return "軌道の曲がり具合の平均（Damien M. Jones）。";
        case ColorMethod::ExpSmooth:    return "exp(-|z|) の総和。発散・収束の両方の式で滑らかな色になります。";
        case ColorMethod::Binary:       return "脱出時の z の虚部の符号で色を分けます。外角の2進数の桁が見えます。";
        case ColorMethod::FieldLines:   return "脱出時の z の偏角で着色し、電気力線のような放射状の線を描きます。";
        case ColorMethod::OrbitLength:  return "軌道が動いた距離の合計で着色します。内部も着色できます。";
        case ColorMethod::StainedGlass: return "反復回数の帯と脱出時の偏角でできるマス目を1枚ずつ別の色で塗り、黒い線で縁取ります。マス目が画素より細かい所は通常の色になります。";
        case ColorMethod::Flowers:      return "マス目の1つ1つに花を描きます。花は渦に沿って並び、境界に近づくほど小さくなります。";
        case ColorMethod::Spheres:      return "マス目の1つ1つに、光の当たった球を描きます。";
    }
    return "";
}

int colorMethodOrbitStat(ColorMethod m) {
    switch (m) {
        case ColorMethod::PointTrap:    return 1;
        case ColorMethod::Stalks:       return 2;
        case ColorMethod::RingTrap:     return 3;
        case ColorMethod::GaussianTrap: return 4;
        case ColorMethod::Stripe:       return 5;
        case ColorMethod::Tia:          return 6;
        case ColorMethod::Curvature:    return 7;
        case ColorMethod::ExpSmooth:    return 8;
        case ColorMethod::Binary:       return 9;
        case ColorMethod::FieldLines:
        case ColorMethod::StainedGlass:
        case ColorMethod::Flowers:
        case ColorMethod::Spheres:      return 10;
        case ColorMethod::OrbitLength:  return 11;
        default:                        return 0;
    }
}

bool colorMethodIsPattern(ColorMethod m) {
    return m == ColorMethod::StainedGlass || m == ColorMethod::Flowers || m == ColorMethod::Spheres;
}

bool colorMethodUsesTrap(ColorMethod m) {
    return m == ColorMethod::PointTrap || m == ColorMethod::Stalks || m == ColorMethod::RingTrap;
}

bool colorMethodCanColorInterior(ColorMethod m) {
    switch (m) {
        case ColorMethod::PointTrap:
        case ColorMethod::Stalks:
        case ColorMethod::RingTrap:
        case ColorMethod::GaussianTrap:
        case ColorMethod::ExpSmooth:
        case ColorMethod::OrbitLength:
        case ColorMethod::Stripe:
        case ColorMethod::Tia:
        case ColorMethod::Curvature:    return true;
        default:                        return false;
    }
}

int colorMethodCount() { return int(ColorMethod::Spheres) + 1; }

// ------------------------------------------------- 数式フラクタルの設定
int Settings2D::effectiveIter(double scale, double baseScale) const {
    if (!autoIter) return maxIter;
    double mag = baseScale / (scale < 1e-300 ? 1e-300 : scale);
    if (mag < 1) mag = 1;
    double k = 1 + 0.45 * std::max(0.0, std::log10(mag));
    double v = double(maxIter) * k;
    if (v > 2000000.0) v = 2000000.0;
    return int(v);
}

// ------------------------------------------------------------ 着色の設定
std::vector<double> ColorSettings::orbitKey() const {
    std::vector<double> k{double(colorMethodOrbitStat(method))};
    if (colorMethodUsesTrap(method)) { k.push_back(trapX); k.push_back(trapY); k.push_back(trapRadius); }
    if (method == ColorMethod::Stripe) k.push_back(stripeDensity);
    return k;
}

// -------------------------------------------- 複素平面上の表示領域
/// 元の値に戻る範囲でいちばん短い書き方にする（-0.6 を -0.59999999999999998 と書かない）
static std::string shortestDouble(double x) {
    char b[64];
    for (int p = 1; p <= 17; p++) {
        std::snprintf(b, sizeof b, "%.*g", p, x);
        if (std::strtod(b, nullptr) == x) return b;
    }
    std::snprintf(b, sizeof b, "%.17g", x);
    return b;
}

Region2D::Region2D(double x, double y, double s) : scale(s) {
    cx = shortestDouble(x);
    cy = shortestDouble(y);
}

double Region2D::cxDouble() const { return std::strtod(cx.c_str(), nullptr); }
double Region2D::cyDouble() const { return std::strtod(cy.c_str(), nullptr); }

int Region2D::digits() const {
    double s = scale < 1e-300 ? 1e-300 : scale;
    int d = int(-std::log10(s)) + 24;
    return d < 24 ? 24 : d;
}

// --------------------------------------------------------- 数式プリセット
const std::vector<FormulaPreset> &formulaPresets() {
    static const std::vector<FormulaPreset> p = {
        {"マンデルブロ集合",          "z^2 + c",                      "0",   false,  0,      0,     false, 1000,  -0.6,  0,    3.6, 500},
        {"ジュリア集合",              "z^2 + c",                      "0",   true,  -0.8,    0.156, false, 1000,   0,    0,    3.6, 500},
        {"バーニングシップ",          "fold(z)^2 + conj(c)",          "0",   false,  0,      0,     false, 1000,  -0.45, 0.5,  3.6, 500},
        {"トリコーン（マンデルバー）", "conj(z)^2 + c",                "0",   false,  0,      0,     false, 1000,  -0.3,  0,    4.0, 500},
        {"マルチブロ 3次",            "z^3 + c",                      "0",   false,  0,      0,     false, 1000,   0,    0,    3.2, 500},
        {"マルチブロ 5次",            "z^5 + c",                      "0",   false,  0,      0,     false, 1000,   0,    0,    3.0, 500},
        {"ケルティック",              "fold(re(z^2)) + i*im(z^2) + c", "0",  false,  0,      0,     false, 1000,  -0.5,  0,    3.6, 500},
        {"フェニックス",              "z^2 + c - 0.5*zp",             "0",   true,   0.5667, 0,     false, 1000,   0,    0,    3.2, 500},
        {"ニュートン法 (z³−1)",       "z - (z^3 - 1)/(3z^2)",         "0",   true,   0,      0,     true,  1e10,   0,    0,    3.2,  80},
        {"ノヴァ",                    "z - (z^3 - 1)/(3z^2) + c",     "1",   false,  0,      0,     true,  1e10,  -0.4,  0,    3.0, 120},
        {"ロジスティック (λ)",        "c*z*(1 - z)",                  "0.5", false,  0,      0,     false,  100,   1,    0,    6.0, 400},
        {"マグネット I",              "((z^2 + c - 1)/(2z + c - 2))^2", "0", false,  0,      0,     false,  100,   1.5,  0,    6.0, 300},
        {"正弦フラクタル sin(z)·c",   "sin(z)*c",                     "c",   false,  0,      0,     false,   50,   0,    0,    8.0, 200},
        {"指数 exp(z)+c",             "exp(z) + c",                   "0",   false,  0,      0,     false,   50,  -1.5,  0,    6.0, 200},
        {"z² + c/z（ジュリア型）",    "z^2 + c/z",                    "0",   true,  -0.06,   0,     false,  100,   0,    0,    3.2, 300},
    };
    return p;
}

}  // namespace fsx
