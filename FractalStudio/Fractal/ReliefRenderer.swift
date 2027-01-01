import Foundation
import CoreGraphics
import simd

/// 地形のまわりに置く、粗くて広い地形 1 枚。C に渡す場所が動かないように、自分でメモリを持つ
final class ReliefLayer {
    var c: fc_hf_layer
    let height, color, ao, blockMax: UnsafeMutableBufferPointer<Float>

    init(_ d: ReliefData, layout l: fc_hf_layer) {
        func copy(_ a: [Float]) -> UnsafeMutableBufferPointer<Float> {
            let b = UnsafeMutableBufferPointer<Float>.allocate(capacity: a.count)
            _ = b.initialize(from: a)
            return b
        }
        height = copy(d.height)
        color = copy(d.color)
        ao = copy(d.ao)
        blockMax = copy(d.blockMax)
        c = l
        c.height = UnsafePointer(height.baseAddress)
        c.color = UnsafePointer(color.baseAddress)
        c.ao = UnsafePointer(ao.baseAddress)
        c.blockMax = UnsafePointer(blockMax.baseAddress)
    }

    deinit {
        height.deallocate()
        color.deallocate()
        ao.deallocate()
        blockMax.deallocate()
    }
}

/// 2D フラクタルの反復値を高さに変換した地形データ
final class ReliefData {
    let gw: Int
    let gh: Int
    var height: [Float]
    var color: [Float]
    var ao: [Float]
    var blockMax: [Float]
    let blockSize = 16
    let region: Region2D

    /// どの設定から作ったか（FractalModel が作り直しの要否を見分けるのに使う）
    var version = 0
    /// すぐに出すための粗い地形か
    var coarse = false

    /// 高さと色の基準。見えている所だけを細かく作り直すときに、全体とそろえるために使う
    struct Stats {
        var vmin: Float = 0
        var p90: Float = 1
        var p995: Float = 1
        var xmax: Float = 1
        var lref: Float = 1
        var color = ColorNorm()
    }
    var stats = Stats()
    // 全体の一部だけを細かくした地形のときの、置き場所（ワールド座標）
    var x0: Float = 0
    var z0: Float = 0
    var cell: Float = 0
    /// 見えている所だけの細かい地形（いちばん手前）のときの、その奥に続く細かい地形
    var behind: [ReliefLayer] = []
    /// まわりの地形（内側から順。画面いっぱいに描かないときは空）
    var outer: [ReliefLayer] = []

    init(gw: Int, gh: Int, region: Region2D, height: [Float], color: [Float]) {
        self.gw = gw
        self.gh = gh
        self.region = region
        self.height = height
        self.color = color
        ao = [Float](repeating: 1, count: gw * gh)
        blockMax = [Float](repeating: 0, count: Int(fc_hf_block_count(Int32(gw), Int32(gh), 16)))
    }
}

enum ReliefRenderer {
    /// 反復マップと配色から高さ・色を作る
    /// token を渡すと途中で止められる（止めたときは nil）
    static func build(map: IterationMap, packedColors: [UInt32], settings r: ReliefSettings, region: Region2D,
                      lut: [RGB], tintRange: Float = 1,
                      contours: Int = 0, contourStrength: Double = 0, lineScale: Float = 1,
                      token: CancelToken? = nil, norm: ColorNorm = ColorNorm(), base: ReliefData? = nil) -> ReliefData? {
        let gw = map.width, gh = map.height
        // 一部だけの細かい地形では、隣との差が小さく出るぶんを戻す
        let gradK = map.gradK
        var st = base?.stats ?? ReliefData.Stats()
        if base == nil { st.color = norm }
        let vals = map.values
        /// 高さの配列を行ごとに並列で書き換える
        func eachRow(_ a: inout [Float], _ body: (Int, UnsafeMutablePointer<Float>, UnsafePointer<Float>) -> Void) {
            a.withUnsafeMutableBufferPointer { ab in
                vals.withUnsafeBufferPointer { vb in
                    guard let ap = ab.baseAddress, let vp = vb.baseAddress else { return }
                    parallelRows(gh, token) { y in body(y, ap, vp) }
                }
            }
        }
        var stopped: Bool { token?.isCancelled ?? false }
        // 外側の値の分布（間引いた標本）
        var samples: [Float] = []
        samples.reserveCapacity(65536)
        let stride = max(1, (gw * gh) / 65536)
        var i = 0
        while i < gw * gh {
            let v = vals[i]
            if v >= 0 { samples.append(v) }
            i += stride
        }
        samples.sort()
        func q(_ p: Double) -> Float { samples.isEmpty ? 1 : samples[min(samples.count - 1, Int(Double(samples.count - 1) * p))] }
        if base == nil {
            st.vmin = samples.first ?? 0
            st.p90 = max(st.vmin + 1e-3, q(0.90))
            st.p995 = max(st.vmin + 1e-3, q(0.995))
        }
        let vmin = st.vmin, p90 = st.p90, p995 = st.p995
        let interior = Float(r.interior)
        let steep = Float(max(0.1, r.steepness))
        var h = [Float](repeating: 0, count: gw * gh)
        switch r.mapping {
        case .potential:
            // ポテンシャル G = log|z|/2^n に基づく高さ 1 - G^k（境界に近いほど高く、上は細かな凹凸の台地になる）
            let den = logf(1 + (p90 - vmin))
            let top = 1 - expf(-steep * logf(1 + (p995 - vmin) * 4) / den)
            let invert = r.invert
            eachRow(&h) { y, hp, vp in
                for k in (y * gw)..<((y + 1) * gw) {
                    let v = vp[k]
                    if v < 0 { hp[k] = interior; continue }
                    let x = logf(1 + max(0, v - vmin)) / den
                    var t = (1 - expf(-steep * x)) / max(1e-3, top)
                    t = min(1, max(0, t))
                    hp[k] = invert ? 1 - t : t
                }
            }
        case .distance:
            // 距離推定：d ≈ 1 / (ln2·|∇ν|)（セル単位）。境界に近いほど高い
            var dist = [Float](repeating: 0, count: gw * gh)
            eachRow(&dist) { y, dp, vp in
                for x in 0..<gw {
                    let k = y * gw + x
                    let v = vp[k]
                    if v < 0 { dp[k] = 0; continue }
                    func at(_ xx: Int, _ yy: Int) -> Float {
                        let u = vp[min(gh - 1, max(0, yy)) * gw + min(gw - 1, max(0, xx))]
                        return u < 0 ? v + 8 : u
                    }
                    let gx = (at(x + 1, y) - at(x - 1, y)) * 0.5, gy = (at(x, y + 1) - at(x, y - 1)) * 0.5
                    let slope = sqrtf(gx * gx + gy * gy) * gradK
                    dp[k] = 1 / (0.693147 * max(1e-5, slope))
                }
            }
            if stopped { return nil }
            var ds = Swift.stride(from: 0, to: dist.count, by: max(1, dist.count / 65536)).map { dist[$0] }
            ds.sort()
            let dref = max(1, ds.isEmpty ? 1 : ds[Int(Double(ds.count - 1) * 0.9)])
            if base == nil { st.lref = logf(1 + dref) }
            let lref = st.lref
            let invert = r.invert, dd = dist
            eachRow(&h) { y, hp, vp in
                for k in (y * gw)..<((y + 1) * gw) {
                    if vp[k] < 0 { hp[k] = interior; continue }
                    var t = 1 - min(1, logf(1 + dd[k]) / lref)
                    t = powf(t, 1 / steep * 2.2)
                    hp[k] = invert ? 1 - t : t
                }
            }
        default:
            // 上位 0.5% を基準にし、それより上は対数で緩やかに伸ばして最大で割る（頭打ちで平らにならない）
            let span = max(1e-3, p995 - vmin)
            var rowMax = [Float](repeating: 1, count: gh)      // 行ごとの最大。あとでまとめる
            eachRow(&rowMax) { y, mp, vp in
                var m: Float = 1
                for k in (y * gw)..<((y + 1) * gw) where vp[k] >= 0 {
                    var x = (vp[k] - vmin) / span
                    if x > 1 { x = 1 + 0.35 * logf(x) }
                    if x > m { m = x }
                }
                mp[y] = m
            }
            if base == nil { st.xmax = rowMax.max() ?? 1 }
            let xmax = st.xmax, mapping = r.mapping, invert = r.invert
            eachRow(&h) { y, hp, vp in
                for k in (y * gw)..<((y + 1) * gw) {
                    let v = vp[k]
                    if v < 0 { hp[k] = interior; continue }
                    var x = max(0, (v - vmin) / span)
                    if x > 1 { x = 1 + 0.35 * logf(x) }
                    x /= xmax
                    var t: Float
                    switch mapping {
                    case .linear: t = x
                    case .log: t = logf(1 + x * 30) / logf(31)
                    case .sqrt: t = sqrtf(x)
                    default: t = 1 - expf(-x * 2.5 * steep / 2.2)
                    }
                    t = min(1, max(0, t))
                    hp[k] = invert ? 1 - t : t
                }
            }
        }
        if stopped { return nil }
        // 色付けは尖りを抑える前の高さで（色の境目が変わらないように）
        let hTint = h
        // 尖りの抑制：3×3 の中央値に近づける（針のような1点だけの突起を消す）
        if r.despike > 0 {
            let passes = 1 + Int(r.despike * 2.5)
            let a = Float(min(1, r.despike * 1.2))
            for _ in 0..<passes where !stopped { h = medianBlend(h, gw, gh, a) }
        }
        // 傾斜の上限：周りより突き出た点を「周りの最低値＋上限」までに抑える
        if r.maxSlope > 0 {
            let worldW: Float = 2
            let cellW = worldW / Float(base?.gw ?? gw) / gradK
            let d = Float(r.maxSlope) * cellW / max(0.01, Float(r.heightScale))
            // 遠くの地形はマスが粗い。そのままだと、細い突起の幅がマスの大きさまで太り、
            // 上限（マスの幅 × 傾斜）も上がるので、奥へ行くほど高くそびえて見える。
            // 3 マスより細い突起は、全体の地形の細かさで作ってから粗くしたときと同じ高さにそろえる（係数は比べて決めた）
            if gradK < 0.9, !r.isPrevious {
                h = capThinPeaks(h, gw, gh, d * gradK * min(1.5, max(1, 0.25 + 0.25 / gradK)))
            }
            for _ in 0..<6 where !stopped { h = limitPeaks(h, gw, gh, d) }
        }
        // 頂上を丸める：高い所ほど高低差を圧縮
        if r.topRound > 0 {
            // 膝より上の高低差を縮める（中ほどの高さは持ち上げない）
            let knee: Float = 0.6, c = Float(r.topRound)
            for q in 0..<h.count where h[q] > knee {
                let t = (h[q] - knee) / (1 - knee)
                let soft = t / (1 + c * 3 * t) * (1 + c * 3) * 0.5 + t * 0.5   // なだらかに
                h[q] = knee + (1 - knee) * min(t, soft) * (1 - 0.7 * c)
            }
        }
        // 平滑化
        if r.smoothing > 0 { h = boxBlur(h, gw, gh, r.smoothing) }
        if r.terraces > 0 {
            let k = Float(r.terraces)
            for q in 0..<h.count { h[q] = floorf(h[q] * k) / k }
        }
        if stopped { return nil }
        // 色（線形 RGB）
        var col = [Float](repeating: 0, count: gw * gh * 3)
        let tint = Float(r.heightTint)
        let wireStep = r.wireframe > 0 ? max(2, gw / r.wireframe) : 0
        eachRow(&col) { y, cp, _ in
            for x in 0..<gw {
                let k = y * gw + x
                let p = packedColors[k]
                var c = RGB(Float(p & 0xFF) / 255, Float((p >> 8) & 0xFF) / 255, Float((p >> 16) & 0xFF) / 255)
                if tint > 0 && !lut.isEmpty {
                    let li = min(lut.count - 1, max(0, Int(hTint[k] * tintRange * Float(lut.count - 1))))
                    c = c.mix(lut[li], tint)
                }
                var l = c.linear
                if wireStep > 0, x % wireStep == 0 || y % wireStep == 0 { l = RGB(l.r * 0.25, l.g * 0.25, l.b * 0.25) }
                cp[3 * k] = l.r
                cp[3 * k + 1] = l.g
                cp[3 * k + 2] = l.b
            }
        }
        if stopped { return nil }
        // 柱状化：ブロック単位で平均
        if r.columns && r.columnSize > 1 {
            let bs = r.columnSize
            var by = 0
            while by < gh {
                var bx = 0
                while bx < gw {
                    var sh: Float = 0, sr: Float = 0, sg: Float = 0, sb: Float = 0, cnt: Float = 0
                    for y in by..<min(gh, by + bs) {
                        for x in bx..<min(gw, bx + bs) {
                            let k = y * gw + x
                            sh += h[k]; sr += col[3 * k]; sg += col[3 * k + 1]; sb += col[3 * k + 2]; cnt += 1
                        }
                    }
                    let gap = Float(r.columnGap)
                    for y in by..<min(gh, by + bs) {
                        for x in bx..<min(gw, bx + bs) {
                            let k = y * gw + x
                            // 柱の間に溝を作る
                            let edge = (x == bx || y == by) && gap > 0
                            h[k] = edge ? sh / cnt * (1 - gap) : sh / cnt
                            col[3 * k] = sr / cnt; col[3 * k + 1] = sg / cnt; col[3 * k + 2] = sb / cnt
                        }
                    }
                    bx += bs
                }
                by += bs
            }
        }
        // 等高線：地形の高さに沿って線を引く。
        // 色付け（高さで色付け）の後に掛けるので、その設定で線が消えることがない
        if contours > 0 && contourStrength > 0.001 {
            let n = Float(contours)
            let lw = max(1, lineScale)
            let cS = Float(min(1, max(0, contourStrength)))
            let hh = h
            eachRow(&col) { y, cp, vp in
                let ym = max(0, y - 1) * gw, yp = min(gh - 1, y + 1) * gw, yc = y * gw
                for x in 0..<gw {
                    let k = yc + x
                    if vp[k] < 0 { continue }            // 集合の内部には線を引かない
                    let gx = (hh[yc + min(gw - 1, x + 1)] - hh[yc + max(0, x - 1)]) * 0.5
                    let gy = (hh[yp + x] - hh[ym + x]) * 0.5
                    let grad = sqrtf(gx * gx + gy * gy)
                    // 線の間隔（格子セル）。線幅の1.5倍より詰まったら引かない（全面が暗くなるのを防ぐ）
                    let spacing = 1 / max(1e-6, grad * n)
                    let fade = min(1, max(0, (spacing - 1.5 * lw) / (2 * lw)))
                    if fade <= 0 { continue }
                    let f = hh[k] * n - floorf(hh[k] * n)
                    let d2 = min(f, 1 - f) * spacing
                    if d2 >= lw { continue }
                    let mul = 1 - cS * fade * (1 - d2 / lw)
                    cp[3 * k] *= mul
                    cp[3 * k + 1] *= mul
                    cp[3 * k + 2] *= mul
                }
            }
        }
        if stopped { return nil }
        let d = ReliefData(gw: gw, gh: gh, region: region, height: h, color: col)
        d.stats = st
        if base != nil { return d }          // 残りは buildWindow で、全体の地形に合わせて仕上げる
        d.height.withUnsafeBufferPointer { hb in
            d.blockMax.withUnsafeMutableBufferPointer { bb in
                fc_hf_build_blocks(Int32(gw), Int32(gh), hb.baseAddress, Int32(d.blockSize), bb.baseAddress)
            }
            d.ao.withUnsafeMutableBufferPointer { ab in
                fc_hf_compute_ao(Int32(gw), Int32(gh), hb.baseAddress, Float(r.heightScale), Float(r.ao), ab.baseAddress)
            }
        }
        return d
    }

    /// 3×3 中央値との混合
    static func medianBlend(_ src: [Float], _ w: Int, _ h: Int, _ a: Float) -> [Float] {
        var out = src
        src.withUnsafeBufferPointer { sb in
            out.withUnsafeMutableBufferPointer { ob in
                guard let sp = sb.baseAddress, let op = ob.baseAddress else { return }
                DispatchQueue.concurrentPerform(iterations: h) { y in
                    var buf = [Float](repeating: 0, count: 9)
                    for x in 0..<w {
                        var n = 0
                        for dy in -1...1 {
                            let yy = min(h - 1, max(0, y + dy))
                            for dx in -1...1 {
                                let xx = min(w - 1, max(0, x + dx))
                                buf[n] = sp[yy * w + xx]; n += 1
                            }
                        }
                        buf.sort()
                        let v = sp[y * w + x]
                        op[y * w + x] = v + (buf[4] - v) * a
                    }
                }
            }
        }
        return out
    }

    /// 3 マスより細い突起を、まわりの高さ + rise までに抑える
    static func capThinPeaks(_ src: [Float], _ w: Int, _ h: Int, _ rise: Float) -> [Float] {
        var low = src, out = src
        src.withUnsafeBufferPointer { sb in
            low.withUnsafeMutableBufferPointer { lb in
                out.withUnsafeMutableBufferPointer { ob in
                    guard let sp = sb.baseAddress, let lp = lb.baseAddress, let op = ob.baseAddress else { return }
                    DispatchQueue.concurrentPerform(iterations: h) { y in
                        fc_hf_extreme_rows(Int32(w), Int32(h), sp, 0, lp, Int32(y), Int32(y + 1))
                    }
                    DispatchQueue.concurrentPerform(iterations: h) { y in
                        fc_hf_extreme_rows(Int32(w), Int32(h), lp, 1, op, Int32(y), Int32(y + 1))
                        for k in (y * w)..<((y + 1) * w) { op[k] = min(sp[k], op[k] + rise) }
                    }
                }
            }
        }
        return out
    }

    /// 周囲8点の最小値 + d を超える点を下げる
    static func limitPeaks(_ src: [Float], _ w: Int, _ h: Int, _ d: Float) -> [Float] {
        var out = src
        src.withUnsafeBufferPointer { sb in
            out.withUnsafeMutableBufferPointer { ob in
                guard let sp = sb.baseAddress, let op = ob.baseAddress else { return }
                DispatchQueue.concurrentPerform(iterations: h) { y in
                    for x in 0..<w {
                        var mn = Float.greatestFiniteMagnitude
                        for dy in -1...1 {
                            let yy = y + dy
                            if yy < 0 || yy >= h { continue }
                            for dx in -1...1 {
                                let xx = x + dx
                                if (dx == 0 && dy == 0) || xx < 0 || xx >= w { continue }
                                mn = min(mn, sp[yy * w + xx])
                            }
                        }
                        let k = y * w + x
                        if sp[k] > mn + d { op[k] = mn + d }
                    }
                }
            }
        }
        return out
    }

    static func boxBlur(_ src: [Float], _ w: Int, _ h: Int, _ r: Int) -> [Float] {
        var a = src
        var b = src
        for _ in 0..<2 {
            for y in 0..<h {
                var acc: Float = 0
                for k in -r...r { acc += a[y * w + min(w - 1, max(0, k))] }
                for x in 0..<w {
                    b[y * w + x] = acc / Float(2 * r + 1)
                    acc += a[y * w + min(w - 1, x + r + 1)] - a[y * w + max(0, x - r)]
                }
            }
            for x in 0..<w {
                var acc: Float = 0
                for k in -r...r { acc += b[min(h - 1, max(0, k)) * w + x] }
                for y in 0..<h {
                    a[y * w + x] = acc / Float(2 * r + 1)
                    acc += b[min(h - 1, y + r + 1) * w + x] - b[max(0, y - r) * w + x]
                }
            }
        }
        return a
    }

    /// まわりの地形を描画の設定に入れる（d が生きている間だけ使える）
    static func setOuter(_ p: inout fc_hf_params, _ d: ReliefData) {
        guard d.outer.count == 3 else { return }
        p.nOuter = 3
        p.outer = (d.outer[0].c, d.outer[1].c, d.outer[2].c)
    }

    /// まわりの地形の縁をなじませて仕上げる
    static func finishOuter(_ d: ReliefData, settings r: ReliefSettings) {
        guard d.outer.count == 3 else { return }
        defer { withExtendedLifetime(d) {} }
        var p = fc_hf_params()
        p.gw = Int32(d.gw)
        p.gh = Int32(d.gh)
        p.blockSize = Int32(d.blockSize)
        p.heightScale = Float(r.heightScale)
        setOuter(&p, d)
        d.height.withUnsafeBufferPointer { hb in
            d.color.withUnsafeBufferPointer { cb in
                p.height = hb.baseAddress
                p.color = cb.baseAddress
                for k in [2, 1, 0] {
                    let o = d.outer[k]
                    fc_hf_finish_outer(&p, Int32(k), Float(r.ao), o.height.baseAddress, o.color.baseAddress, o.ao.baseAddress)
                    fc_hf_build_blocks(o.c.gw, o.c.gh, o.c.height, Int32(d.blockSize), o.blockMax.baseAddress)
                }
            }
        }
    }

    static func makeParams(_ d: ReliefData, settings r: ReliefSettings, camera cam: Camera3D) -> fc_hf_params {
        var p = fc_hf_params()
        p.gw = Int32(d.gw)
        p.gh = Int32(d.gh)
        p.blockSize = Int32(d.blockSize)
        p.heightScale = Float(r.heightScale)
        p.columns = r.columns ? 1 : 0
        let b = cam.basis()
        p.camPos = (Float(b.pos.x), Float(b.pos.y), Float(b.pos.z))
        setOuter(&p, d)
        d.height.withUnsafeBufferPointer { fc_hf_lift_camera(&p, $0.baseAddress) }
        p.camFwd = (Float(b.fwd.x), Float(b.fwd.y), Float(b.fwd.z))
        p.camRight = (Float(b.right.x), Float(b.right.y), Float(b.right.z))
        p.camUp = (Float(b.up.x), Float(b.up.y), Float(b.up.z))
        p.tanHalf = Float(tan(cam.fov * .pi / 360))
        let az = r.lightAzimuth * .pi / 180, el = r.lightElevation * .pi / 180
        let L = simd_normalize(SIMD3<Double>(cos(el) * sin(az), sin(el), cos(el) * cos(az)))
        p.light = (Float(L.x), Float(L.y), Float(L.z))
        p.sunColor = (1.0, 0.96, 0.88)
        p.ambient = 0.55
        p.diffuse = 1.0
        p.specular = Float(r.specular)
        p.shininess = Float(r.shininess)
        p.normalEps = Float(0.5 + r.shadeSoftness * 3.5)
        p.shadows = r.shadows ? 1 : 0
        p.fill = Float(r.fillLight)
        p.brightness = Float(r.brightnessGain)
        p.fogDensity = Float(r.fog) / Float(max(0.05, cam.distance))
        let top = r.bgTop.linear, bot = r.bgBottom.linear
        p.fogColor = (bot.r, bot.g, bot.b)
        p.bgTop = (top.r, top.g, top.b)
        p.bgBottom = (bot.r, bot.g, bot.b)
        p.sunGlow = 0
        p.waterOn = r.water ? 1 : 0
        p.waterLevel = Float(r.waterLevel)
        p.waterDeep = (0.01, 0.05, 0.12)
        p.waterShallow = (0.05, 0.25, 0.35)
        p.sideDarken = 0.3
        p.supersample = r.supersample ? 2 : 1
        return p
    }

    // MARK: - 見えている所だけの細かい地形

    /// いまのカメラで細かい地形を置く範囲。手前から奥へ 3 枚まで。要らなければ空
    static func planWindows(_ d: ReliefData, settings r: ReliefSettings, camera: Camera3D, width W: Int, height H: Int,
                            maxCells: Double) -> [fc_hf_window] {
        guard r.refines, W > 0, H > 0 else { return [] }
        defer { withExtendedLifetime(d) {} }
        let base = makeParams(d, settings: r, camera: camera)
        let want = Double(W) * Double(H) * r.detail * r.detail
        let behind = min(maxCells, want, Double(RenderBudget.outerCells) * 2) * 0.6
        var wins: [fc_hf_window] = []
        d.height.withUnsafeBufferPointer { hb in
            d.color.withUnsafeBufferPointer { cb in
                d.blockMax.withUnsafeBufferPointer { bb in
                    var p = base
                    p.height = hb.baseAddress
                    p.color = cb.baseAddress
                    p.blockMax = bb.baseAddress
                    while wins.count < (r.fillsView ? 3 : 1) {
                        var win = fc_hf_window()
                        let cells = wins.isEmpty ? min(maxCells, 1.2 * want) : behind
                        let found = wins.withUnsafeBufferPointer {
                            fc_hf_plan_window(&p, Int32(W), Int32(H), Float(max(0.25, r.detail)), cells, 8192, $0.baseAddress, Int32($0.count), &win)
                        }
                        if found == 0 { break }
                        wins.append(win)
                    }
                }
            }
        }
        return wins
    }

    /// 前に作った細かい地形 w が、この範囲にそのまま使えるか
    static func fits(_ w: ReliefData, _ wins: [fc_hf_window]) -> Bool {
        func ok(_ gw: Int, _ gh: Int, _ x0: Float, _ z0: Float, _ cell: Float, _ win: fc_hf_window) -> Bool {
            guard cell < win.cell * 1.3, cell > win.cell * 0.5, x0 <= win.core.0, z0 <= win.core.1 else { return false }
            return x0 + cell * Float(gw) >= win.core.2 && z0 + cell * Float(gh) >= win.core.3
        }
        guard let first = wins.first, w.behind.count >= wins.count - 1, ok(w.gw, w.gh, w.x0, w.z0, w.cell, first) else { return false }
        return zip(w.behind, wins.dropFirst()).allSatisfy { ok(Int($0.c.gw), Int($0.c.gh), $0.c.x0, $0.c.z0, $0.c.cell, $1) }
    }

    /// 細かい地形を 1 枚、描画の設定に足す
    private static func addWindow(_ p: inout fc_hf_params, _ l: fc_hf_layer) {
        switch p.nWin {
        case 0: p.win.0 = l
        case 1: p.win.1 = l
        case 2: p.win.2 = l
        default: return
        }
        p.nWin += 1
    }

    /// 細かい地形の縁をその下（奥の細かい地形 behind があればそれも）になじませ、谷の暗さを求めて仕上げる
    static func finishWindow(_ w: ReliefData, _ plan: fc_hf_window, base d: ReliefData, behind: [ReliefLayer],
                             settings r: ReliefSettings, camera: Camera3D) {
        var win = plan
        w.x0 = win.x0
        w.z0 = win.z0
        w.cell = win.cell
        w.behind = behind
        defer { withExtendedLifetime(d) {} }
        defer { withExtendedLifetime(behind) {} }
        var bp = makeParams(d, settings: r, camera: camera)
        for l in behind { addWindow(&bp, l.c) }
        let done = bp
        d.height.withUnsafeBufferPointer { hb in
            d.color.withUnsafeBufferPointer { cb in
                d.blockMax.withUnsafeBufferPointer { bb in
                    var p = done
                    p.height = hb.baseAddress
                    p.color = cb.baseAddress
                    p.blockMax = bb.baseAddress
                    w.height.withUnsafeMutableBufferPointer { wh in
                        w.color.withUnsafeMutableBufferPointer { wc in
                            w.ao.withUnsafeMutableBufferPointer { wa in
                                fc_hf_finish_window(&p, &win, Float(r.ao), wh.baseAddress, wc.baseAddress, wa.baseAddress)
                            }
                        }
                    }
                }
            }
        }
        w.height.withUnsafeBufferPointer { hb in
            w.blockMax.withUnsafeMutableBufferPointer { bb in
                fc_hf_build_blocks(Int32(w.gw), Int32(w.gh), hb.baseAddress, Int32(w.blockSize), bb.baseAddress)
            }
        }
    }

    /// 細かい地形があれば、描画の設定に足してから body を呼ぶ
    private static func withWindow(_ w: ReliefData?, _ base: fc_hf_params, _ body: (fc_hf_params) -> Void) {
        guard let w, base.columns == 0 else { body(base); return }
        defer { withExtendedLifetime(w) {} }
        w.height.withUnsafeBufferPointer { hb in
            w.color.withUnsafeBufferPointer { cb in
                w.ao.withUnsafeBufferPointer { ab in
                    w.blockMax.withUnsafeBufferPointer { bb in
                        var p = base
                        addWindow(&p, fc_hf_layer(height: hb.baseAddress, color: cb.baseAddress, ao: ab.baseAddress, blockMax: bb.baseAddress,
                                                  gw: Int32(w.gw), gh: Int32(w.gh), x0: w.x0, z0: w.z0, cell: w.cell))
                        for l in w.behind { addWindow(&p, l.c) }
                        body(p)
                    }
                }
            }
        }
    }

    /// 描画（行並列）
    /// window：見えている所だけの細かい地形。samples：1 画素を n×n 点で描くときの n（0 なら設定どおり）
    /// draft：下見用。1 画素 1 点で描く（なめらかさの設定がオンでも 4 分の 1 の時間で済む）
    static func render(_ d: ReliefData, settings r: ReliefSettings, camera: Camera3D, width W: Int, height H: Int,
                       token: CancelToken?, draft: Bool = false, window: ReliefData? = nil, samples: Int = 0) -> CGImage? {
        var out = [UInt32](repeating: 0xFF00_0000, count: W * H)
        defer { withExtendedLifetime(d) {} }
        var base = makeParams(d, settings: r, camera: camera)
        if samples > 0, !r.isClassic { base.supersample = Int32(samples) }
        if draft { base.supersample = 1 }
        let start = base
        withWindow(window, start) { base in
        d.height.withUnsafeBufferPointer { hb in
            d.color.withUnsafeBufferPointer { cb in
                d.ao.withUnsafeBufferPointer { ab in
                    d.blockMax.withUnsafeBufferPointer { bb in
                        out.withUnsafeMutableBufferPointer { ob in
                            guard let op = ob.baseAddress else { return }
                            var p = base
                            p.height = hb.baseAddress
                            p.color = cb.baseAddress
                            p.ao = ab.baseAddress
                            p.blockMax = bb.baseAddress
                            let pp = p
                            DispatchQueue.concurrentPerform(iterations: H) { y in
                                if let token, token.isCancelled { return }
                                var local = pp
                                fc_hf_render_rows(&local, Int32(W), Int32(H), Int32(y), Int32(y + 1), op + y * W)
                                token?.step(of: H)
                            }
                        }
                    }
                }
            }
        }
        }
        if let token, token.isCancelled { return nil }
        return makeCGImage(out, W, H)
    }

    /// 画面上の点に当たる地形の位置（ワールド座標）
    static func pick(_ d: ReliefData, settings r: ReliefSettings, camera: Camera3D, width W: Int, height H: Int,
                     u: Double, v: Double) -> SIMD3<Double>? {
        var t: Float = -1
        defer { withExtendedLifetime(d) {} }
        let base = makeParams(d, settings: r, camera: camera)
        d.height.withUnsafeBufferPointer { hb in
            d.color.withUnsafeBufferPointer { cb in
                d.blockMax.withUnsafeBufferPointer { bb in
                    var p = base
                    p.height = hb.baseAddress
                    p.color = cb.baseAddress
                    p.blockMax = bb.baseAddress
                    t = fc_hf_pick(&p, Int32(W), Int32(H), Float(u), Float(v))
                }
            }
        }
        guard t > 0 else { return nil }
        let dir = camera.rayDirection(u: u, v: v, aspect: Double(W) / Double(H))
        return SIMD3(Double(base.camPos.0), Double(base.camPos.1), Double(base.camPos.2)) + dir * Double(t)
    }

    /// ワールド座標 (x, z) → 2D の複素平面上の位置（中心からのずれ）
    static func worldToComplexOffset(_ d: ReliefData, x: Double, z: Double) -> (dx: Double, dy: Double) {
        let A = Double(d.gw) / Double(d.gh)
        let u = (x / A + 1) / 2, v = (z + 1) / 2
        let spanY = d.region.scale * Double(d.gh) / Double(d.gw)
        return ((u - 0.5) * d.region.scale, (0.5 - v) * spanY)
    }

    static var defaultCamera: Camera3D {
        Camera3D(tx: 0, ty: 0, tz: 0.05, distance: 2.5, yaw: 0, pitch: 0.62, fov: 45)
    }
}
