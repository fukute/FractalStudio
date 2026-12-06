// 色とグラデーション（プラットフォーム非依存）
//
// macOS 版の Common/ColorTypes.swift と Common/Gradient.swift に対応する。
// Qt にも Win32 にも依存しない。Android 版でもそのまま使える。
#pragma once
#include <cstdint>
#include <cmath>
#include <string>
#include <vector>

namespace fsx {

// ------------------------------------------------------------------ RGB
struct RGB {
    float r = 0, g = 0, b = 0;

    RGB() = default;
    RGB(float rr, float gg, float bb) : r(rr), g(gg), b(bb) {}

    static RGB hex(uint32_t h) {
        return RGB(float((h >> 16) & 0xFF) / 255.f,
                   float((h >> 8) & 0xFF) / 255.f,
                   float(h & 0xFF) / 255.f);
    }
    static RGB hsv(float h, float s, float v);

    RGB mix(const RGB &o, float t) const {
        return RGB(r + (o.r - r) * t, g + (o.g - g) * t, b + (o.b - b) * t);
    }
    RGB clamped() const {
        auto c = [](float x) { return x < 0 ? 0.f : (x > 1 ? 1.f : x); };
        return RGB(c(r), c(g), c(b));
    }
    /// メモリ上で R,G,B,X の順になる 32bit 値（macOS 版と同じ並び）
    uint32_t packed() const {
        RGB c = clamped();
        uint32_t ri = uint32_t(c.r * 255 + 0.5f);
        uint32_t gi = uint32_t(c.g * 255 + 0.5f);
        uint32_t bi = uint32_t(c.b * 255 + 0.5f);
        return ri | (gi << 8) | (bi << 16) | 0xFF000000u;
    }
    void toHSV(float &h, float &s, float &v) const;
    RGB adjusted(float hueShiftDeg, float saturation, float brightness) const;
    RGB linear() const { return RGB(std::pow(r, 2.2f), std::pow(g, 2.2f), std::pow(b, 2.2f)); }

    bool operator==(const RGB &o) const { return r == o.r && g == o.g && b == o.b; }
    bool operator!=(const RGB &o) const { return !(*this == o); }
};

// ------------------------------------------------------- グラデーション
struct ColorStop {
    double position = 0;
    RGB color;
};

/// 複数色の周期グラデーション（最後の色 → 最初の色へつながる）
struct GradientPalette {
    std::string name;
    std::vector<ColorStop> stops;

    GradientPalette() = default;
    GradientPalette(std::string n, const std::vector<uint32_t> &hexes);
    GradientPalette(std::string n, const std::vector<std::pair<double, uint32_t>> &pairs);

    std::vector<ColorStop> sorted() const;
    /// n 段階のルックアップテーブル
    std::vector<RGB> lut(int n) const;
    std::vector<uint32_t> packedLut(int n) const;
    GradientPalette reversed() const;

    static const std::vector<GradientPalette> &presets();
    static const GradientPalette &named(const std::string &name);
    static GradientPalette random(uint64_t seed);
};

}  // namespace fsx
