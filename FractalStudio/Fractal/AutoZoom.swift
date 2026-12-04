import Foundation
import CoreGraphics

// =====================================================================
//  連続ズームの自動生成
//
//  1. 計算式・着色方式・配色をランダムに選ぶ
//  2. 画面を粗く計算して「集合の境界ぞい（内部に落ちない）で模様が細かい所」を探し、
//     そこへ少しずつ中心を寄せながら拡大していく経路（キーフレーム列）を作る
//  3. 最後はミニマンデルブロのきわに着地するように重みを変える
//  4. 動画は緩急（ゆっくり始まって加速し、波のように速度が揺れる）を付けて書き出す
// =====================================================================

/// 動画の進み方
enum ZoomDirection: String, CaseIterable, Identifiable, Codable {
    case inward = "ズームイン"
    case outward = "ズームアウト"
    case roundTrip = "イン → アウト（往復）"
    case both = "イン・アウトを2本"
    var id: String { rawValue }
    /// 1回の書き出しで動画を2本作る
    var isPair: Bool { self == .both }
}

/// 自動生成の設定
struct AutoZoomSettings: Equatable {
    /// 10^n 倍まで拡大する
    var depthExponent: Double = 8
    /// 計算式をランダムに選ぶ
    var randomFormula = true
    /// 着色方式・配色をランダムに選ぶ
    var randomColor = true
    /// 終わりはミニマンデルブロのきわに着地させる
    var minibrotLanding = true
    /// 0 なら毎回ちがう絵になる。同じ数を入れると同じ絵が再現できる
    var seed: Int = 0
    /// 探索に使う粗い画面の横画素数（多いほど丁寧だが遅い）
    var probeWidth: Int = 64
    /// 1ステップあたりの拡大率（小さいほど経路がなめらか）
    var stepFactor: Double = 2.6
    /// 最深部へ中心を固定してまっすぐ寄る（試験中：途中が黒い面になりやすい）
    var centered = false
    /// 深さに合わせて動画の長さを決める（1秒あたりの拡大率を一定に保つ）
    var fitDuration = true
    /// 1秒あたり何桁拡大するか（参考動画はおよそ 0.1〜0.2）
    var decadesPerSecond: Double = 0.25
    /// ニュートン法でミニマンデルブロの核を探し、そこへまっすぐ寄る（参考動画と同じ見え方）
    var useNucleus = true
    /// これより周期の大きい核は使わない（周期が大きいほど1コマの計算が重い）
    var maxPeriod: Int = 20000
    /// 最後にミニ集合が画面の 1/K の幅に見えるようにする
    var landingFill: Double = 25
    /// 反復回数を周期の何倍にするか（少ないと黒い点々が出る）
    var iterPerPeriod: Double = 20
    /// なめらかな面に等高線を入れる（拡大の動きが目で追えるようになる）
    var useContours = true
}

enum AutoZoom {

    /// 乱数（種が 0 なら毎回ちがう絵になる）。SplitMix64 は Common/Noise.swift の実装
    static func makeRNG(seed: Int) -> SplitMix64 {
        SplitMix64(seed: seed > 0 ? UInt64(seed) : UInt64.random(in: 1...UInt64.max))
    }

    // MARK: - 自動生成で選ぶ計算式

    struct ZoomFormula {
        let name: String
        let formula: String
        let z0: String
        let julia: Bool
        let region: Region2D
        let weight: Double
    }

    /// 深い拡大まで模様が続くことを確かめた式だけを候補にする。
    /// バーニングシップ・ケルティック・ジュリア型は深部が砂嵐や平坦になりやすいので
    /// 自動のくじ引きからは外してある（手で選んだときは探索自体は働く）
    static let formulas: [ZoomFormula] = [
        ZoomFormula(name: T("マンデルブロ集合"), formula: "z^2 + c", z0: "0", julia: false,
                    region: Region2D(-0.6, 0, 3.6), weight: 5.0),
        ZoomFormula(name: T("トリコーン（マンデルバー）"), formula: "conj(z)^2 + c", z0: "0", julia: false,
                    region: Region2D(-0.3, 0, 4), weight: 1.5),
        ZoomFormula(name: T("マルチブロ 3次"), formula: "z^3 + c", z0: "0", julia: false,
                    region: Region2D(0, 0, 3.2), weight: 2.0),
        ZoomFormula(name: T("マルチブロ 4次"), formula: "z^4 + c", z0: "0", julia: false,
                    region: Region2D(0, 0, 3.0), weight: 1.5),
        ZoomFormula(name: T("マルチブロ 5次"), formula: "z^5 + c", z0: "0", julia: false,
                    region: Region2D(0, 0, 3.0), weight: 1.5),
    ]

    /// 動画向きの着色方式（ヒストグラム均等化はコマごとに色が変わってちらつくので外す）
    static let methods: [(ColorMethod, Double)] = [
        (.smooth, 3.0), (.stripe, 1.6), (.tia, 1.4), (.curvature, 1.0), (.expSmooth, 1.0),
        (.distance, 1.2), (.fieldLines, 0.8), (.orbitLength, 0.8), (.pointTrap, 0.8),
        (.stalks, 0.8), (.ringTrap, 0.6), (.stainedGlass, 0.7), (.flowers, 0.5), (.spheres, 0.4),
    ]

    // MARK: - 時間の緩急

    /// 0…1 の時間を、ゆっくり始まり → 加速 → 波のように揺れる進み方に変える
    /// - Parameters:
    ///   - dynamics: 速度の揺れの強さ（0 で一定、1 近くで一瞬止まりかける）
    ///   - pulses: 揺れの回数
    static func warp(_ t: Double, dynamics: Double, pulses: Int) -> Double {
        let x = min(1, max(0, t))
        let s = x * x * (3 - 2 * x)
        var u = x + (s - x) * 0.65                 // 出だしと終わりをなめらかに
        let d = min(0.92, max(0, dynamics))
        if d > 0.001 && pulses > 0 {
            let k = 2 * Double.pi * Double(pulses)
            u += d * sin(k * u) / k                // 速度に波（逆戻りしない範囲）
        }
        return min(1, max(0, u))
    }

    /// 書き出す1コマが経路上のどこかを返す（方向・往復・緩急をまとめて処理）
    static func timeline(frame: Int, total: Int, direction: ZoomDirection, pass: Int,
                         dynamics: Double, pulses: Int) -> Double {
        timeline(frameTime: Double(frame), total: total, direction: direction, pass: pass,
                 dynamics: dynamics, pulses: pulses)
    }

    /// コマとコマの間（モーションブラー用）も指定できる版
    static func timeline(frameTime: Double, total: Int, direction: ZoomDirection, pass: Int,
                         dynamics: Double, pulses: Int) -> Double {
        let n = max(1, total - 1)
        let t = min(1, max(0, frameTime / Double(n)))
        switch direction {
        case .inward:
            return warp(t, dynamics: dynamics, pulses: pulses)
        case .outward:
            return 1 - warp(t, dynamics: dynamics, pulses: pulses)
        case .roundTrip:
            let u = t < 0.5 ? t * 2 : (1 - t) * 2
            return warp(u, dynamics: dynamics, pulses: max(1, pulses / 2))
        case .both:
            let w = warp(t, dynamics: dynamics, pulses: pulses)
            return pass == 0 ? w : 1 - w
        }
    }

    // MARK: - 拡大先の探索

    struct Target: Equatable {
        var dx: Double      // 横幅を 1 としたときの中心からのずれ
        var dy: Double
    }

    /// 経路（キーフレーム列）を作る。先頭が全体表示、最後が最深部
    /// - Parameter videoWidth: 書き出す動画の横画素数（1画素の細かさで砂嵐を判定するのに使う）
    static func findPath(formula f: CompiledFormula, settings s: Settings2D, start: Region2D,
                         baseScale: Double, aspect: Double, videoWidth: Int, options o: AutoZoomSettings,
                         rng: inout SplitMix64, token: CancelToken?,
                         progress: ((Double) -> Void)? = nil) -> [Region2D] {
        let pw = max(32, min(160, o.probeWidth))
        let ph = max(20, Int(Double(pw) / max(0.3, aspect)))
        let depth = max(0.5, o.depthExponent)
        let target = start.scale / pow(10, depth)
        let step = max(1.4, o.stepFactor)
        let zoomW = max(320, videoWidth)
        var path = [start]
        var pixelDetail = [1.0]        // 各段の「動画の画素で見たときの細かさ」
        var cur = start
        var avoid: Target?
        var steps = 0
        var fails = 0

        while cur.scale > target && steps < 600 {
            steps += 1
            if token?.isCancelled == true { break }
            let ps = probeSettings(s, scale: cur.scale, base: baseScale)
            guard let m = FormulaEngine.compute(f, settings: ps, region: cur, baseScale: baseScale,
                                                width: pw, height: ph, token: token) else { break }
            let itMax = Double(ps.effectiveIter(scale: cur.scale, baseScale: baseScale))
            let prog = log(start.scale / cur.scale) / max(1e-9, log(start.scale / target))
            let mini = o.minibrotLanding ? 1.6 * max(0, prog - 0.55) / 0.45 : 0
            guard let t = pickTarget(values: m.values, w: pw, h: ph, itMax: itMax,
                                     minibrot: mini, avoid: avoid, rng: &rng) else {
                if path.count > 1 {          // 行き止まり：1つ戻ってやり直す
                    path.removeLast()
                    cur = path[path.count - 1]
                    avoid = nil
                    continue
                }
                break
            }
            let dg = cur.digits + 8
            let next = Region2D(cx: BigNum.offset(cur.cx, t.dx * cur.scale, digits: dg),
                                cy: BigNum.offset(cur.cy, t.dy * cur.scale, digits: dg),
                                scale: cur.scale / step)
            let ps2 = probeSettings(s, scale: next.scale, base: baseScale)
            guard let m2 = FormulaEngine.compute(f, settings: ps2, region: next, baseScale: baseScale,
                                                 width: pw, height: ph, token: token) else { break }
            let q = quality(m2.values)
            // 動画の1画素の細かさで中央をのぞき、砂嵐・のっぺりを見分ける
            let zoomRegion = Region2D(cx: next.cx, cy: next.cy, scale: next.scale * 48 / Double(zoomW))
            var ps3 = probeSettings(s, scale: next.scale, base: baseScale)
            ps3.autoIter = false        // 反復回数は動画1コマと同じにそろえる
            ps3.maxIter = ps2.effectiveIter(scale: next.scale, baseScale: baseScale)
            guard let m3 = FormulaEngine.compute(f, settings: ps3, region: zoomRegion, baseScale: baseScale,
                                                 width: 48, height: 48, token: token) else { break }
            let px = quality(m3.values).detail
            // 真っ黒（内部に落ちた）／のっぺり／砂嵐なら選び直す
            if q.interior > 0.78 || q.detail < 0.10 || px > 1.0 || px < 0.04 {
                avoid = t
                fails += 1
                if fails > 25 { break }     // これ以上きれいな拡大先が無い
                continue
            }
            avoid = nil
            fails = 0
            path.append(next)
            pixelDetail.append(px)
            cur = next
            progress?(min(1, prog))
        }
        // のっぺりした所で終わらないように、見ごたえの無い末尾を落とす
        while path.count > 2, let last = pixelDetail.last, last < 0.12 {
            path.removeLast()
            pixelDetail.removeLast()
        }
        if o.centered { return centeredPath(path, start: start) }
        return path
    }

    /// 探した最深部へ「中心を固定したまま」寄る経路にする。
    /// 画面の中心がずっと同じ点なので、模様が中心から放射状に開いていく
    /// （参考にした深いズーム動画はどれもこの形）
    static func centeredPath(_ path: [Region2D], start: Region2D) -> [Region2D] {
        guard let last = path.last, path.count >= 2 else { return path }
        return [Region2D(cx: last.cx, cy: last.cy, scale: start.scale), last]
    }

    /// 探索用の設定（画素ごとの標本は1つ、反復回数には上限を付ける）
    private static func probeSettings(_ s: Settings2D, scale: Double, base: Double) -> Settings2D {
        var p = s
        p.supersample = 1
        if s.effectiveIter(scale: scale, baseScale: base) > 60000 {
            p.autoIter = false
            p.maxIter = 60000
        }
        return p
    }

    /// 画面の様子。detail は「脱出した画素だけ」で測る（集合の内部を混ぜると値が水増しされる）
    private static func quality(_ v: [Float]) -> (interior: Double, detail: Double) {
        guard !v.isEmpty else { return (1, 0) }
        var inside = 0, out = 0
        var sum = 0.0, sum2 = 0.0
        for x in v {
            let d = Double(x)
            if d < 0 { inside += 1; continue }
            let l = log1p(d)
            out += 1
            sum += l
            sum2 += l * l
        }
        let frac = Double(inside) / Double(v.count)
        guard out > 10 else { return (frac, 0) }
        let n = Double(out)
        let mean = sum / n
        return (frac, (max(sum2 / n - mean * mean, 0)).squareRoot())
    }

    /// 次に寄っていく画素を選ぶ
    ///   ・集合の内部は選ばない（拡大しても真っ黒にならない）
    ///   ・まわりに内部が3割ほどある＝境界ぞいを好む
    ///   ・反復回数のばらつきが大きい＝模様が細かい所を好む
    ///   ・画面の端は選ばない（拡大中に目標が画面から外れない）
    ///   ・上位の候補から重み付きの抽選（毎回ちがう経路になる）
    static func pickTarget(values: [Float], w: Int, h: Int, itMax: Double, minibrot: Double,
                           avoid: Target?, edge: Double = 0.34, rng: inout SplitMix64) -> Target? {
        let n = w * h
        guard n > 0, values.count >= n else { return nil }
        var inside = [Double](repeating: 0, count: n)
        var lv = [Double](repeating: 0, count: n)
        for i in 0..<n {
            let v = Double(values[i])
            inside[i] = v < 0 ? 1 : 0
            lv[i] = log1p(max(v < 0 ? itMax : v, 0))
        }
        let r = 2
        let inFrac = boxMean(inside, w, h, r)
        let wide = boxMean(inside, w, h, r * 3)
        let mean = boxMean(lv, w, h, r)
        let sq = boxMean(lv.map { $0 * $0 }, w, h, r)
        var sd = [Double](repeating: 0, count: n)
        var sdMax = 1e-9
        for i in 0..<n {
            sd[i] = (max(sq[i] - mean[i] * mean[i], 0)).squareRoot()
            sdMax = max(sdMax, sd[i])
        }
        let aspect = Double(h) / Double(w)
        let logIt = log1p(max(itMax, 2))
        var cands: [(score: Double, target: Target)] = []
        cands.reserveCapacity(n / 2)
        for y in 0..<h {
            let gy = (0.5 - (Double(y) + 0.5) / Double(h)) * aspect
            if abs(gy) > edge * aspect { continue }
            for x in 0..<w {
                let i = y * w + x
                if values[i] < 0 { continue }
                let gx = (Double(x) + 0.5) / Double(w) - 0.5
                if abs(gx) > edge { continue }
                if let a = avoid {
                    let d = (gx - a.dx) * (gx - a.dx) + (gy - a.dy) * (gy - a.dy)
                    if d < 0.0036 { continue }
                }
                let bell = exp(-pow((inFrac[i] - 0.30) / 0.24, 2))
                let blob = min(max((inFrac[i] - 0.05) / 0.25, 0), 1) * min(max((0.55 - wide[i]) / 0.35, 0), 1)
                let high = min(max(lv[i] / logIt, 0), 1)     // 反復回数が多い＝入り組んだ所
                let dist2 = (gx * gx + gy * gy) / (edge * edge)
                let score = bell + 1.15 * (sd[i] / sdMax) + high - 0.35 * dist2 + minibrot * blob
                cands.append((score, Target(dx: gx, dy: gy)))
            }
        }
        guard !cands.isEmpty else { return nil }
        cands.sort { $0.score > $1.score }
        let k = min(12, cands.count)
        let lo = cands[k - 1].score
        var weights = [Double]()
        var total = 0.0
        for i in 0..<k {
            let ww = pow(cands[i].score - lo + 0.05, 2)
            weights.append(ww)
            total += ww
        }
        var pick = Double.random(in: 0..<total, using: &rng)
        for i in 0..<k {
            pick -= weights[i]
            if pick <= 0 { return cands[i].target }
        }
        return cands[0].target
    }

    /// 半径 r の移動平均（端は端の値を繰り返す）
    private static func boxMean(_ src: [Double], _ w: Int, _ h: Int, _ r: Int) -> [Double] {
        var tmp = [Double](repeating: 0, count: w * h)
        var out = [Double](repeating: 0, count: w * h)
        let d = Double(2 * r + 1)
        for y in 0..<h {
            let row = y * w
            var sum = 0.0
            for x in -r...r { sum += src[row + min(w - 1, max(0, x))] }
            for x in 0..<w {
                tmp[row + x] = sum / d
                sum += src[row + min(w - 1, x + r + 1)] - src[row + min(w - 1, max(0, x - r))]
            }
        }
        for x in 0..<w {
            var sum = 0.0
            for y in -r...r { sum += tmp[min(h - 1, max(0, y)) * w + x] }
            for y in 0..<h {
                out[y * w + x] = sum / d
                sum += tmp[min(h - 1, y + r + 1) * w + x] - tmp[min(h - 1, max(0, y - r)) * w + x]
            }
        }
        return out
    }

    // MARK: - ランダムなパラメータ

    struct AutoChoice {
        var settings: Settings2D
        var colors: ColorSettings
        var gradient: GradientPalette
        var start: Region2D
        var colorCycle: Double
        var formulaName: String
        var colorName: String
    }

    static func randomize(current: Settings2D, colors c0: ColorSettings, gradient g0: GradientPalette,
                          region r0: Region2D, options o: AutoZoomSettings,
                          rng: inout SplitMix64) -> AutoChoice {
        var s = current
        var start = r0
        var fname = T("現在の式")
        if o.randomFormula {
            let fm = formulas[weightedIndex(formulas.map { $0.weight }, rng: &rng)]
            s.formula = fm.formula
            s.z0 = fm.z0
            s.julia = fm.julia
            s.convergence = false
            s.bailout = 1000
            start = fm.region
            fname = fm.name
        }
        s.autoIter = true
        s.maxIter = min(4000, max(400, Int(380 + 36 * o.depthExponent)))
        s.precision = .auto

        var c = c0
        var g = g0
        var cycle = 0.0
        var cname = T("現在の配色")
        if o.randomColor {
            let m = methods[weightedIndex(methods.map { $0.1 }, rng: &rng)].0
            c.method = m
            switch m {
            case .stripe:
                s.bailout = 1e5
                c.stripeDensity = Double.random(in: 2...8, using: &rng)
            case .tia, .curvature, .fieldLines:
                s.bailout = 1e4
            default:
                break
            }
            if m.usesTrap {
                let a = Double.random(in: 0..<(2 * Double.pi), using: &rng)
                let rr = Double.random(in: 0...0.6, using: &rng)
                c.trapX = cos(a) * rr
                c.trapY = sin(a) * rr
                c.trapRadius = Double.random(in: 0.2...0.8, using: &rng)
            }
            c.mapping = .log
            c.density = Double.random(in: 0.35...1.2, using: &rng)
            c.offset = Double.random(in: 0...1, using: &rng)
            // 4割くらいは陰影を強めにして、金属のような立体感のある見た目にする
            c.hillshade = m.isPattern ? 0
                : (Double.random(in: 0...1, using: &rng) < 0.4 ? Double.random(in: 0.55...1.0, using: &rng)
                                                               : Double.random(in: 0...0.45, using: &rng))
            // 参考動画のように、なめらかな面に細い線を重ねる（動きが目で追えるようになる）
            if m.isPattern {
                c.contours = 0
            } else {
                // 線（拡大の動きが目で追えるようになる）。切れば入れない
                if o.useContours {
                    let dice = Double.random(in: 0...1, using: &rng)
                    c.contours = dice < 0.75 ? Int.random(in: 6...22, using: &rng) : Int.random(in: 3...5, using: &rng)
                    c.contourStrength = Double.random(in: 0.3...0.75, using: &rng)
                } else {
                    c.contours = 0
                }
            }
            c.grain = 0.7
            if m.isPattern {
                c.patternCells = Int.random(in: 1...3, using: &rng)
                c.petals = Int.random(in: 5...9, using: &rng)
                c.patternSize = Double.random(in: 0.75...0.95, using: &rng)
            }
            g = GradientPalette.presets[Int.random(in: 0..<GradientPalette.presets.count, using: &rng)]
            if Double.random(in: 0...1, using: &rng) < 0.75 {
                c.interior = .black
            } else {
                let lut = g.lut(64)
                let base = lut[Int.random(in: 0..<lut.count, using: &rng)]
                c.interior = RGB(base.r * 0.25, base.g * 0.25, base.b * 0.25)
            }
            // 色はゆっくり流す（参考動画もゆっくり循環している）
            cycle = (Bool.random(using: &rng) ? 1 : -1) * Double.random(in: 0.015...0.08, using: &rng)
            cname = "\(T(m.name))／\(T(g.name))"
        }
        return AutoChoice(settings: s, colors: c, gradient: g, start: start,
                          colorCycle: cycle, formulaName: fname, colorName: cname)
    }

    /// ジュリア型の定数 c を、同じ式のマンデルブロ集合の境界のすぐ内側から選ぶ
    /// （境界ぞいの c ほど模様が入り組んだジュリア集合になる）
    static func juliaConstant(formula f: CompiledFormula, settings s: Settings2D,
                              rng: inout SplitMix64, token: CancelToken?) -> (Double, Double)? {
        var ms = s
        ms.julia = false
        ms.autoIter = false
        ms.maxIter = 400
        ms.supersample = 1
        let w = 120, h = 80
        // マンデルブロ型として描いたときの全体が入る広さ（バーニングシップ等も入る）
        let r = Region2D(-0.4, 0.3, 4.4)
        guard let m = FormulaEngine.compute(f, settings: ms, region: r, baseScale: r.scale,
                                            width: w, height: h, token: token) else { return nil }
        var cands: [(Double, Double)] = []
        for y in 1..<(h - 1) {
            for x in 1..<(w - 1) {
                let i = y * w + x
                guard m.values[i] < 0 else { continue }
                var touches = false
                for dy in -1...1 {
                    for dx in -1...1 where m.values[i + dy * w + dx] >= 0 { touches = true }
                }
                guard touches else { continue }
                let ox = ((Double(x) + 0.5) / Double(w) - 0.5) * r.scale + r.cxDouble
                let oy = (0.5 - (Double(y) + 0.5) / Double(h)) * r.scale * Double(h) / Double(w) + r.cyDouble
                cands.append((ox, oy))
            }
        }
        guard !cands.isEmpty else { return nil }
        return cands[Int.random(in: 0..<cands.count, using: &rng)]
    }

    private static func weightedIndex(_ weights: [Double], rng: inout SplitMix64) -> Int {
        let total = weights.reduce(0, +)
        guard total > 0 else { return 0 }
        var x = Double.random(in: 0..<total, using: &rng)
        for (i, w) in weights.enumerated() {
            x -= w
            if x <= 0 { return i }
        }
        return weights.count - 1
    }
}
