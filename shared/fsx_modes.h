// 表示方式ごとの設定（macOS 版 Fractal/FractalTypes.swift の後半に対応）
//
// 高低差 3D・立体 3D・ブッダブロ・動画・自動生成の設定と、立体を見るカメラ。
// 列挙の「名前」は macOS 版の raw 値と同じ日本語のままにしてある（保存データの識別子）。
#pragma once
#include <cmath>
#include <string>
#include <vector>

#include "fsx_json.h"
#include "fsx_types.h"

namespace fsx {

// ------------------------------------------------------------ 表示方式
enum class Mode { Plane = 0, Relief, Space, Buddha };
const char *modeName(Mode m);
Mode modeFromName(const std::string &s, Mode fallback = Mode::Plane);
const std::vector<const char *> &modeNames();

// -------------------------------------------------------------- ベクトル
struct Vec3 {
    double x = 0, y = 0, z = 0;
    Vec3() = default;
    Vec3(double a, double b, double c) : x(a), y(b), z(c) {}
    Vec3 operator+(const Vec3 &o) const { return Vec3(x + o.x, y + o.y, z + o.z); }
    Vec3 operator-(const Vec3 &o) const { return Vec3(x - o.x, y - o.y, z - o.z); }
    Vec3 operator*(double k) const { return Vec3(x * k, y * k, z * k); }
    double dot(const Vec3 &o) const { return x * o.x + y * o.y + z * o.z; }
    Vec3 cross(const Vec3 &o) const { return Vec3(y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x); }
    double length() const { return std::sqrt(dot(*this)); }
    Vec3 unit() const { double l = length(); return l > 0 ? *this * (1 / l) : *this; }
};

/// 注視点を中心に回るカメラ
struct Camera3D {
    double tx = 0, ty = 0, tz = 0;
    double distance = 3, yaw = 0, pitch = 0, fov = 45;

    Camera3D() = default;
    Camera3D(double x, double y, double z, double d, double yw, double p, double f)
        : tx(x), ty(y), tz(z), distance(d), yaw(yw), pitch(p), fov(f) {}

    struct Basis { Vec3 pos, fwd, right, up; };

    Vec3 target() const { return Vec3(tx, ty, tz); }
    void setTarget(const Vec3 &v) { tx = v.x; ty = v.y; tz = v.z; }
    Vec3 position() const;
    Basis basis() const;
    /// 画面の位置（左上 0,0 〜 右下 1,1）の先を向いた、長さ 1 の向き
    Vec3 rayDirection(double u, double v, double aspect) const;
    /// 位置を変えずに、hit を回転の中心にする
    void retarget(const Vec3 &hit);
    /// 画面の (dx, dy) 割だけ平行に動かす。depth はその奥行きの点が指に付いてくる速さにする
    void pan(double dx, double dy, double aspectHW, double depth);

    bool operator==(const Camera3D &o) const {
        return tx == o.tx && ty == o.ty && tz == o.tz && distance == o.distance &&
               yaw == o.yaw && pitch == o.pitch && fov == o.fov;
    }
};

// ------------------------------------------------------------ ブッダブロ
struct BuddhaSettings {
    bool   nebula = true;            // 3 層（ネビュラブロ）か単層か
    int    maxR = 5000, maxG = 500, maxB = 50;
    int    minIter = 20;
    int    maxIter = 2000;
    bool   anti = false;             // 発散しない軌道を描く
    int    sampling = 0;             // 0 自動, 1 一様, 2 メトロポリス法
    double targetMillions = 60;
    double resolution = 1.0;
    // ---- 見た目（計算し直さずに変えられる）
    double exposure = 1.0;
    double gamma = 0.55;
    double blackPoint = 1.0;
    RGB    colorR = RGB::hex(0xFF4019);
    RGB    colorG = RGB::hex(0x33E64D);
    RGB    colorB = RGB::hex(0x2659FF);
    RGB    background = RGB::hex(0x000000);
    bool   useGradient = false;      // 単層をグラデーションで塗る
    bool   layerGradient = false;    // 3 層をグラデーションで塗る
    bool   gradientOn() const { return nebula ? layerGradient : useGradient; }
    void   setGradientOn(bool on) { (nebula ? layerGradient : useGradient) = on; }
    double animMillions = 6;         // 動画 1 コマあたりの標本数（百万）
};
const std::vector<const char *> &buddhaPresetNames();
void applyBuddhaPreset(int i, BuddhaSettings &s);

// ---------------------------------------------------------------- 高低差
enum class HeightMapping { Linear = 0, Log, Sqrt, Saturate, Potential, Distance };
const std::vector<const char *> &heightMappingNames();

struct ReliefSettings {
    double heightScale = 0.08;
    HeightMapping mapping = HeightMapping::Potential;
    double steepness = 2.2;
    bool   invert = false;
    double interior = 1.0;
    int    smoothing = 0;
    double despike = 0;              // 尖りの抑制（中央値）
    double maxSlope = 2;             // 傾斜の上限（0 = 制限なし）
    double topRound = 0;             // 頂上を丸める
    double shadeSoftness = 0;        // 陰影のやわらかさ
    int    wireframe = 0;
    bool   columns = false;
    int    columnSize = 4;
    int    terraces = 0;
    double detail = 1.0;             // 地形の細かさ（画面の画素数に対する倍率）
    double heightTint = 0;
    double lightAzimuth = 135;
    double lightElevation = 38;
    bool   shadows = true;
    double ao = 0.7;
    double specular = 0.5;
    double shininess = 40;
    double fog = 0.08;
    bool   water = false;
    double waterLevel = 0.1;
    bool   supersample = true;
    RGB    bgTop = RGB::hex(0x1C2436);
    RGB    bgBottom = RGB::hex(0x05070C);
    double columnGap = 0.35;
    double brightness = 1.5;         // 明るさ（1 でそのまま。暗い所ほど強く持ち上げる）
    double fill = 0.6;               // 環境光（日の当たらない面を照らす）
    bool   extend = true;            // まわりも描いて画面いっぱいにする
    bool   classic = false;          // beta1 の描き方（近づいても細かくしない）
    /// ひとつ前の版の描き方（見比べるためのもの。保存しない）。描き方を変えたら、分かれ目を入れ替える。
    /// いまは iOS ビルド 6 と同じ：奥の細い突起の高さを抑えていない
    bool   previous = false;
    std::vector<double> beforeClassic;   // beta1 に切り替える前の値と、切り替えた直後の値（戻すとき用。保存しない）
    /// 見えている所だけを細かく計算し直すか。柱・格子線は 1 マスの大きさに意味があるので、細かくしない
    bool refines() const { return !classic && !columns && wireframe <= 0; }
};
/// beta1 の描き方に切り替える・戻す。初期値のままの項目は、その版の初期値に合わせる
void setReliefClassic(ReliefSettings &r, bool on);
const std::vector<const char *> &reliefLookNames();
Camera3D reliefDefaultCamera();
const std::vector<const char *> &reliefStyleNames();
/// おすすめの設定をまとめて入れる
void applyReliefStyle(int i, ReliefSettings &r, Camera3D &cam, ColorSettings &col, GradientPalette &g);

// ---------------------------------------------------------------- 立体
enum class SpaceType { Mandelbulb = 0, QuaternionJulia, Mandelbox, Menger, Sierpinski, MandelbrotRelief, JuliaRelief };
/// 画面で選べる種類（先頭の 5 つ）
const std::vector<const char *> &spaceTypeNames();

struct Settings3D {
    SpaceType type = SpaceType::Mandelbulb;
    double power = 8;
    double boxScale = -1.5;
    double qx = -0.2, qy = 0.6, qz = 0.2, qw = 0.2;
    double reliefRe = -0.8, reliefIm = 0.156;
    double heightScale = 0.25;
    int    maxIter = 10;
    int    maxSteps = 220;
    double detail = 2.0;
    double colorDensity = 2.0;
    double colorOffset = 0.0;
    double lightAzimuth = 40;
    double lightElevation = 40;
    bool   lightFollowsCamera = true;
    double specular = 0.6;
    double ao = 0.8;
    bool   shadows = true;
    double fog = 0.15;
    int    antialias = 1;
    RGB    bgTop = RGB::hex(0x2A3550);
    RGB    bgBottom = RGB::hex(0x06080E);

    double boundRadius() const;
};
int      spaceDefaultIter(SpaceType t);
Camera3D spaceDefaultCamera(SpaceType t);

// ------------------------------------------------------------------ 動画
enum class ZoomDirection { Inward = 0, Outward, RoundTrip, Both };
const std::vector<const char *> &zoomDirectionNames();

struct AnimationSettings {
    double duration = 12;
    int    fps = 30;
    int    width = 1280, height = 720;
    bool   constantSpeed = true;
    bool   easing = false;
    double colorCycle = 0;
    int    antialias3D = 1;
    double quickZoomExponent = 6;
    ZoomDirection direction = ZoomDirection::Inward;
    double dynamics = 0.45;          // 緩急の強さ
    int    pulses = 3;               // 緩急の波の回数
    bool   draft = false;            // 縦横半分・1 画素 1 点
    bool   showPreview = true;
    double quality = 1;              // ビットレートの倍率
    bool   hevc = false;
    int    motionBlur = 1;           // 1 コマを何枚の時刻で描いて平均するか
};

/// 自動生成の設定
struct AutoZoomSettings {
    double depthExponent = 8;
    bool   randomFormula = true;
    bool   randomColor = true;
    bool   minibrotLanding = true;
    int    seed = 0;
    int    probeWidth = 64;
    double stepFactor = 2.6;
    bool   centered = false;
    bool   fitDuration = true;
    double decadesPerSecond = 0.25;
    bool   useNucleus = true;
    int    maxPeriod = 20000;
    double landingFill = 25;
    double iterPerPeriod = 20;
    bool   useContours = true;
};

// ---------------------------------------------------- JSON との変換
// base に読み込んだ元の JSON を渡すと、こちらが知らない項目がそのまま残る
Json rgbToJson(const RGB &c);
RGB  rgbFromJson(const Json &j, RGB fallback = RGB(0, 0, 0));
Json toJson(const BuddhaSettings &s, const Json &base = Json());
Json toJson(const ReliefSettings &s, const Json &base = Json());
Json toJson(const Settings3D &s, const Json &base = Json());
Json toJson(const Camera3D &c, const Json &base = Json());
Json toJson(const AnimationSettings &a, const Json &base = Json());
void fromJson(const Json &j, BuddhaSettings &s);
void fromJson(const Json &j, ReliefSettings &s);
void fromJson(const Json &j, Settings3D &s);
void fromJson(const Json &j, Camera3D &c);
void fromJson(const Json &j, AnimationSettings &a);

}  // namespace fsx
