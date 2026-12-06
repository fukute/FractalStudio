// 色とグラデーションの実装（macOS 版 ColorTypes.swift / Gradient.swift と同じ計算）
#include "fsx_color.h"
#include <algorithm>

namespace fsx {

// ------------------------------------------------------------------ RGB
RGB RGB::hsv(float h, float s, float v) {
    float hh = (h - std::floor(h)) * 6.f;
    int i = int(hh) % 6;
    float f = hh - std::floor(hh);
    float p = v * (1 - s);
    float q = v * (1 - s * f);
    float t = v * (1 - s * (1 - f));
    switch (i) {
        case 0:  return RGB(v, t, p);
        case 1:  return RGB(q, v, p);
        case 2:  return RGB(p, v, t);
        case 3:  return RGB(p, q, v);
        case 4:  return RGB(t, p, v);
        default: return RGB(v, p, q);
    }
}

void RGB::toHSV(float &oh, float &os, float &ov) const {
    float mx = std::max(r, std::max(g, b));
    float mn = std::min(r, std::min(g, b));
    float d = mx - mn;
    float h = 0;
    if (d > 1e-6f) {
        if (mx == r) { h = (g - b) / d; if (h < 0) h += 6; }
        else if (mx == g) { h = (b - r) / d + 2; }
        else { h = (r - g) / d + 4; }
        h /= 6;
    }
    oh = h;
    os = mx > 0 ? d / mx : 0;
    ov = mx;
}

RGB RGB::adjusted(float hueShiftDeg, float saturation, float brightness) const {
    if (hueShiftDeg == 0 && saturation == 1 && brightness == 1) return *this;
    float h, s, v;
    toHSV(h, s, v);
    s = std::min(std::max(s * saturation, 0.f), 1.f);
    v = std::min(std::max(v * brightness, 0.f), 1.f);
    return hsv(h + hueShiftDeg / 360.f, s, v);
}

// ------------------------------------------------------- グラデーション
GradientPalette::GradientPalette(std::string n, const std::vector<uint32_t> &hexes) : name(std::move(n)) {
    int cnt = int(hexes.size());
    int den = cnt > 0 ? cnt : 1;
    stops.reserve(hexes.size());
    for (int i = 0; i < cnt; i++) stops.push_back({double(i) / den, RGB::hex(hexes[size_t(i)])});
}

GradientPalette::GradientPalette(std::string n, const std::vector<std::pair<double, uint32_t>> &pairs)
    : name(std::move(n)) {
    stops.reserve(pairs.size());
    for (auto &p : pairs) stops.push_back({p.first, RGB::hex(p.second)});
}

std::vector<ColorStop> GradientPalette::sorted() const {
    std::vector<ColorStop> s = stops;
    std::stable_sort(s.begin(), s.end(), [](const ColorStop &a, const ColorStop &b) {
        return a.position < b.position;
    });
    return s;
}

std::vector<RGB> GradientPalette::lut(int n) const {
    std::vector<RGB> out;
    if (n <= 0) return out;
    std::vector<ColorStop> s = sorted();
    if (s.empty()) return std::vector<RGB>(size_t(n), RGB());
    if (s.size() == 1) return std::vector<RGB>(size_t(n), s[0].color);
    const ColorStop first = s.front(), last = s.back();
    out.reserve(size_t(n));
    for (int i = 0; i < n; i++) {
        double t = double(i) / n;
        ColorStop a = last, b = first;
        double ta = last.position - 1, tb = first.position;
        bool found = false;
        for (size_t k = 0; k < s.size(); k++) {
            if (s[k].position > t) {
                b = s[k]; tb = s[k].position;
                if (k > 0) { a = s[k - 1]; ta = s[k - 1].position; }
                else { a = last; ta = last.position - 1; }
                found = true;
                break;
            }
        }
        if (!found) { a = last; ta = last.position; b = first; tb = first.position + 1; }
        double u = (tb - ta > 1e-9) ? (t - ta) / (tb - ta) : 0.0;
        out.push_back(a.color.mix(b.color, float(u)));
    }
    return out;
}

std::vector<uint32_t> GradientPalette::packedLut(int n) const {
    std::vector<RGB> l = lut(n);
    std::vector<uint32_t> out(l.size());
    for (size_t i = 0; i < l.size(); i++) out[i] = l[i].packed();
    return out;
}

GradientPalette GradientPalette::reversed() const {
    GradientPalette g;
    g.name = name;
    g.stops.reserve(stops.size());
    for (auto &st : stops) g.stops.push_back({1.0 - st.position, st.color});
    return g;
}

// SplitMix64（macOS 版 MathUtil.swift と同じ）
namespace {
struct SplitMix64 {
    uint64_t s;
    explicit SplitMix64(uint64_t seed) : s(seed) {}
    uint64_t next() {
        s += 0x9E3779B97F4A7C15ull;
        uint64_t z = s;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    float unit() { return float(next() >> 40) / float(1 << 24); }
    float range(float a, float b) { return a + (b - a) * unit(); }
    int below(int n) { return n > 0 ? int(next() % uint64_t(n)) : 0; }
};
}  // namespace

GradientPalette GradientPalette::random(uint64_t seed) {
    SplitMix64 rng(seed);
    float base = rng.unit();
    int n = 4 + rng.below(3);
    GradientPalette g;
    g.name = "ランダム";
    for (int i = 0; i < n; i++) {
        float h = base + float(i) * rng.range(0.05f, 0.25f);
        float s = rng.range(0.3f, 1.0f);
        float v = (i % 2 == 0) ? rng.range(0.05f, 0.4f) : rng.range(0.7f, 1.0f);
        g.stops.push_back({double(i) / n, RGB::hsv(h, s, v)});
    }
    return g;
}

const std::vector<GradientPalette> &GradientPalette::presets() {
    static const std::vector<GradientPalette> p = {
    GradientPalette("クラシック（青と金）", {0x000764, 0x206BCB, 0xEDFFFF, 0xFFAA00, 0x000200}),
    GradientPalette("炎", {0x000000, 0x5A0000, 0xC81E00, 0xFF8C00, 0xFFE650, 0xFFFFE0}),
    GradientPalette("海", {0x001030, 0x004070, 0x0090B0, 0x7FE0E0, 0xF0FFFF, 0x0060A0}),
    GradientPalette("虹", {0xFF0000, 0xFF8000, 0xFFFF00, 0x00C000, 0x00A0FF, 0x4000FF, 0xC000FF}),
    GradientPalette("夕焼け", {0x1A0533, 0x6B1D5C, 0xD4405A, 0xF78C3F, 0xFFD580, 0x3A1050}),
    GradientPalette("森", {0x0B2E13, 0x2E6B2B, 0x7FB04A, 0xD9E58C, 0x6B4E2E}),
    GradientPalette("氷", {0x0A1A3A, 0x3A6EA5, 0xA8D8F0, 0xFFFFFF, 0x6FA8DC}),
    GradientPalette("ネオン", {0x0D0221, 0xFF00A0, 0x00F0FF, 0xFFF000, 0x7A00FF}),
    GradientPalette("大地", {0x2B1B0E, 0x7A5230, 0xC9A66B, 0x8FA35A, 0x3E5C3A, 0xE8DCC0}),
    GradientPalette("グレースケール", {0x000000, 0xFFFFFF}),
    GradientPalette("溶岩", {0x000000, 0x400000, 0xB00000, 0xFF5000, 0xFFD000, 0x300000}),
    GradientPalette("オーロラ", {0x001018, 0x00704A, 0x30FF90, 0x80C0FF, 0x5000A0}),
    GradientPalette("黄金", {0x1A1000, 0x806000, 0xFFD700, 0xFFF5C0, 0xA07000}),
    GradientPalette("紫陽花", {0x2A1B5C, 0x5B6FD6, 0xB48CE6, 0xF0D8F0, 0x4A90C0}),
    GradientPalette("サイケデリック", {0xFF0080, 0xFFFF00, 0x00FFFF, 0xFF00FF, 0x00FF00, 0x0000FF}),
    GradientPalette("紅葉", {0x3B0A00, 0xA0300A, 0xE07020, 0xF0C040, 0x8A5A20}),
    GradientPalette("桜", {0x3A1C2A, 0xB05A7A, 0xF4B6C8, 0xFFF0F4, 0x6A8A4A}),
    GradientPalette("深海", {0x000005, 0x001A33, 0x00506E, 0x30A0B0, 0x002030}),
    GradientPalette("Map 44（銀と赤）", std::vector<std::pair<double, uint32_t>>{{0, 0xF0F0F0}, {0.55, 0xA8A8A8}, {0.8, 0x5A5A5A}, {0.86, 0x7A0D08}, {0.99, 0xD8301F}}),
    GradientPalette("地形（海から雪）", std::vector<std::pair<double, uint32_t>>{{0, 0xC8B98A}, {0.08, 0x5E8C3A}, {0.35, 0x3F6B2A}, {0.6, 0x7A6A55}, {0.8, 0x9A9590}, {0.92, 0xF4F6FA}, {0.99, 0xFFFFFF}}),
    GradientPalette("銅（コッパー）", {0x1A0A05, 0x7A3B1A, 0xD98C4A, 0xFFE0B0, 0x5A2A10}),
    GradientPalette("ベルベット（紫紺）", {0x0A0010, 0x3A0A5A, 0x8A2BE2, 0xE0B0FF, 0x200040}),
    GradientPalette("電光", {0x000010, 0x0020FF, 0x00E0FF, 0xFFFFFF, 0x2000A0}),
    GradientPalette("パステル", {0xFFD1DC, 0xFFF5BA, 0xC1F0C1, 0xB5D8FF, 0xE0C8FF}),
    GradientPalette("セピア", {0x2B1B0E, 0x704214, 0xC8A27A, 0xF5E6C8, 0x4A3020}),
    GradientPalette("翡翠", {0x001A12, 0x0B6E4F, 0x6FD3A8, 0xE8FFF4, 0x0A3D2C}),
    GradientPalette("白黒の縞（ゼブラ）", {0x000000, 0xFFFFFF, 0x000000, 0xFFFFFF}),
    GradientPalette("ワイン", {0x1A0008, 0x6B0F2A, 0xB83250, 0xF2B5C0, 0x3A0010}),
    GradientPalette("宇宙", {0x000008, 0x1B0B3A, 0x6A1B9A, 0xF06292, 0xFFD180, 0x0D47A1}),
    GradientPalette("マグマ（科学可視化）", {0x000004, 0x3B0F70, 0x8C2981, 0xDE4968, 0xFE9F6D, 0xFCFDBF}),
    GradientPalette("ヴィリディス（科学可視化）", {0x440154, 0x3B528B, 0x21918C, 0x5EC962, 0xFDE725}),
    GradientPalette("真珠", {0x2A2A35, 0x9A9AB0, 0xF4F0FF, 0xD8C8E8, 0x6A6A80}),
    GradientPalette("桜貝（ピンクとクリーム）", {0xF6F0D8, 0xE8B8D0, 0xC878A8, 0xB8D8C8, 0xFFF8E8, 0xD8A0C0, 0xA8C8B8}),
    GradientPalette("黄金の彫刻", {0x1A0F05, 0x5A3A10, 0xB08030, 0xF0D890, 0xFFF6D8, 0xC09040, 0x3A2408}),
    GradientPalette("紫の花園", {0x101830, 0x3A5890, 0x9060C8, 0xE0A0F0, 0xF8F0C0, 0x6080B0, 0x402868}),
    GradientPalette("紺と氷", {0x02041C, 0x0A1460, 0x4060B0, 0xC8D8F0, 0xFFFFFF, 0x7088C0, 0x200818}),
    GradientPalette("琥珀と苔", {0x1A0C04, 0x8A4A10, 0xE89020, 0xF0E040, 0x90A820, 0xC8A070, 0x4A2A10}),
    GradientPalette("灰緑の石", {0x38423E, 0x70807A, 0xA8B8A8, 0xD8E0D0, 0x8898A0, 0x506058}),
    GradientPalette("宝石箱", {0xD01020, 0xF0D020, 0x30B060, 0x40C8E0, 0xF8F8F0, 0xE860A0, 0x101010, 0xF08020}),
    GradientPalette("ステンドグラス", {0xE01818, 0xF07010, 0xF8D010, 0x60C020, 0x10A0A0, 0x2050D0, 0x8030C0, 0xE02080}),
    GradientPalette("青磁（ティール）", {0x06222A, 0x1A5A66, 0x4A9AA0, 0xA8D8D8, 0xF0FFFF, 0x6AB0B8, 0x10343C}),
    GradientPalette("青と白の渦", {0x0A1450, 0x2848B0, 0x88A8E8, 0xFFFFFF, 0xD8D0A0, 0x4868C8, 0x101C60}),
    GradientPalette("熱帯（赤・緑・紫）", {0xD81838, 0xF07820, 0xE8E020, 0x30C030, 0x20B0C0, 0x7030C0, 0xE02890}),
    GradientPalette("白地に虹", {0xF8F8FC, 0xE0E4F0, 0xF0A0B0, 0xF8D890, 0xA0D8B0, 0x90B8F0, 0xC8A0E0, 0xFFFFFF}),
    GradientPalette("古代の金細工", {0x18140C, 0x6A5020, 0xD0A040, 0xF8E8B0, 0x9A9A90, 0x505048, 0xB07828}),
    GradientPalette("紫と青と若草", {0x4010A0, 0x9030E0, 0x3060F0, 0x30C0E0, 0x90D020, 0xE8E040, 0xC040D0}),
    GradientPalette("黄土とオリーブ", {0x4A5A30, 0xA09040, 0xF0D060, 0xFFF0A0, 0xD08030, 0xA03020, 0x607080}),
    GradientPalette("青と金の羽", {0x081040, 0x2040C0, 0x70A0F8, 0xD0E0FF, 0xB08040, 0xF0D080, 0x503010}),
    GradientPalette("炎と海", {0x200808, 0xC03010, 0xF89030, 0xFFF0D0, 0x40C0F0, 0x1050B0, 0x081838}),
    GradientPalette("虹（フル）", {0xFF0000, 0xFF8000, 0xFFFF00, 0x00D000, 0x00D0D0, 0x0040FF, 0x8000FF, 0xFF00C0}),
    GradientPalette("ロイヤルブルー", {0x0010D0, 0x3050F0, 0x90A8FF, 0xFFFFFF, 0x30C040, 0xF0D020, 0xD02020}),
    GradientPalette("象牙と黒", {0x0A0A08, 0x4A3418, 0xC89850, 0xFFF4D8, 0xB8D8D0, 0x282418}),
    GradientPalette("朱と黒と空色", {0x080408, 0x8A1010, 0xF04828, 0xFFE8D0, 0x88C8E8, 0x303878, 0xC02020}),
    GradientPalette("紅白と水色", {0x400808, 0xD01818, 0xFFFFFF, 0x40E0F0, 0x102848, 0xF06040, 0xFFE8E0}),
    GradientPalette("灰にネオン", {0x404448, 0x70787C, 0xA0A8A8, 0xF020C0, 0x30E060, 0xF0E020, 0x20C0F0, 0x585C60}),
    };
    return p;
}

const GradientPalette &GradientPalette::named(const std::string &nm) {
    const std::vector<GradientPalette> &p = presets();
    for (auto &g : p) if (g.name == nm) return g;
    return p[0];
}

}  // namespace fsx
