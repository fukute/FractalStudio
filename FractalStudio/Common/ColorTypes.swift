import SwiftUI
import AppKit

/// 0〜1 の sRGB 色
struct RGB: Hashable, Codable {
    var r: Float
    var g: Float
    var b: Float

    init(_ r: Float, _ g: Float, _ b: Float) {
        self.r = r
        self.g = g
        self.b = b
    }

    init(hex: UInt32) {
        self.r = Float((hex >> 16) & 0xFF) / 255
        self.g = Float((hex >> 8) & 0xFF) / 255
        self.b = Float(hex & 0xFF) / 255
    }

    init(h: Float, s: Float, v: Float) {
        let hh = (h - floorf(h)) * 6
        let i = Int(hh) % 6
        let f = hh - floorf(hh)
        let p = v * (1 - s)
        let q = v * (1 - s * f)
        let t = v * (1 - s * (1 - f))
        switch i {
        case 0: self.init(v, t, p)
        case 1: self.init(q, v, p)
        case 2: self.init(p, v, t)
        case 3: self.init(p, q, v)
        case 4: self.init(t, p, v)
        default: self.init(v, p, q)
        }
    }

    init(color: Color) {
        let ns = NSColor(color).usingColorSpace(.sRGB) ?? NSColor.black
        self.init(Float(ns.redComponent), Float(ns.greenComponent), Float(ns.blueComponent))
    }

    static let black = RGB(0, 0, 0)
    static let white = RGB(1, 1, 1)

    static func + (a: RGB, b: RGB) -> RGB { RGB(a.r + b.r, a.g + b.g, a.b + b.b) }
    static func - (a: RGB, b: RGB) -> RGB { RGB(a.r - b.r, a.g - b.g, a.b - b.b) }
    static func * (a: RGB, s: Float) -> RGB { RGB(a.r * s, a.g * s, a.b * s) }
    static func * (a: RGB, b: RGB) -> RGB { RGB(a.r * b.r, a.g * b.g, a.b * b.b) }

    func mix(_ o: RGB, _ t: Float) -> RGB {
        RGB(r + (o.r - r) * t, g + (o.g - g) * t, b + (o.b - b) * t)
    }

    var clamped: RGB {
        RGB(min(max(r, 0), 1), min(max(g, 0), 1), min(max(b, 0), 1))
    }

    /// メモリ上で R,G,B,X の順になる 32bit 値
    var packed: UInt32 {
        let c = clamped
        let ri = UInt32(c.r * 255 + 0.5)
        let gi = UInt32(c.g * 255 + 0.5)
        let bi = UInt32(c.b * 255 + 0.5)
        return ri | (gi << 8) | (bi << 16) | 0xFF00_0000
    }

    var luminance: Float { 0.2126 * r + 0.7152 * g + 0.0722 * b }

    func toHSV() -> (h: Float, s: Float, v: Float) {
        let mx = max(r, max(g, b))
        let mn = min(r, min(g, b))
        let d = mx - mn
        var h: Float = 0
        if d > 1e-6 {
            if mx == r {
                h = (g - b) / d
                if h < 0 { h += 6 }
            } else if mx == g {
                h = (b - r) / d + 2
            } else {
                h = (r - g) / d + 4
            }
            h /= 6
        }
        let s: Float = mx > 0 ? d / mx : 0
        return (h, s, mx)
    }

    /// 色相(度)・彩度倍率・明度倍率で調整
    func adjusted(hueShift: Float, saturation: Float, brightness: Float) -> RGB {
        if hueShift == 0 && saturation == 1 && brightness == 1 { return self }
        let hsv = toHSV()
        let s = min(max(hsv.s * saturation, 0), 1)
        let v = min(max(hsv.v * brightness, 0), 1)
        return RGB(h: hsv.h + hueShift / 360, s: s, v: v)
    }

    var linear: RGB { RGB(powf(r, 2.2), powf(g, 2.2), powf(b, 2.2)) }

    var color: Color { Color(.sRGB, red: Double(r), green: Double(g), blue: Double(b), opacity: 1) }

    var cgColor: CGColor { cg(1) }

    func cg(_ alpha: CGFloat) -> CGColor {
        let c = clamped
        return CGColor(srgbRed: CGFloat(c.r), green: CGFloat(c.g), blue: CGFloat(c.b), alpha: alpha)
    }
}

/// SwiftUI の ColorPicker 用バインディング
func colorBinding(_ b: Binding<RGB>) -> Binding<Color> {
    Binding(get: { b.wrappedValue.color }, set: { b.wrappedValue = RGB(color: $0) })
}
