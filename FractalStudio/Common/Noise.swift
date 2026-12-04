import Foundation
import CoreGraphics

/// シード付き乱数（SplitMix64）
struct SplitMix64: RandomNumberGenerator {
    var state: UInt64

    init(seed: UInt64) { state = seed &+ 0x9E37_79B9_7F4A_7C15 }

    mutating func next() -> UInt64 {
        state &+= 0x9E37_79B9_7F4A_7C15
        var z = state
        z = (z ^ (z >> 30)) &* 0xBF58_476D_1CE4_E5B9
        z = (z ^ (z >> 27)) &* 0x94D0_49BB_1331_11EB
        return z ^ (z >> 31)
    }

    /// 0..<1
    mutating func float() -> Float { Float(next() >> 40) / Float(1 << 24) }
    mutating func double() -> Double { Double(next() >> 11) / Double(UInt64(1) << 53) }
    mutating func range(_ a: Float, _ b: Float) -> Float { a + (b - a) * float() }
    mutating func cg(_ a: CGFloat, _ b: CGFloat) -> CGFloat { a + (b - a) * CGFloat(double()) }
    mutating func int(_ n: Int) -> Int { n <= 1 ? 0 : Int(next() % UInt64(n)) }
    mutating func gaussian() -> Float {
        let u1 = max(1e-7, float())
        let u2 = float()
        return sqrtf(-2 * logf(u1)) * cosf(2 * Float.pi * u2)
    }
}

/// 整数座標のハッシュ → 0..<1
@inline(__always) func hash2(_ x: Int, _ y: Int, _ seed: UInt64) -> Float {
    var h: UInt64 = (UInt64(bitPattern: Int64(x)) &* 0x9E37_79B9_7F4A_7C15)
    h ^= (UInt64(bitPattern: Int64(y)) &* 0xC2B2_AE3D_27D4_EB4F)
    h ^= seed &* 0x1656_67B1_9E37_79F9
    h = (h ^ (h >> 31)) &* 0xBF58_476D_1CE4_E5B9
    h = (h ^ (h >> 29)) &* 0x94D0_49BB_1331_11EB
    h ^= h >> 32
    return Float(h & 0xFF_FFFF) / Float(0x100_0000)
}

/// 改良パーリンノイズ（3D）とフラクタル合成
final class Perlin {
    private let p: [Int]

    init(seed: UInt64) {
        var rng = SplitMix64(seed: seed)
        var perm = Array(0..<256)
        for i in stride(from: 255, to: 0, by: -1) {
            let j = rng.int(i + 1)
            perm.swapAt(i, j)
        }
        p = perm + perm
    }

    @inline(__always) private func fade(_ t: Float) -> Float { t * t * t * (t * (t * 6 - 15) + 10) }

    @inline(__always) private func grad(_ hash: Int, _ x: Float, _ y: Float, _ z: Float) -> Float {
        let h = hash & 15
        let u = h < 8 ? x : y
        let v = h < 4 ? y : ((h == 12 || h == 14) ? x : z)
        let a = (h & 1) == 0 ? u : -u
        let b = (h & 2) == 0 ? v : -v
        return a + b
    }

    /// おおよそ -1...1
    func noise(_ xin: Float, _ yin: Float, _ zin: Float = 0) -> Float {
        if !(xin.isFinite && yin.isFinite && zin.isFinite) { return 0 }
        if abs(xin) > 1e7 || abs(yin) > 1e7 || abs(zin) > 1e7 { return 0 }
        let fx = floorf(xin), fy = floorf(yin), fz = floorf(zin)
        let X = Int(fx) & 255, Y = Int(fy) & 255, Z = Int(fz) & 255
        let x = xin - fx, y = yin - fy, z = zin - fz
        let u = fade(x), v = fade(y), w = fade(z)
        let A = p[X] + Y, AA = p[A] + Z, AB = p[A + 1] + Z
        let B = p[X + 1] + Y, BA = p[B] + Z, BB = p[B + 1] + Z
        let g1 = grad(p[AA], x, y, z)
        let g2 = grad(p[BA], x - 1, y, z)
        let g3 = grad(p[AB], x, y - 1, z)
        let g4 = grad(p[BB], x - 1, y - 1, z)
        let g5 = grad(p[AA + 1], x, y, z - 1)
        let g6 = grad(p[BA + 1], x - 1, y, z - 1)
        let g7 = grad(p[AB + 1], x, y - 1, z - 1)
        let g8 = grad(p[BB + 1], x - 1, y - 1, z - 1)
        let l1 = lerpf(g1, g2, u)
        let l2 = lerpf(g3, g4, u)
        let l3 = lerpf(g5, g6, u)
        let l4 = lerpf(g7, g8, u)
        return lerpf(lerpf(l1, l2, v), lerpf(l3, l4, v), w)
    }

    /// 非整数ブラウン運動。H はハースト指数（フラクタル次元 D との関係: 曲面なら D = 3 - H）
    func fbm(_ x: Float, _ y: Float, _ z: Float = 0, octaves: Int, H: Float, lacunarity: Float = 2) -> Float {
        var sum: Float = 0, amp: Float = 1, freq: Float = 1, norm: Float = 0
        let gain = powf(lacunarity, -H)
        for o in 0..<max(1, octaves) {
            let off = Float(o) * 17.13
            sum += amp * noise(x * freq + off, y * freq - off, z * freq + off * 0.5)
            norm += amp
            amp *= gain
            freq *= lacunarity
        }
        return sum / norm
    }

    /// |noise| の合成（0..1 付近）
    func turbulence(_ x: Float, _ y: Float, _ z: Float = 0, octaves: Int, H: Float) -> Float {
        var sum: Float = 0, amp: Float = 1, freq: Float = 1, norm: Float = 0
        let gain = powf(2, -H)
        for o in 0..<max(1, octaves) {
            let off = Float(o) * 31.7
            sum += amp * abs(noise(x * freq + off, y * freq + off, z * freq))
            norm += amp
            amp *= gain
            freq *= 2
        }
        return sum / norm
    }

    /// 尾根型マルチフラクタル（0..1）
    func ridged(_ x: Float, _ y: Float, _ z: Float = 0, octaves: Int, H: Float) -> Float {
        var sum: Float = 0, amp: Float = 1, freq: Float = 1, norm: Float = 0, weight: Float = 1
        let gain = powf(2, -H)
        for o in 0..<max(1, octaves) {
            let off = Float(o) * 23.1
            var n = 1 - abs(noise(x * freq + off, y * freq - off, z * freq))
            n = n * n * weight
            weight = clampf(n * 2, 0, 1)
            sum += n * amp
            norm += amp
            amp *= gain
            freq *= 2
        }
        return sum / norm
    }
}
