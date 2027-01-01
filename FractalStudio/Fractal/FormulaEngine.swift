import Foundation
import CoreGraphics

/// コンパイル済みの数式（C コア）
final class CompiledFormula {
    let ptr: OpaquePointer
    let perturbable: Bool
    let key: String

    init?(formula: String, z0: String, error: inout String) {
        var buf = [CChar](repeating: 0, count: 256)
        let p = buf.withUnsafeMutableBufferPointer { b -> OpaquePointer? in
            fc_formula_compile(formula, z0, b.baseAddress, Int32(b.count))
        }
        guard let p else {
            error = String(cString: buf)
            return nil
        }
        ptr = p
        perturbable = fc_formula_perturbable(p) != 0
        key = formula + "\u{1}" + z0
        error = ""
    }

    deinit { fc_formula_free(ptr) }
}

/// 反復回数マップ（色付け前）。値 < 0 は集合の内部。
/// aux は収束判定時の偏角(0..1)。収束判定でないときは使わないので空
/// 着色のときに絵全体から求める基準。一部だけを計算し直したときも、全体と同じ基準で塗るために取っておく
struct ColorNorm {
    var lo: Float = 0
    var hi: Float = 1
    var histogram: [Float] = []
}

struct IterationMap {
    let width: Int
    let height: Int
    let values: [Float]
    let aux: [Float]
    let convergence: Bool
    let method: Int
    let digits: Int
    /// 軌道統計（着色方式用）。不要なときは空
    var feat: [Float] = []
    /// 1画素あたりの標本数（縦横それぞれ）。着色後にこの倍率で縮小する
    var ss: Int = 1
    var orbitKey: [Double] = [0]
    /// GPU で計算したかどうか（表示用）
    var gpu: Bool = false
    /// 出力1画素あたりの格子セル数。等高線の太さをこれに合わせる（地形モードで格子が細かいとき用）
    var lineScale: Float = 1
    /// 粗い下絵のとき 1 未満にする。隣の点までの距離が広いぶん傾きが大きく出るので、
    /// 陰影の強さを仕上げの絵とそろえるために掛ける
    var gradScale: Float = 1
    /// 隣との差に掛ける値。一部だけ細かく計算した地形で、全体と同じ色・陰影にするため
    var gradK: Float = 1

    /// 点を間引いた小さな地図（下絵用）。計算し直さずに作れる
    func thinned(to maxCount: Int) -> IterationMap {
        let k = Int((Double(values.count) / Double(max(1, maxCount))).squareRoot().rounded(.up))
        guard k > 1, width / k >= 8, height / k >= 8 else { return self }
        let w = width / k, h = height / k
        func pick(_ a: [Float]) -> [Float] {
            guard a.count == width * height else { return [] }
            var o = [Float](repeating: 0, count: w * h)
            for y in 0..<h {
                let row = (y * k + k / 2) * width + k / 2
                for x in 0..<w { o[y * w + x] = a[row + x * k] }
            }
            return o
        }
        var m = IterationMap(width: w, height: h, values: pick(values), aux: pick(aux), convergence: convergence,
                             method: method, digits: digits)
        m.feat = pick(feat)
        m.orbitKey = orbitKey
        m.gpu = gpu
        m.gradScale = Float(max(1, ss)) / Float(k)
        return m
    }
}

/// 多倍長10進文字列の演算
enum BigNum {
    static func offset(_ s: String, _ d: Double, digits: Int) -> String {
        var out = [CChar](repeating: 0, count: digits + 80)
        _ = out.withUnsafeMutableBufferPointer { b in fc_bf_offset(s, d, Int32(digits), b.baseAddress, Int32(b.count)) }
        return String(cString: out)
    }
    static func lerp(_ a: String, _ b: String, _ w: Double, digits: Int) -> String {
        var out = [CChar](repeating: 0, count: digits + 80)
        _ = out.withUnsafeMutableBufferPointer { o in fc_bf_lerp(a, b, w, Int32(digits), o.baseAddress, Int32(o.count)) }
        return String(cString: out)
    }
    static func diff(_ a: String, _ b: String) -> Double { fc_bf_diff(a, b) }
}

enum FormulaEngine {
    private static var cache: CompiledFormula?
    private static let cacheLock = NSLock()

    static func compiled(_ s: Settings2D, error: inout String) -> CompiledFormula? {
        cacheLock.lock()
        defer { cacheLock.unlock() }
        let key = s.formula + "\u{1}" + s.z0
        if let c = cache, c.key == key { error = ""; return c }
        let c = CompiledFormula(formula: s.formula, z0: s.z0, error: &error)
        if let c { cache = c }
        return c
    }

    static func compute(_ f: CompiledFormula, settings s: Settings2D, region: Region2D, baseScale: Double,
                        width w: Int, height h: Int, token: CancelToken?, colors: ColorSettings? = nil,
                        quick: Bool = false) -> IterationMap? {
        // quick：小さな下絵。GPU は起動の手間（初回はカーネルの組み立て）があるので CPU で済ませる
        guard w > 0, h > 0 else { return nil }
        var p = fc_params()
        p.julia = s.julia ? 1 : 0
        p.cRe = s.cRe
        p.cIm = s.cIm
        p.convergence = s.convergence ? 1 : 0
        p.bailout = s.bailout
        p.epsilon = s.epsilon
        p.maxIter = Int32(s.effectiveIter(scale: region.scale, baseScale: baseScale))
        p.precision = Int32(s.precision.rawValue)
        let stat = colors?.method.orbitStat ?? 0
        p.orbitStat = stat
        p.trapX = colors?.trapX ?? 0
        p.trapY = colors?.trapY ?? 0
        p.trapR = colors?.trapRadius ?? 0.5
        p.stripe = colors?.stripeDensity ?? 5
        p.periodicity = s.periodicity ? 1 : 0
        // GPU で計算できる式なら、浅い拡大でも摂動法にして GPU に回す（この端末で GPU のほうが速いとき）。
        // 精度を自分で指定している場合はその指定を尊重する
        if s.useGPU, !quick, stat == 0, !s.convergence, s.precision == .auto,
           FractalGPU.shared.shouldUse(s, region: region, width: w, height: h), !s.z0.contains("c"),
           region.scale > 1e-34, fc_formula_gpu_power(f.ptr) >= 2 {
            var q = p
            q.precision = Int32(PrecisionMode.perturbation.rawValue)
            if let gj = fc_job_create(f.ptr, &q, region.cx, region.cy, region.scale, Int32(w), Int32(h), token?.cPointer) {
                if let g = FractalGPU.shared.render(job: gj, settings: s, scale: region.scale,
                                                    maxIter: Int(q.maxIter), width: w, height: h, token: token) {
                    let meth = Int(fc_job_method(gj)), dig = Int(fc_job_digits(gj))
                    fc_job_free(gj)
                    var m = IterationMap(width: w, height: h, values: g,
                                         aux: [], convergence: false,
                                         method: meth, digits: dig)
                    m.feat = []
                    m.orbitKey = colors?.orbitKey ?? [0]
                    m.gpu = true
                    return m
                }
                fc_job_free(gj)
            }
            if let token, token.isCancelled { return nil }
        }
        guard let job = fc_job_create(f.ptr, &p, region.cx, region.cy, region.scale, Int32(w), Int32(h), token?.cPointer) else { return nil }
        defer { fc_job_free(job) }
        if let token, token.isCancelled { return nil }
        var values = [Float](repeating: -1, count: w * h)
        var aux = [Float](repeating: 0, count: w * h)
        var feat = [Float](repeating: 0, count: stat != 0 ? w * h : 0)
        // 精度を「摂動法」に指定している場合も GPU を試す。対応外なら nil が返り CPU に落ちる
        if s.useGPU, !quick, stat == 0, !s.convergence, s.precision == .perturbation,
           FractalGPU.shared.isAvailable, region.scale > 1e-34,
           let g = FractalGPU.shared.render(job: job, settings: s, scale: region.scale,
                                            maxIter: Int(p.maxIter), width: w, height: h, token: token) {
            var m = IterationMap(width: w, height: h, values: g, aux: [], convergence: false,
                                 method: Int(fc_job_method(job)), digits: Int(fc_job_digits(job)))
            m.feat = feat
            m.orbitKey = colors?.orbitKey ?? [0]
            m.gpu = true
            return m
        }
        values.withUnsafeMutableBufferPointer { vb in
            aux.withUnsafeMutableBufferPointer { ab in
                feat.withUnsafeMutableBufferPointer { fb in
                    guard let vp = vb.baseAddress, let ap = ab.baseAddress else { return }
                    let fp = fb.baseAddress
                    DispatchQueue.concurrentPerform(iterations: h) { y in
                        if let token, token.isCancelled { return }
                        fc_job_row2(job, Int32(y), vp + y * w, ap + y * w, stat != 0 ? fp.map { $0 + y * w } : nil)
                        token?.step(of: h)
                    }
                }
            }
        }
        if let token, token.isCancelled { return nil }
        var m = IterationMap(width: w, height: h, values: values, aux: s.convergence ? aux : [], convergence: s.convergence,
                             method: Int(fc_job_method(job)), digits: Int(fc_job_digits(job)))
        m.feat = feat
        m.orbitKey = colors?.orbitKey ?? [0]
        return m
    }

    /// 平滑化反復値 → グラデーション位置
    @inline(__always)
    static func colorPosition(_ v: Float, _ a: Float, convergence: Bool, density: Float, offset: Float, mapping: ColorMapping) -> Float {
        if convergence { return a + offset + v * 0.01 * density }
        let m: Float
        switch mapping {
        case .linear: m = v / 32
        case .sqrt: m = sqrtf(v) / 4
        case .log: m = logf(1 + v) / 1.5
        }
        return m * density + offset
    }

    /// token を渡すと途中で止められる（止めたときは nil）。画面用の描画では必ず渡すこと。
    /// 渡さないと、表示を切り替えても前の着色が終わるまで次の計算が始まらない
    static func colorize(_ map: IterationMap, colors c: ColorSettings, lut: [RGB], phase: Double = 0,
                         token: CancelToken? = nil) -> CGImage? {
        guard var px = colorizePacked(map, colors: c, lut: lut, phase: phase, token: token) else { return nil }
        if c.grain > 0.001 && !map.convergence && !c.method.isPattern {
            px = reduceGrain(px, map: map, colors: c, phase: phase, token: token)
        }
        if let token, token.isCancelled { return nil }
        let n = max(1, map.ss)
        if n == 1 {
            finish(&px, width: map.width, height: map.height, colors: c)
            return makeCGImage(px, map.width, map.height)
        }
        // n×n 画素を平均して縮小（アンチエイリアス）
        let w = map.width / n, h = map.height / n, sw = map.width
        guard w > 0, h > 0 else { return nil }
        var out = [UInt32](repeating: 0, count: w * h)
        let div = UInt32(n * n)
        px.withUnsafeBufferPointer { sb in
            out.withUnsafeMutableBufferPointer { ob in
                guard let sp = sb.baseAddress, let op = ob.baseAddress else { return }
                parallelRows(h, token) { y in
                    for x in 0..<w {
                        var r: UInt32 = 0, g: UInt32 = 0, b: UInt32 = 0
                        for j in 0..<n {
                            let row = (y * n + j) * sw + x * n
                            for i in 0..<n {
                                let p = sp[row + i]
                                r += p & 0xFF; g += (p >> 8) & 0xFF; b += (p >> 16) & 0xFF
                            }
                        }
                        op[y * w + x] = (r / div) | ((g / div) << 8) | ((b / div) << 16) | 0xFF00_0000
                    }
                }
            }
        }
        if let token, token.isCancelled { return nil }
        finish(&out, width: w, height: h, colors: c)
        return makeCGImage(out, w, h)
    }

    /// ざらつきの抑制：色が1画素より細かく変わっている所（カオス的な領域）を、周りの平均の色に近づける
    static func reduceGrain(_ px: [UInt32], map: IterationMap, colors c: ColorSettings, phase: Double,
                            token: CancelToken? = nil) -> [UInt32] {
        let w = map.width, h = map.height
        guard w > 4, h > 4 else { return px }
        let ss = max(1, map.ss), r = ss + 1
        let density = Float(c.density), offset = Float(c.offset + phase), mapping = c.mapping
        let grain = Float(c.grain), ssF = Float(ss) * map.gradScale
        // 横 → 縦の箱ぼかし
        var tmp = [UInt32](repeating: 0, count: w * h)
        var blur = [UInt32](repeating: 0, count: w * h)
        func pass(_ src: UnsafePointer<UInt32>, _ dst: UnsafeMutablePointer<UInt32>, horizontal: Bool) {
            let outer = horizontal ? h : w, inner = horizontal ? w : h
            parallelRows(outer, token) { o in
                var sr = 0, sg = 0, sb = 0, cnt = 0
                @inline(__always) func idx(_ k: Int) -> Int { horizontal ? o * w + k : k * w + o }
                for k in 0..<min(inner, r + 1) { let p = src[idx(k)]; sr += Int(p & 0xFF); sg += Int((p >> 8) & 0xFF); sb += Int((p >> 16) & 0xFF); cnt += 1 }
                for k in 0..<inner {
                    dst[idx(k)] = UInt32(sr / cnt) | (UInt32(sg / cnt) << 8) | (UInt32(sb / cnt) << 16) | 0xFF00_0000
                    let add = k + r + 1, rem = k - r
                    if add < inner { let p = src[idx(add)]; sr += Int(p & 0xFF); sg += Int((p >> 8) & 0xFF); sb += Int((p >> 16) & 0xFF); cnt += 1 }
                    if rem >= 0 { let p = src[idx(rem)]; sr -= Int(p & 0xFF); sg -= Int((p >> 8) & 0xFF); sb -= Int((p >> 16) & 0xFF); cnt -= 1 }
                }
            }
        }
        var out = px
        px.withUnsafeBufferPointer { pb in
            tmp.withUnsafeMutableBufferPointer { tb in
                blur.withUnsafeMutableBufferPointer { bb in
                    out.withUnsafeMutableBufferPointer { ob in
                        map.values.withUnsafeBufferPointer { vb in
                            guard let pp = pb.baseAddress, let tp = tb.baseAddress, let bp = bb.baseAddress,
                                  let op = ob.baseAddress, let vp = vb.baseAddress else { return }
                            pass(pp, tp, horizontal: true)
                            pass(UnsafePointer(tp), bp, horizontal: false)
                            parallelRows(h, token) { y in
                                for x in 0..<w {
                                    let i = y * w + x
                                    let v = vp[i]
                                    if v < 0 { continue }
                                    let p0 = colorPosition(v, 0, convergence: false, density: density, offset: offset, mapping: mapping)
                                    func pos(_ xx: Int, _ yy: Int) -> Float {
                                        let u = vp[min(h - 1, max(0, yy)) * w + min(w - 1, max(0, xx))]
                                        return u < 0 ? p0 : colorPosition(u, 0, convergence: false, density: density, offset: offset, mapping: mapping)
                                    }
                                    let gx = pos(x + 1, y) - pos(x - 1, y), gy = pos(x, y + 1) - pos(x, y - 1)
                                    let g = sqrtf(gx * gx + gy * gy) * 0.5 * ssF      // 色の周期／出力画素
                                    let wgt = grain * min(1, max(0, (g - 0.08) / 0.25))
                                    if wgt <= 0 { continue }
                                    let a = pp[i], b = bp[i]
                                    @inline(__always) func mixc(_ sh: UInt32) -> UInt32 {
                                        UInt32(Float((a >> sh) & 0xFF) * (1 - wgt) + Float((b >> sh) & 0xFF) * wgt)
                                    }
                                    op[i] = mixc(0) | (mixc(8) << 8) | (mixc(16) << 16) | 0xFF00_0000
                                }
                            }
                        }
                    }
                }
            }
        }
        return out
    }

    /// 平面表示用：n×n の細かさで計算する（結果の画像は w×h）
    static func computeAA(_ f: CompiledFormula, settings s: Settings2D, region: Region2D, baseScale: Double,
                          width w: Int, height h: Int, token: CancelToken?, colors: ColorSettings? = nil,
                          maxSamples: Int = 40_000_000) -> IterationMap? {
        var n = max(1, min(4, s.supersample))
        while n > 1 && w * n * h * n > maxSamples { n -= 1 }
        guard var m = compute(f, settings: s, region: region, baseScale: baseScale, width: w * n, height: h * n, token: token, colors: colors) else { return nil }
        m.ss = n
        return m
    }

    /// 標本から百分位数を求める
    private static func percentiles(_ src: [Float], mask: (Int) -> Bool, _ qs: [Double]) -> [Float] {
        var samples: [Float] = []
        let stride = max(1, src.count / 60000)
        samples.reserveCapacity(src.count / stride + 1)
        var i = 0
        while i < src.count {
            if mask(i), src[i].isFinite { samples.append(src[i]) }
            i += stride
        }
        guard !samples.isEmpty else { return qs.map { _ in 0 } }
        samples.sort()
        return qs.map { samples[min(samples.count - 1, max(0, Int($0 * Double(samples.count - 1))))] }
    }

    static func colorizePacked(_ map: IterationMap, colors c: ColorSettings, lut: [RGB], phase: Double = 0,
                               token: CancelToken? = nil, norm given: ColorNorm? = nil,
                               used: ((ColorNorm) -> Void)? = nil) -> [UInt32]? {
        let n = lut.count
        guard n > 0 else { return nil }
        let packedLUT = lut.map { $0.packed }
        let interior = c.interior.packed
        let w = map.width, h = map.height
        var px = [UInt32](repeating: 0, count: w * h)
        let density = Float(c.density), offset = Float(c.offset + phase)
        let mapping = c.mapping, conv = map.convergence
        let nf = Float(n)
        // 軌道統計が今の設定と合っていなければ標準の着色にする
        let statOK = map.feat.count == w * h && map.orbitKey == c.orbitKey
        let method: ColorMethod = (c.method.orbitStat != 0 && !statOK) ? .smooth : c.method
        let values = map.values
        // 軌道統計の値を 0..1 に正規化（対数を取るものは先に変換）
        var featWork = map.feat
        if method == .expSmooth || method == .orbitLength {
            for i in 0..<featWork.count { featWork[i] = logf(1 + max(0, featWork[i])) }
        }
        let feat = featWork
        var fLo: Float = 0, fHi: Float = 1
        if let given {
            fLo = given.lo
            fHi = given.hi
        } else if method.orbitStat != 0 && method != .binary && method != .fieldLines && !method.isPattern {
            let incl = c.interiorByMethod && method.canColorInterior
            let q = percentiles(feat, mask: { incl || values[$0] >= 0 }, [0.01, 0.99])
            fLo = q[0]; fHi = max(q[0] + 1e-6, q[1])
        }
        let lo = fLo, span = fHi - fLo
        // ヒストグラム
        var hist: [Float] = []
        if let given {
            hist = given.histogram
        } else if method == .histogram {
            var smp: [Float] = []
            let stride = max(1, values.count / 100_000)
            var i = 0
            while i < values.count { if values[i] >= 0 { smp.append(values[i]) }; i += stride }
            smp.sort()
            hist = smp
        }
        let histogram = hist
        used?(ColorNorm(lo: fLo, hi: fHi, histogram: hist))
        let gradK = map.gradK
        let ln2: Float = 0.693147
        let la = Float(c.slopeAngle * .pi / 180)
        let lx = -cosf(la) * 0.7, ly = -sinf(la) * 0.7, lz: Float = 0.71
        let slopeK = Float(c.slopeStrength) * 12
        let colorIn = c.interiorByMethod && method.canColorInterior
        // 陰影起伏・等高線（色の位置を高さとみなす）
        let hill = Float(c.hillshade), contours = Float(c.contours)
        let specK = Float(max(0, c.specular)), shinK = Float(min(200, max(1, c.shininess)))
        let cStrength = Float(min(1, max(0, c.contourStrength)))
        // 線の太さ（格子セル）。出力画素より格子が細かい地形モードでは太くして消えないようにする
        let lineW = max(1, map.lineScale)
        let ssF = Float(max(1, map.ss)) * map.gradScale
        var hl = SIMD3<Float>(-cosf(la) * 0.8, -sinf(la) * 0.8, 0.58)
        hl = hl / (hl.x * hl.x + hl.y * hl.y + hl.z * hl.z).squareRoot()
        let hlight = hl
        var hh = SIMD3<Float>(hl.x * 0.5, hl.y * 0.5, hl.z + 1)
        hh = hh / (hh.x * hh.x + hh.y * hh.y + hh.z * hh.z).squareRoot()
        let hhalf = hh
        let doRelief = (hill > 0.001 || contours > 0) && method != .slope && method != .distance && !conv && !method.isPattern
        let patK = Float(max(1, c.patternCells) * (method == .stainedGlass ? 2 : 1))
        let patR = max(1, Int((c.patternLine * Double(max(1, map.ss)) * Double(map.gradK)).rounded()))
        let petalsF = Float(max(2, c.petals)), patSize = Float(max(0.2, c.patternSize))
        px.withUnsafeMutableBufferPointer { buf in
            guard let out = buf.baseAddress else { return }
            values.withUnsafeBufferPointer { vb in
                map.aux.withUnsafeBufferPointer { ab in
                    feat.withUnsafeBufferPointer { fb in
                        histogram.withUnsafeBufferPointer { hb in
                            packedLUT.withUnsafeBufferPointer { lb in
                                guard let vp = vb.baseAddress, let lp = lb.baseAddress else { return }
                                let ap = ab.count == w * h ? ab.baseAddress : nil
                                let fp = fb.baseAddress, hp = hb.baseAddress, hn = hb.count
                                @inline(__always) func look(_ t: Float) -> UInt32 {
                                    var idx = Int(fractf(t) * nf)
                                    if idx >= n { idx = n - 1 }
                                    if idx < 0 { idx = 0 }
                                    return lp[idx]
                                }
                                @inline(__always) func grad(_ x: Int, _ y: Int) -> (Float, Float) {
                                    let i = y * w + x
                                    let c0 = vp[i]
                                    func at(_ xx: Int, _ yy: Int) -> Float {
                                        let v = vp[min(h - 1, max(0, yy)) * w + min(w - 1, max(0, xx))]
                                        return v < 0 ? c0 : v
                                    }
                                    return ((at(x + 1, y) - at(x - 1, y)) * 0.5 * gradK, (at(x, y + 1) - at(x, y - 1)) * 0.5 * gradK)
                                }
                                @inline(__always) func normFeat(_ i: Int) -> Float {
                                    guard let fp else { return 0 }
                                    return min(0.999, max(0, (fp[i] - lo) / span))
                                }
                                parallelRows(h, token) { y in
                                    let row = y * w
                                    for x in 0..<w {
                                        let i = row + x
                                        let v = vp[i]
                                        if v < 0 && !(colorIn) { out[i] = interior; continue }
                                        let base = colorPosition(max(0, v), ap?[i] ?? 0, convergence: conv, density: density, offset: offset, mapping: mapping)
                                        switch method {
                                        case .smooth:
                                            out[i] = conv ? scalePacked(look(base), 1 / (1 + v * 0.05 * density)) : look(base)
                                        case .banded:
                                            out[i] = look(floorf(v) / 24 * density + offset)
                                        case .histogram:
                                            guard let hp, hn > 0 else { out[i] = look(base); break }
                                            var lo = 0, hi = hn
                                            while lo < hi { let m = (lo + hi) >> 1; if hp[m] < v { lo = m + 1 } else { hi = m } }
                                            out[i] = look(Float(lo) / Float(hn) * 0.999 * density + offset)
                                        case .distance:
                                            let (gx, gy) = grad(x, y)
                                            let d = 1 / (ln2 * max(1e-6, sqrtf(gx * gx + gy * gy)))
                                            let t = log2f(1 + d) * 0.12 * density + offset
                                            out[i] = scalePacked(look(t), tanhf(d / 1.5))
                                        case .slope:
                                            let (gx, gy) = grad(x, y)
                                            let k = slopeK / (1 + max(0, v))
                                            let nx = -gx * k, ny = -gy * k
                                            let inv = 1 / sqrtf(nx * nx + ny * ny + 1)
                                            let lam = max(0, (nx * lx + ny * ly + lz) * inv)
                                            out[i] = scalePacked(look(base), 0.3 + 0.95 * lam)
                                        case .binary:
                                            let f = fp?[i] ?? 0
                                            let t = base + (f > 0.5 ? 0.5 : 0)
                                            out[i] = fadeNoise(look(t), look(base), grad(x, y))
                                        case .fieldLines:
                                            let t = (fp?[i] ?? 0) * density + offset
                                            out[i] = fadeNoise(look(t), look(base), grad(x, y))
                                        case .orbitLength:
                                            let t = normFeat(i) * density + offset
                                            out[i] = v < 0 ? look(t) : fadeNoise(look(t), look(base), grad(x, y))
                                        case .stalks:
                                            // 線に近いほど明るい側の色へ
                                            let f = normFeat(i)
                                            out[i] = look(-logf(f * f + 1e-4) * 0.12 * density + offset)
                                        case .stainedGlass, .flowers, .spheres:
                                            guard let fp, v >= 0 else { out[i] = interior; break }
                                            // マス目：反復回数の帯 n × 偏角の区画 s
                                            let ang = fp[i] * patK
                                            let n = Int32(floorf(v)), sct = Int32(floorf(ang))
                                            let (gx, gy) = grad(x, y)
                                            let g = sqrtf(gx * gx + gy * gy) * ssF * patK      // 出力1画素あたりのマス目の数
                                            let bg = look(base)
                                            let t = cellHash(n, sct)
                                            if method == .stainedGlass {
                                                let wgt = min(1, max(0, (0.22 - g) / 0.14))
                                                if wgt <= 0 { out[i] = scalePacked(bg, 0.55); break }
                                                @inline(__always) func cid(_ dx: Int, _ dy: Int) -> Int64 {
                                                    let j = min(h - 1, max(0, y + dy)) * w + min(w - 1, max(0, x + dx))
                                                    let u = vp[j]
                                                    return u < 0 ? -1 : Int64(floorf(u)) * 4096 + Int64(floorf(fp[j] * patK))
                                                }
                                                let r = patR
                                                let edge = cid(r, 0) != cid(-r, 0) || cid(0, r) != cid(0, -r) || cid(r, r) != cid(-r, -r) || cid(r, -r) != cid(-r, r)
                                                var cell: UInt32 = 0xFF05_0505
                                                if !edge {
                                                    let fr = v - floorf(v)
                                                    cell = scalePacked(look(t + offset), (0.7 + 0.4 * cellHash(sct &+ 7, n &* 3)) * (0.8 + 0.35 * sinf(fr * .pi)))
                                                }
                                                out[i] = mixPacked(scalePacked(bg, 0.55), cell, wgt)
                                            } else {
                                                let wgt = min(1, max(0, (0.12 - g) / 0.08))
                                                let dim = scalePacked(bg, 0.6)
                                                if wgt <= 0 { out[i] = dim; break }
                                                let px = (ang - floorf(ang) - 0.5) * 2 / patSize, py = (v - floorf(v) - 0.5) * 2 / patSize
                                                let r = sqrtf(px * px + py * py)
                                                if method == .flowers {
                                                    let th = atan2f(py, px) + t * 6.2832
                                                    let cs = abs(cosf(th * petalsF * 0.5))
                                                    let e = r / (0.3 + 0.7 * powf(cs, 0.7))
                                                    if e >= 1 { out[i] = dim; break }
                                                    var fc: UInt32
                                                    if r < 0.2 { fc = scalePacked(look(t + 0.5 + offset), 1.25) }          // 花芯
                                                    else { fc = scalePacked(look(t + offset), 0.45 + 0.75 * (1 - e) + 0.15 * cs) }
                                                    if e > 0.86 || (r >= 0.2 && r < 0.24) { fc = scalePacked(fc, 0.25) }       // 縁取り
                                                    out[i] = mixPacked(bg, fc, wgt)
                                                } else {
                                                    if r >= 1 { out[i] = dim; break }
                                                    let nz = sqrtf(1 - r * r)
                                                    let lit = 0.2 + 0.75 * max(0, -0.5 * px - 0.55 * py + 0.67 * nz)
                                                    let sp = powf(max(0, -0.3 * px - 0.35 * py + 0.89 * nz), 40) * 0.8
                                                    let fc = addPacked(scalePacked(look(t + offset), lit * (0.6 + 0.4 * min(1, nz / 0.3))), sp)
                                                    out[i] = mixPacked(bg, fc, wgt)
                                                }
                                            }
                                        default:
                                            out[i] = look(normFeat(i) * density + offset)
                                        }
                                        if doRelief && v >= 0 {
                                            // 隣の画素との色位置の差（内部に接する所は傾き 0）
                                            func pos(_ xx: Int, _ yy: Int) -> Float {
                                                let u = vp[min(h - 1, max(0, yy)) * w + min(w - 1, max(0, xx))]
                                                return u < 0 ? base : colorPosition(u, 0, convergence: false, density: density, offset: offset, mapping: mapping)
                                            }
                                            let gx = (pos(x + 1, y) - pos(x - 1, y)) * 0.5 * ssF
                                            let gy = (pos(x, y + 1) - pos(x, y - 1)) * 0.5 * ssF
                                            let g = sqrtf(gx * gx + gy * gy)
                                            var mul: Float = 1, add: Float = 0
                                            if hill > 0.001 {
                                                let kx = -gx * 6, ky = -gy * 6
                                                let inv = 1 / sqrtf(kx * kx + ky * ky + 1)
                                                let lam = (kx * hlight.x + ky * hlight.y + hlight.z) * inv
                                                mul = min(1.8, max(0.15, 1 + hill * (lam / hlight.z - 1)))
                                                let sp = max(0, (kx * hhalf.x + ky * hhalf.y + hhalf.z) * inv)
                                                add = powf(sp, shinK) * hill * specK * 255
                                            }
                                            if contours > 0 {
                                                // 等高線。線の間隔（格子セル）を見て、
                                                // 線幅の1.5倍より詰まったら線を出さない（全面が暗くなるのを防ぐ）
                                                let spacing = 1 / max(1e-6, g * contours)
                                                let fade = min(1, max(0, (spacing - 1.5 * lineW) / (2 * lineW)))
                                                if fade > 0 {
                                                    let f = fractf(base * contours)
                                                    let d = min(f, 1 - f) * spacing      // 線までの距離（格子セル）
                                                    if d < lineW { mul *= 1 - cStrength * fade * (1 - d / lineW) }
                                                }
                                            }
                                            let p0 = out[i]
                                            let r = min(255, Float(p0 & 0xFF) * mul + add)
                                            let gg = min(255, Float((p0 >> 8) & 0xFF) * mul + add)
                                            let b = min(255, Float((p0 >> 16) & 0xFF) * mul + add)
                                            out[i] = UInt32(r) | (UInt32(gg) << 8) | (UInt32(b) << 16) | 0xFF00_0000
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        if let token, token.isCancelled { return nil }
        return px
    }

    /// 仕上げ：明るさ・コントラスト・彩度・ガンマをかけ、最後に階調の段差を散らす。
    /// 画像ができあがったあとに1回だけ通すので、どの着色方式でも同じように効く
    static func finish(_ px: inout [UInt32], width: Int, height: Int, colors c: ColorSettings) {
        let ex = Float(c.exposure), ct = Float(c.contrast), sa = Float(c.saturation)
        let gm = Float(min(4, max(0.2, c.gamma)))
        let needsTone = abs(ex) > 0.001 || abs(ct) > 0.001 || abs(sa) > 0.001 || abs(gm - 1) > 0.001
        guard needsTone || c.dither else { return }
        let gain = powf(2, ex)
        // 8×8 の規則的な散らし（バンディングが縞に見えないように）
        let bayer: [Float] = [0, 32, 8, 40, 2, 34, 10, 42, 48, 16, 56, 24, 50, 18, 58, 26,
                              12, 44, 4, 36, 14, 46, 6, 38, 60, 28, 52, 20, 62, 30, 54, 22,
                              3, 35, 11, 43, 1, 33, 9, 41, 51, 19, 59, 27, 49, 17, 57, 25,
                              15, 47, 7, 39, 13, 45, 5, 37, 63, 31, 55, 23, 61, 29, 53, 21]
        px.withUnsafeMutableBufferPointer { bp in
            guard let p = bp.baseAddress else { return }
            DispatchQueue.concurrentPerform(iterations: height) { y in
                for x in 0..<width {
                    let i = y * width + x
                    let v = p[i]
                    var r = Float(v & 0xFF) / 255, g = Float((v >> 8) & 0xFF) / 255, b = Float((v >> 16) & 0xFF) / 255
                    if needsTone {
                        r *= gain; g *= gain; b *= gain
                        if abs(ct) > 0.001 {
                            @inline(__always) func curve(_ t: Float) -> Float {
                                let u = min(1, max(0, t))
                                let s = u * u * (3 - 2 * u)
                                return u + (s - u) * ct
                            }
                            r = curve(r); g = curve(g); b = curve(b)
                        }
                        if abs(sa) > 0.001 {
                            let l = 0.299 * r + 0.587 * g + 0.114 * b
                            let k = 1 + sa
                            r = l + (r - l) * k; g = l + (g - l) * k; b = l + (b - l) * k
                        }
                        if abs(gm - 1) > 0.001 {
                            r = powf(max(0, r), 1 / gm); g = powf(max(0, g), 1 / gm); b = powf(max(0, b), 1 / gm)
                        }
                    }
                    var dz: Float = 0
                    if c.dither { dz = (bayer[(y & 7) * 8 + (x & 7)] / 64 - 0.5) / 255 }
                    @inline(__always) func pack(_ t: Float) -> UInt32 {
                        UInt32(min(255, max(0, (t + dz) * 255 + 0.5)))
                    }
                    p[i] = pack(r) | (pack(g) << 8) | (pack(b) << 16) | 0xFF00_0000
                }
            }
        }
    }

    /// マス目ごとの乱数（0..1）
    @inline(__always)
    static func cellHash(_ a: Int32, _ b: Int32) -> Float {
        var x = UInt32(bitPattern: a) &* 73856093 ^ UInt32(bitPattern: b) &* 19349663
        x = (x ^ (x >> 13)) &* 1274126177
        x ^= x >> 16
        return Float(x & 0xFFFF) / 65535
    }

    @inline(__always)
    static func mixPacked(_ a: UInt32, _ b: UInt32, _ t: Float) -> UInt32 {
        if t >= 1 { return b }
        if t <= 0 { return a }
        @inline(__always) func ch(_ sh: UInt32) -> UInt32 { UInt32(Float((a >> sh) & 0xFF) * (1 - t) + Float((b >> sh) & 0xFF) * t) }
        return ch(0) | (ch(8) << 8) | (ch(16) << 16) | 0xFF00_0000
    }

    @inline(__always)
    static func addPacked(_ a: UInt32, _ add: Float) -> UInt32 {
        let d = add * 255
        @inline(__always) func ch(_ sh: UInt32) -> UInt32 { UInt32(min(255, Float((a >> sh) & 0xFF) + d)) }
        return ch(0) | (ch(8) << 8) | (ch(16) << 16) | 0xFF00_0000
    }

    /// 境界付近で値が乱れる方式は、標準の色へなめらかに切り替える
    @inline(__always)
    static func fadeNoise(_ a: UInt32, _ b: UInt32, _ g: (Float, Float)) -> UInt32 {
        let s = sqrtf(g.0 * g.0 + g.1 * g.1)
        let wa = min(1, max(0, 1.6 - s * 1.2))
        if wa >= 1 { return a }
        if wa <= 0 { return b }
        func ch(_ p: UInt32, _ sh: UInt32) -> Float { Float((p >> sh) & 0xFF) }
        let r = UInt32(ch(a, 0) * wa + ch(b, 0) * (1 - wa))
        let gg = UInt32(ch(a, 8) * wa + ch(b, 8) * (1 - wa))
        let bb = UInt32(ch(a, 16) * wa + ch(b, 16) * (1 - wa))
        return r | (gg << 8) | (bb << 16) | 0xFF00_0000
    }

    @inline(__always)
    static func scalePacked(_ p: UInt32, _ s: Float) -> UInt32 {
        let r = UInt32(min(255, max(0, Float(p & 0xFF) * s)))
        let g = UInt32(min(255, max(0, Float((p >> 8) & 0xFF) * s)))
        let b = UInt32(min(255, max(0, Float((p >> 16) & 0xFF) * s)))
        return r | (g << 8) | (b << 16) | 0xFF00_0000
    }
}
