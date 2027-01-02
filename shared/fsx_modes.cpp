#include "fsx_modes.h"

#include <algorithm>

namespace fsx {

static const double kPi = 3.14159265358979323846;

// ------------------------------------------------------------------ 名前
const std::vector<const char *> &modeNames() {
    static const std::vector<const char *> v = {"平面 2D", "高低差 3D", "立体 3D", "ブッダブロ"};
    return v;
}
const char *modeName(Mode m) { return modeNames()[size_t(m)]; }
Mode modeFromName(const std::string &s, Mode fallback) {
    for (size_t i = 0; i < modeNames().size(); i++)
        if (s == modeNames()[i]) return Mode(i);
    return fallback;
}

const std::vector<const char *> &heightMappingNames() {
    static const std::vector<const char *> v = {"線形", "対数", "平方根", "飽和（なだらか）",
                                                "ポテンシャル（Map 44 風）", "距離推定（境界が崖になる）"};
    return v;
}
const std::vector<const char *> &reliefStyleNames() {
    static const std::vector<const char *> v = {"Map 44 風（銀と赤・光沢）", "山岳地形", "なだらかな丘（尖りを抑える）",
                                                "高層ビル群（柱状）", "夜景（標準）"};
    return v;
}
const std::vector<const char *> &spaceTypeNames() {
    static const std::vector<const char *> v = {"マンデルバルブ（3Dマンデルブロ）", "四元数ジュリア集合（3Dジュリア）",
                                                "マンデルボックス", "メンガーのスポンジ", "シェルピンスキー四面体"};
    return v;
}
const std::vector<const char *> &zoomDirectionNames() {
    static const std::vector<const char *> v = {"ズームイン", "ズームアウト", "イン → アウト（往復）", "イン・アウトを2本"};
    return v;
}
const std::vector<const char *> &buddhaPresetNames() {
    static const std::vector<const char *> v = {"ネビュラブロ（3色・標準）", "ブッダブロ（単色）", "アンチブッダブロ",
                                                "炎の色（グラデーション）"};
    return v;
}

// ---------------------------------------------------------------- カメラ
Vec3 Camera3D::position() const {
    double cp = std::cos(pitch), sp = std::sin(pitch);
    return target() + Vec3(cp * std::sin(yaw), sp, cp * std::cos(yaw)) * distance;
}

Camera3D::Basis Camera3D::basis() const {
    Basis b;
    b.pos = position();
    b.fwd = (target() - b.pos).unit();
    b.right = b.fwd.cross(Vec3(0, 1, 0));
    if (b.right.length() < 1e-9) b.right = Vec3(1, 0, 0);
    b.right = b.right.unit();
    b.up = b.right.cross(b.fwd);
    return b;
}

Vec3 Camera3D::rayDirection(double u, double v, double aspect) const {
    Basis b = basis();
    double th = std::tan(fov * kPi / 360);
    return (b.fwd + b.right * ((2 * u - 1) * aspect * th) + b.up * ((1 - 2 * v) * th)).unit();
}

void Camera3D::retarget(const Vec3 &hit) {
    Vec3 d = position() - hit;
    Vec3 u = d.unit();
    setTarget(hit);
    distance = std::max(1e-6, d.length());
    pitch = std::asin(std::max(-1.0, std::min(1.0, u.y)));
    yaw = std::atan2(u.x, u.z);
}

void Camera3D::pan(double dx, double dy, double aspectHW, double depth) {
    Basis b = basis();
    double k = depth * std::tan(fov * kPi / 360) * 2;
    setTarget(target() - b.right * (dx * k / aspectHW) + b.up * (dy * k));
}

// ------------------------------------------------------------ ブッダブロ
void applyBuddhaPreset(int i, BuddhaSettings &s) {
    BuddhaSettings n;
    n.targetMillions = s.targetMillions;
    n.resolution = s.resolution;
    switch (i) {
    case 1:
        n.nebula = false; n.maxIter = 2000; n.minIter = 20;
        n.colorR = RGB::hex(0xFFFFFF);
        break;
    case 2:
        n.nebula = false; n.anti = true; n.maxIter = 500; n.minIter = 0;
        n.colorR = RGB::hex(0xE8F0FF); n.gamma = 0.6;
        break;
    case 3:
        n.nebula = false; n.maxIter = 1000; n.minIter = 10; n.useGradient = true; n.gamma = 0.5;
        break;
    default: break;
    }
    s = n;
}

// ---------------------------------------------------------------- 高低差
void setReliefClassic(ReliefSettings &r, bool on) {
    if (r.classic == on) return;
    r.classic = on;
    double *v[] = {&r.heightScale, &r.maxSlope, &r.detail, &r.fill, &r.brightness, &r.specular};
    static const double now[] = {0.08, 2, 1, 0.6, 1.5, 0.5}, beta1[] = {0.35, 0, 2, 0, 1, 0.35};
    auto same = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
    if (on) {
        r.beforeClassic.clear();
        for (int i = 0; i < 6; i++) {
            r.beforeClassic.push_back(*v[i]);
            if (same(*v[i], now[i])) *v[i] = beta1[i];
            r.beforeClassic.push_back(*v[i]);
        }
        return;
    }
    for (int i = 0; i < 6; i++) {
        if (r.beforeClassic.size() == 12) {          // 切り替えたあとに変えていない項目は、元の値に戻す
            if (same(*v[i], r.beforeClassic[size_t(i) * 2 + 1])) *v[i] = r.beforeClassic[size_t(i) * 2];
        } else if (same(*v[i], beta1[i])) {
            *v[i] = now[i];
        }
    }
    r.beforeClassic.clear();
}

const std::vector<const char *> &reliefLookNames() {
    static const std::vector<const char *> v = {"いまの版", "Prev.Ver"};
    return v;
}

Camera3D reliefDefaultCamera() { return Camera3D(0, 0, 0.05, 2.5, 0, 0.62, 45); }

void applyReliefStyle(int i, ReliefSettings &out, Camera3D &camOut, ColorSettings &col, GradientPalette &g) {
    ReliefSettings r;
    Camera3D cam = reliefDefaultCamera();
    col.method = ColorMethod::Smooth;
    switch (i) {
    case 0:
        r.mapping = HeightMapping::Potential;
        r.steepness = 2.2; r.maxSlope = 0; r.heightScale = 0.3; r.heightTint = 0.6;
        r.specular = 0.8; r.shininess = 60; r.fog = 0; r.ao = 0.6;
        r.lightAzimuth = -160; r.lightElevation = 40;
        r.fill = 0; r.brightness = 1;        // 背景の空が明るいので、足さなくてよい
        r.bgTop = RGB::hex(0xF2F2F2); r.bgBottom = RGB::hex(0xA8A8A8);
        cam = Camera3D(0, 0, 0.15, 2.2, 0, 0.85, 40);
        col.interior = RGB::hex(0xC8261C);
        g = GradientPalette::named("Map 44（銀と赤）");
        break;
    case 1:
        r.mapping = HeightMapping::Potential;
        r.steepness = 1.6; r.maxSlope = 0; r.heightScale = 0.45; r.heightTint = 1;
        r.specular = 0.1; r.fog = 0.25; r.water = true; r.waterLevel = 0.06;
        r.fill = 0; r.brightness = 1;        // 背景の空が明るいので、足さなくてよい
        r.bgTop = RGB::hex(0x6E9CD8); r.bgBottom = RGB::hex(0xDCE6F0);
        cam = Camera3D(0, 0, 0.1, 2.0, 0.3, 0.45, 45);
        col.interior = RGB::hex(0xF4F6FA);
        g = GradientPalette::named("地形（海から雪）");
        break;
    case 2:
        r.mapping = HeightMapping::Potential;
        r.steepness = 1.8; r.heightScale = 0.25; r.despike = 0.8; r.maxSlope = 1.2;
        r.topRound = 0.5; r.shadeSoftness = 0.5; r.heightTint = 1; r.specular = 0.3; r.fog = 0.1;
        r.fill = 0; r.brightness = 1;        // 背景の空が明るいので、足さなくてよい
        r.bgTop = RGB::hex(0xBFD3EA); r.bgBottom = RGB::hex(0xF1F1EE);
        cam = Camera3D(0, 0, 0.1, 2.2, 0.2, 0.7, 42);
        col.interior = RGB::hex(0x7A5A3A);
        g = GradientPalette::named("地形（海から雪）");
        break;
    case 3:
        r.mapping = HeightMapping::Log;
        r.columns = true; r.maxSlope = 0; r.columnSize = 6; r.columnGap = 0.35;
        r.heightScale = 0.45; r.specular = 0.5;
        cam = Camera3D(0, 0, 0, 2.4, 0.4, 0.75, 45);
        break;
    default: break;
    }
    setReliefClassic(r, out.classic);
    r.extend = out.extend;
    r.previous = out.previous;
    out = r;
    camOut = cam;
}

// ------------------------------------------------------------------ 立体
double Settings3D::boundRadius() const {
    switch (type) {
    case SpaceType::Mandelbulb: return 1.35;
    case SpaceType::QuaternionJulia: return 2.0;
    case SpaceType::Mandelbox: {
        double s = std::fabs(boxScale);
        if (s <= 1.05) return 12;
        return std::min(14.0, std::max(2.5, 2 * (s + 1) / (s - 1)));
    }
    case SpaceType::Menger: return 1.8;
    case SpaceType::Sierpinski: return 1.9;
    default: return 100;
    }
}

int spaceDefaultIter(SpaceType t) {
    switch (t) {
    case SpaceType::Mandelbulb: return 10;
    case SpaceType::QuaternionJulia: return 12;
    case SpaceType::Mandelbox: return 14;
    case SpaceType::Menger: return 6;
    case SpaceType::Sierpinski: return 14;
    default: return 150;
    }
}

Camera3D spaceDefaultCamera(SpaceType t) {
    switch (t) {
    case SpaceType::Mandelbulb: return Camera3D(0, 0, 0, 2.8, 0.6, 0.35, 40);
    case SpaceType::QuaternionJulia: return Camera3D(0, 0, 0, 3.2, 0.5, 0.3, 40);
    case SpaceType::Mandelbox: return Camera3D(0, 0, 0, 7, 0.6, 0.4, 45);
    case SpaceType::Menger: return Camera3D(0, 0, 0, 3.6, 0.7, 0.45, 40);
    case SpaceType::Sierpinski: return Camera3D(0, 0, 0, 3.8, 0.3, 0.35, 40);
    case SpaceType::MandelbrotRelief: return Camera3D(-0.6, 0, 0, 3.0, 0.0, 0.7, 45);
    default: return Camera3D(0, 0, 0, 2.8, 0.3, 0.75, 45);
    }
}

// ------------------------------------------------------------ JSON との変換
Json rgbToJson(const RGB &c) {
    Json j = Json::object();
    j.set("r", Json(double(c.r)));
    j.set("g", Json(double(c.g)));
    j.set("b", Json(double(c.b)));
    return j;
}

RGB rgbFromJson(const Json &j, RGB fallback) {
    if (!j.isObject()) return fallback;
    return RGB(float(j["r"].num(fallback.r)), float(j["g"].num(fallback.g)), float(j["b"].num(fallback.b)));
}

namespace {

// 項目の並びは each() に 1 回だけ書き、読み書きの両方で使う（片方だけ直し忘れるのを防ぐ）
struct Writer {
    Json &j;
    void operator()(const char *k, bool &v) { j.set(k, Json(v)); }
    void operator()(const char *k, int &v) { j.set(k, Json(v)); }
    void operator()(const char *k, double &v) { j.set(k, Json(v)); }
    void operator()(const char *k, RGB &v) { j.set(k, rgbToJson(v)); }
    template <class E> void number(const char *k, E &v, int) { j.set(k, Json(int(v))); }
    template <class E> void named(const char *k, E &v, const std::vector<const char *> &names) {
        j.set(k, Json(names[size_t(v)]));
    }
};
struct Reader {
    const Json &j;
    void operator()(const char *k, bool &v) { v = j[k].boolean(v); }
    void operator()(const char *k, int &v) { v = j[k].integer(v); }
    void operator()(const char *k, double &v) { v = j[k].num(v); }
    void operator()(const char *k, RGB &v) { v = rgbFromJson(j[k], v); }
    template <class E> void number(const char *k, E &v, int n) {
        int i = j[k].integer(int(v));
        if (i >= 0 && i < n) v = E(i);
    }
    template <class E> void named(const char *k, E &v, const std::vector<const char *> &names) {
        std::string s = j[k].str();
        for (size_t i = 0; i < names.size(); i++)
            if (s == names[i]) v = E(i);
    }
};

template <class V> void each(BuddhaSettings &s, V &v) {
    v("nebula", s.nebula); v("maxR", s.maxR); v("maxG", s.maxG); v("maxB", s.maxB);
    v("minIter", s.minIter); v("maxIter", s.maxIter); v("anti", s.anti); v("sampling", s.sampling);
    v("targetMillions", s.targetMillions); v("resolution", s.resolution);
    v("exposure", s.exposure); v("gamma", s.gamma); v("blackPoint", s.blackPoint);
    v("colorR", s.colorR); v("colorG", s.colorG); v("colorB", s.colorB); v("background", s.background);
    v("useGradient", s.useGradient); v("layerGradient", s.layerGradient); v("animMillions", s.animMillions);
}

template <class V> void each(ReliefSettings &s, V &v) {
    v("heightScale", s.heightScale);
    v.named("mapping", s.mapping, heightMappingNames());
    v("steepness", s.steepness); v("invert", s.invert); v("interior", s.interior);
    v("smoothing", s.smoothing); v("despike", s.despike); v("maxSlope", s.maxSlope);
    v("topRound", s.topRound); v("shadeSoftness", s.shadeSoftness); v("wireframe", s.wireframe);
    v("columns", s.columns); v("columnSize", s.columnSize); v("terraces", s.terraces);
    v("detail", s.detail); v("heightTint", s.heightTint);
    v("lightAzimuth", s.lightAzimuth); v("lightElevation", s.lightElevation); v("shadows", s.shadows);
    v("ao", s.ao); v("specular", s.specular); v("shininess", s.shininess); v("fog", s.fog);
    v("water", s.water); v("waterLevel", s.waterLevel); v("supersample", s.supersample);
    v("bgTop", s.bgTop); v("bgBottom", s.bgBottom); v("columnGap", s.columnGap);
    v("classic", s.classic); v("extend", s.extend);
    v("fill", s.fill); v("brightness", s.brightness);
}

template <class V> void each(Settings3D &s, V &v) {
    v.number("type", s.type, 7);
    v("power", s.power); v("boxScale", s.boxScale);
    v("qx", s.qx); v("qy", s.qy); v("qz", s.qz); v("qw", s.qw);
    v("reliefRe", s.reliefRe); v("reliefIm", s.reliefIm); v("heightScale", s.heightScale);
    v("maxIter", s.maxIter); v("maxSteps", s.maxSteps); v("detail", s.detail);
    v("colorDensity", s.colorDensity); v("colorOffset", s.colorOffset);
    v("lightAzimuth", s.lightAzimuth); v("lightElevation", s.lightElevation);
    v("lightFollowsCamera", s.lightFollowsCamera);
    v("specular", s.specular); v("ao", s.ao); v("shadows", s.shadows); v("fog", s.fog);
    v("antialias", s.antialias); v("bgTop", s.bgTop); v("bgBottom", s.bgBottom);
}

template <class V> void each(Camera3D &c, V &v) {
    v("tx", c.tx); v("ty", c.ty); v("tz", c.tz);
    v("distance", c.distance); v("yaw", c.yaw); v("pitch", c.pitch); v("fov", c.fov);
}

template <class V> void each(AnimationSettings &a, V &v) {
    v("duration", a.duration); v("fps", a.fps); v("width", a.width); v("height", a.height);
    v("constantSpeed", a.constantSpeed); v("easing", a.easing); v("colorCycle", a.colorCycle);
    v("antialias3D", a.antialias3D); v("quickZoomExponent", a.quickZoomExponent);
    v.named("direction", a.direction, zoomDirectionNames());
    v("dynamics", a.dynamics); v("pulses", a.pulses); v("draft", a.draft);
    v("showPreview", a.showPreview); v("quality", a.quality); v("hevc", a.hevc);
    v("motionBlur", a.motionBlur);
}

template <class S> Json write(S s, const Json &base) {
    Json j = base.isObject() ? base : Json::object();
    Writer w{j};
    each(s, w);
    return j;
}
template <class S> void read(const Json &j, S &s) {
    if (!j.isObject()) return;
    Reader r{j};
    each(s, r);
}

}  // namespace

Json toJson(const BuddhaSettings &s, const Json &b) { return write(s, b); }
Json toJson(const ReliefSettings &s, const Json &b) { return write(s, b); }
Json toJson(const Settings3D &s, const Json &b) { return write(s, b); }
Json toJson(const Camera3D &c, const Json &b) { return write(c, b); }
Json toJson(const AnimationSettings &a, const Json &b) { return write(a, b); }
void fromJson(const Json &j, BuddhaSettings &s) { read(j, s); }
void fromJson(const Json &j, ReliefSettings &s) {
    s.fill = 0;                 // 前に保存したものには無い項目。保存したときの明るさのままにする
    s.brightness = 1;
    read(j, s);
}
void fromJson(const Json &j, Settings3D &s) { read(j, s); }
void fromJson(const Json &j, Camera3D &c) { read(j, c); }
void fromJson(const Json &j, AnimationSettings &a) { read(j, a); }

}  // namespace fsx
