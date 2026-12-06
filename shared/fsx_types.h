// 2D フラクタルの設定（macOS 版 Fractal/FractalTypes.swift に対応）
//
// 列挙の「名前」は macOS 版の enum raw 値と同じ日本語のままにしてある。
// 保存データの識別子として使われるので、英語表示は表示の瞬間に T() で訳す。
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "fsx_color.h"

namespace fsx {

// --------------------------------------------------------------- 精度
enum class Precision { Auto = 0, Double = 1, DoubleDouble = 2, Perturbation = 3 };
const char *precisionName(Precision p);
const char *methodName(int m);   // C コアが返した計算方式の番号 → 名前

// --------------------------------------------------- 色の割り当て方
enum class ColorMapping { Linear = 0, Sqrt = 1, Log = 2 };
const char *colorMappingName(ColorMapping m);

// --------------------------------------------------------- 着色方式
enum class ColorMethod {
    Smooth = 0, Banded, Histogram, Distance, Slope,
    PointTrap, Stalks, RingTrap, GaussianTrap,
    Stripe, Tia, Curvature, ExpSmooth,
    Binary, FieldLines, OrbitLength,
    StainedGlass, Flowers, Spheres
};
const char *colorMethodName(ColorMethod m);
const char *colorMethodHelp(ColorMethod m);
int  colorMethodOrbitStat(ColorMethod m);   // C コアに渡す軌道統計の番号
bool colorMethodIsPattern(ColorMethod m);
bool colorMethodUsesTrap(ColorMethod m);
bool colorMethodCanColorInterior(ColorMethod m);
int  colorMethodCount();

// ------------------------------------------------- 数式フラクタルの設定
struct Settings2D {
    std::string formula = "z^2 + c";
    std::string z0 = "0";
    bool   julia = false;
    double cRe = -0.8;
    double cIm = 0.156;
    bool   convergence = false;
    double bailout = 1000;
    double epsilon = 1e-10;
    int    maxIter = 500;
    bool   autoIter = true;
    Precision precision = Precision::Auto;
    int    supersample = 2;
    bool   periodicity = true;

    /// 拡大率に応じた実際の反復回数
    int effectiveIter(double scale, double baseScale) const;
};

// ------------------------------------------------------------ 着色の設定
struct ColorSettings {
    double density = 0.6;
    double offset = 0.0;
    ColorMapping mapping = ColorMapping::Log;
    double hillshade = 0.6;
    int    contours = 0;
    double exposure = 0;
    double contrast = 0;
    double saturation = 0;
    double gamma = 1;
    bool   dither = true;
    double specular = 0.35;
    double shininess = 30;
    double contourStrength = 0.5;
    double grain = 0.7;
    RGB    interior = RGB(0, 0, 0);
    ColorMethod method = ColorMethod::Smooth;
    double trapX = 0;
    double trapY = 0;
    double trapRadius = 0.5;
    double stripeDensity = 5;
    int    patternCells = 1;
    int    petals = 6;
    double patternLine = 1.0;
    double patternSize = 0.9;
    bool   interiorByMethod = true;
    double slopeStrength = 1.0;
    double slopeAngle = 135;

    /// 反復計算をやり直す必要がある設定（軌道統計に関わるもの）
    std::vector<double> orbitKey() const;
};

// -------------------------------------------- 複素平面上の表示領域
struct Region2D {
    std::string cx = "-0.6";
    std::string cy = "0";
    double scale = 3.6;

    Region2D() = default;
    Region2D(std::string x, std::string y, double s) : cx(std::move(x)), cy(std::move(y)), scale(s) {}
    Region2D(double x, double y, double s);

    double cxDouble() const;
    double cyDouble() const;
    /// 中心座標の表示・計算に必要な桁数
    int digits() const;
};

// --------------------------------------------------------- 数式プリセット
struct FormulaPreset {
    const char *name;
    const char *formula;
    const char *z0;
    bool   julia;
    double cRe, cIm;
    bool   convergence;
    double bailout;
    double cx, cy, scale;
    int    maxIter;
};
const std::vector<FormulaPreset> &formulaPresets();

}  // namespace fsx
