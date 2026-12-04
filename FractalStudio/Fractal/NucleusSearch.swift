import Foundation

// =====================================================================
//  核探索（ニュートン法）
//
//  マンデルブロ集合の中には、同じ形の小さな集合（ミニマンデルブロ）が
//  いくらでも埋まっている。その「中心」＝核は、周期 p の点
//      z_p(c) = 0
//  を満たす c で、ニュートン法で正確に求められる。
//  参考動画のズームが画面の中心から放射状に開いて見えるのは、
//  この核に向かってまっすぐ寄っているため。
//
//  手順
//   1. 箱の4隅の軌道を追い、像が原点を囲む最初の回数＝箱の中の核の最小周期（C 側）
//   2. ニュートン法で核の座標を多倍長で求める（C 側）
//   3. 核のまわりのミニ集合の大きさを見積もる（C 側）
//   4. 求めた核の近くで、さらに周期の大きい（＝小さい）核を探す、を繰り返して
//      目的の深さまで降りていく（この章の chain）
// =====================================================================

struct Nucleus {
    var cx: String
    var cy: String
    var period: Int
    /// ミニ集合の大きさ（全体を 1 としたときの倍率）の常用対数
    var sizeLog10: Double
    /// 全体の大きさ baseScale に対して「何倍の拡大か」
    func magnitude(base: Double) -> Double { base / (10.0 * pow(10, sizeLog10)) }
    /// ミニ集合が画面の 1/K の幅に見える表示範囲
    func scale(K: Double = 10) -> Double { K * pow(10, sizeLog10) }
}

enum NucleusSearch {

    /// 中心 (cx, cy)・半径 radius の正方形の中にある最小周期の核を求める
    static func find(cx: String, cy: String, radius: Double, power: Int,
                     maxPeriod: Int = 2_000_000, token: CancelToken?) -> Nucleus? {
        var bufX = [CChar](repeating: 0, count: 2048)
        var bufY = [CChar](repeating: 0, count: 2048)
        var sizeLog = 0.0
        var angle = 0.0
        let period = bufX.withUnsafeMutableBufferPointer { bx -> Int32 in
            bufY.withUnsafeMutableBufferPointer { by -> Int32 in
                fc_nucleus_find(cx, cy, radius, Int32(power), Int32(maxPeriod),
                                bx.baseAddress, by.baseAddress, Int32(bx.count),
                                &sizeLog, &angle, token?.cPointer)
            }
        }
        guard period > 0 else { return nil }
        let sx = bufX.withUnsafeBufferPointer { p in p.baseAddress.map { String(cString: $0) } ?? "" }
        let sy = bufY.withUnsafeBufferPointer { p in p.baseAddress.map { String(cString: $0) } ?? "" }
        // 10^sizeLog が倍精度で表せる範囲（0 になると倍率が無限大になる）
        guard !sx.isEmpty, !sy.isEmpty, sizeLog.isFinite, sizeLog < -0.3, sizeLog > -290 else { return nil }
        return Nucleus(cx: sx, cy: sy, period: Int(period), sizeLog10: sizeLog)
    }

    /// 核から核へ乗り継いで、目的の深さまで降りていく
    /// - Parameters:
    ///   - start: 探し始める場所（全体表示）
    ///   - depth: 10^depth 倍まで
    ///   - maxPeriod: これより周期が大きい核は使わない（周期が大きいほど計算が重い）
    static func chain(power: Int, start: Region2D, seed region0: Region2D, depth: Double,
                      maxPeriod: Int, rng: inout SplitMix64, token: CancelToken?,
                      progress: ((Double, String) -> Void)? = nil) -> [Nucleus] {
        var found: [Nucleus] = []
        // その核に着地したときの倍率（10^何倍か）
        let reachOf: (Nucleus) -> Double = { log10(start.scale) - log10($0.scale()) }
        let tooDeep = depth + 1.0
        // 入口：境界ぞいの点のまわりで最初の核を探す。
        // 1か所・1つの半径では見つからないことがあるので、半径と場所を変えて粘る
        var entry: Nucleus?
        let radii: [Double] = [0.3, 0.18, 0.1, 0.055, 0.03]
        search: for r in radii {
            for jitter in 0..<3 {
                if token?.isCancelled == true { break search }
                var px = region0.cx, py = region0.cy
                if jitter > 0 {
                    let dg = region0.digits + 8
                    px = BigNum.offset(px, Double.random(in: -0.25...0.25, using: &rng) * region0.scale, digits: dg)
                    py = BigNum.offset(py, Double.random(in: -0.25...0.25, using: &rng) * region0.scale, digits: dg)
                }
                if let n = find(cx: px, cy: py, radius: region0.scale * r,
                                power: power, maxPeriod: min(maxPeriod, 8_000), token: token) {
                    // 入口でいきなり目標より深い核に当たることがある。
                    // そのときは覚えておくだけにして、もっと浅い（大きい）核を探し続ける
                    if entry == nil || reachOf(n) < reachOf(entry!) { entry = n }
                    if reachOf(n) <= tooDeep { break search }
                }
            }
        }
        guard var cur = entry else { return [] }
        found.append(cur)
        let baseLog = log10(start.scale)

        for _ in 0..<24 {
            if token?.isCancelled == true { break }
            let reached = baseLog - log10(cur.scale())
            progress?(min(1, max(0, reached / max(1, depth))),
                      String(format: T("周期 %d ／ ×%.3g"), cur.period, pow(10, reached)))
            if reached >= depth { break }
            let size = pow(10, cur.sizeLog10)
            var best: Nucleus?
            // 今の核のすぐ外側を見て、もっと周期の大きい（＝小さい）核を拾う
            for attempt in 0..<40 {
                if token?.isCancelled == true { break }
                let r = size * Double.random(in: 1.2...3.0, using: &rng)
                let th = Double.random(in: 0..<(2 * Double.pi), using: &rng)
                let dg = Int(-cur.sizeLog10 * 3) + 60
                let px = BigNum.offset(cur.cx, r * cos(th), digits: dg)
                let py = BigNum.offset(cur.cy, r * sin(th), digits: dg)
                guard let n = find(cx: px, cy: py, radius: r * Double.random(in: 0.15...0.4, using: &rng),
                                   power: power, maxPeriod: maxPeriod, token: token) else { continue }
                guard n.period > cur.period, n.sizeLog10 < cur.sizeLog10 - 0.8 else { continue }
                guard reachOf(n) <= tooDeep else { continue }     // 目標より深い所へは降りない
                // 一番大きい（＝降り方がゆるやかな）ものを選ぶ
                if best == nil || n.sizeLog10 > best!.sizeLog10 { best = n }
                if attempt > 10, best != nil { break }
            }
            guard let next = best else { break }
            cur = next
            found.append(cur)
        }
        return found
    }

    /// 目的の深さに一番近い段を選ぶ（1段の降り幅が大きいので、行き過ぎた段は使わない）
    static func pick(_ levels: [Nucleus], baseScale: Double, depth: Double, K: Double) -> Nucleus? {
        guard !levels.isEmpty else { return nil }
        let reach = { (n: Nucleus) in log10(baseScale) - log10(n.scale(K: K)) }
        let under = levels.filter { reach($0) <= depth + 0.75 }
        let pool = under.isEmpty ? levels : under
        return pool.min { abs(reach($0) - depth) < abs(reach($1) - depth) }
    }

    /// z^d + c の形かどうかを調べ、その指数 d を返す（核探索はこの形のときだけ使える）
    static func power(of s: Settings2D) -> Int? {
        guard !s.julia else { return nil }
        let z0 = s.z0.replacingOccurrences(of: " ", with: "")
        guard z0 == "0" || z0.isEmpty else { return nil }
        var t = s.formula.lowercased().replacingOccurrences(of: " ", with: "")
        t = t.replacingOccurrences(of: "z*z", with: "z^2")
        guard t.hasSuffix("+c") else { return nil }
        let head = String(t.dropLast(2))
        if head == "z^2" || head == "z²" { return 2 }
        guard head.hasPrefix("z^") else { return nil }
        guard let d = Int(head.dropFirst(2)), d >= 2, d <= 8 else { return nil }
        return d
    }
}
