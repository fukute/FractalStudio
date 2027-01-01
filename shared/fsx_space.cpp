#include "fsx_space.h"

#include <algorithm>
#include <cmath>

namespace fsx {

static const double kPi = 3.14159265358979323846;

SpaceParams makeSpaceParams(const Settings3D &s, const Camera3D &cam, int w, int h, int aa) {
    SpaceParams p = {};
    auto put = [](float *o, const Vec3 &v, double w4) {
        o[0] = float(v.x); o[1] = float(v.y); o[2] = float(v.z); o[3] = float(w4);
    };
    auto put4 = [](float *o, double a, double b, double c, double d) {
        o[0] = float(a); o[1] = float(b); o[2] = float(c); o[3] = float(d);
    };
    Camera3D::Basis b = cam.basis();
    put(p.camPos, b.pos, 0);
    put(p.camFwd, b.fwd, 0);
    put(p.camRight, b.right, 0);
    put(p.camUp, b.up, std::tan(cam.fov * kPi / 360));
    put4(p.julia, s.qx, s.qy, s.qz, s.qw);
    const double az = s.lightAzimuth * kPi / 180, el = s.lightElevation * kPi / 180;
    const double lx = std::cos(el) * std::sin(az), ly = std::sin(el), lz = std::cos(el) * std::cos(az);
    Vec3 L = s.lightFollowsCamera ? b.right * lx + b.up * ly - b.fwd * lz : Vec3(lx, ly, lz);
    put(p.light, L.unit(), s.specular);
    RGB top = s.bgTop.linear(), bot = s.bgBottom.linear();
    put4(p.bgTop, top.r, top.g, top.b, 1);
    put4(p.bgBottom, bot.r, bot.g, bot.b, 1);
    put4(p.misc, s.power, s.boxScale, s.heightScale, s.colorDensity);
    put4(p.misc2, s.colorOffset, s.ao, s.shadows ? 1 : 0, s.fog);
    put4(p.misc3, s.detail, std::max(cam.distance * 30, 20.0), s.boundRadius(), cam.distance);
    p.ints[0] = int(s.type);
    p.ints[1] = std::max(1, s.maxIter);
    p.ints[2] = std::max(1, s.maxSteps);
    p.size[0] = w;
    p.size[1] = h;
    p.size[2] = std::max(1, aa);
    return p;
}

std::vector<float> spaceGradient(const GradientPalette &g) {
    std::vector<float> o;
    o.reserve(1024);
    for (const RGB &c : g.lut(256)) {
        RGB l = c.linear();
        o.push_back(l.r); o.push_back(l.g); o.push_back(l.b); o.push_back(1.f);
    }
    return o;
}

// ======================================================================
//  space3d.glsl を C++ として通すための、小さなベクトルの型
// ======================================================================
namespace glsl {

struct vec3 {
    float x, y, z;
    vec3() : x(0), y(0), z(0) {}
    explicit vec3(float v) : x(v), y(v), z(v) {}
    vec3(float a, float b, float c) : x(a), y(b), z(c) {}
};
struct vec4 {
    float x, y, z, w;
    vec4() : x(0), y(0), z(0), w(0) {}
    vec4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
};
struct ivec4 { int x, y, z, w; };

static inline vec3 operator+(vec3 a, vec3 b) { return vec3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline vec3 operator-(vec3 a, vec3 b) { return vec3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline vec3 operator*(vec3 a, vec3 b) { return vec3(a.x * b.x, a.y * b.y, a.z * b.z); }
static inline vec3 operator*(vec3 a, float k) { return vec3(a.x * k, a.y * k, a.z * k); }
static inline vec3 operator/(vec3 a, float k) { return vec3(a.x / k, a.y / k, a.z / k); }

static inline float min(float a, float b) { return a < b ? a : b; }
static inline float max(float a, float b) { return a > b ? a : b; }
static inline int   max(int a, int b) { return a > b ? a : b; }
static inline float clamp(float x, float a, float b) { return min(max(x, a), b); }
static inline float mix(float a, float b, float t) { return a + (b - a) * t; }
static inline float abs(float x) { return std::fabs(x); }
static inline float floor(float x) { return std::floor(x); }
static inline float sqrt(float x) { return std::sqrt(x); }
static inline float pow(float x, float y) { return std::pow(x, y); }
static inline float exp(float x) { return std::exp(x); }
static inline float log(float x) { return std::log(x); }
static inline float sin(float x) { return std::sin(x); }
static inline float cos(float x) { return std::cos(x); }
static inline float acos(float x) { return std::acos(x); }
static inline vec3 abs(vec3 a) { return vec3(std::fabs(a.x), std::fabs(a.y), std::fabs(a.z)); }
static inline vec3 max(vec3 a, vec3 b) { return vec3(max(a.x, b.x), max(a.y, b.y), max(a.z, b.z)); }
static inline vec3 clamp(vec3 v, vec3 a, vec3 b) { return vec3(clamp(v.x, a.x, b.x), clamp(v.y, a.y, b.y), clamp(v.z, a.z, b.z)); }
static inline vec3 mix(vec3 a, vec3 b, float t) { return a + (b - a) * t; }
static inline float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline float dot(vec4 a, vec4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
static inline float length(vec3 a) { return std::sqrt(dot(a, a)); }
static inline vec3 normalize(vec3 a) { return a * (1.f / length(a)); }

/// 画面 1 枚分の値を持ち、シェーダの関数をそのまま呼べるようにしたもの
struct Shader {
    vec4 uCamPos, uCamFwd, uCamRight, uCamUp, uJulia, uLight, uBgTop, uBgBottom, uMisc, uMisc2, uMisc3;
    ivec4 uInt, uSize;
    const float *grad = nullptr;
    vec3 gradAt(int i) const { return vec3(grad[4 * i], grad[4 * i + 1], grad[4 * i + 2]); }

#define OUT(T) T &
#define ATAN2(y, x) std::atan2(y, x)
#include "space3d.glsl"
#undef OUT
#undef ATAN2
};

}  // namespace glsl

bool renderSpaceCPU(const SpaceParams &p, const std::vector<float> &grad, CancelToken *token, SpaceImage &out) {
    const int w = p.size[0], h = p.size[1];
    if (w <= 0 || h <= 0 || grad.size() < 1024) return false;
    clearVectorState();
    glsl::Shader s;
    auto v = [](const float *a) { return glsl::vec4(a[0], a[1], a[2], a[3]); };
    s.uCamPos = v(p.camPos); s.uCamFwd = v(p.camFwd); s.uCamRight = v(p.camRight); s.uCamUp = v(p.camUp);
    s.uJulia = v(p.julia); s.uLight = v(p.light); s.uBgTop = v(p.bgTop); s.uBgBottom = v(p.bgBottom);
    s.uMisc = v(p.misc); s.uMisc2 = v(p.misc2); s.uMisc3 = v(p.misc3);
    s.uInt = glsl::ivec4{p.ints[0], p.ints[1], p.ints[2], p.ints[3]};
    s.uSize = glsl::ivec4{p.size[0], p.size[1], p.size[2], p.size[3]};
    s.grad = grad.data();

    out.width = w;
    out.height = h;
    out.px.assign(size_t(w) * h, 0xFF000000u);
    out.depth.assign(size_t(w) * h, -1.f);
    parallelFor(h, [&](int y) {
        glsl::Shader local = s;
        for (int x = 0; x < w; x++) {
            if ((x & 63) == 0 && token && token->cancelled()) return;
            float d;
            glsl::vec3 c = local.shadePixel(x, y, d);
            size_t k = size_t(y) * w + x;
            out.px[k] = uint32_t(c.x * 255.f + 0.5f) | (uint32_t(c.y * 255.f + 0.5f) << 8) |
                        (uint32_t(c.z * 255.f + 0.5f) << 16) | 0xFF000000u;
            out.depth[k] = d;
        }
        if (token) token->step(h);
    });
    return !(token && token->cancelled());
}

bool pickSpace(const std::vector<float> &depth, int w, int h, const Camera3D &cam, double u, double v, Vec3 &hit) {
    if (w <= 0 || h <= 0 || depth.size() != size_t(w) * h) return false;
    const int cx = int(u * w), cy = int(v * h);
    // 細い枝の間などでも拾えるように、近くのいちばん近い点を使う
    const int rad = std::max(2, w / 100);
    long best = -1;
    double t = 0;
    int bx = 0, by = 0;
    for (int oy = -rad; oy <= rad; oy++)
        for (int ox = -rad; ox <= rad; ox++) {
            int x = cx + ox, y = cy + oy;
            if (x < 0 || y < 0 || x >= w || y >= h) continue;
            float d = depth[size_t(y) * w + x];
            long r2 = long(ox) * ox + long(oy) * oy;
            if (d > 0 && (best < 0 || r2 < best)) { best = r2; t = d; bx = x; by = y; }
        }
    if (best < 0) return false;
    hit = cam.position() + cam.rayDirection((bx + 0.5) / w, (by + 0.5) / h, double(w) / h) * t;
    return true;
}

}  // namespace fsx
