import Foundation
import CoreGraphics

/// ブッダブロの蓄積（C コア fc_bb のラッパ）。標本を追加するたびに像が細かくなる
final class BuddhaSession {
    let ptr: OpaquePointer
    let formula: CompiledFormula
    let width: Int
    let height: Int
    let layers: Int

    init?(formula: CompiledFormula, settings s: BuddhaSettings, settings2D s2: Settings2D, region: Region2D,
          width: Int, height: Int, seed: UInt32 = 1) {
        var p = fc_bb_params()
        p.width = Int32(width)
        p.height = Int32(height)
        p.cx = Double(region.cx) ?? 0
        p.cy = Double(region.cy) ?? 0
        p.scale = region.scale
        p.layers = s.nebula ? 3 : 1
        if s.nebula {
            p.maxIter = (Int32(s.maxR), Int32(s.maxG), Int32(s.maxB))
            p.minIter = (Int32(s.minIter), Int32(s.minIter), Int32(s.minIter))
        } else {
            p.maxIter = (Int32(s.maxIter), 0, 0)
            p.minIter = (Int32(s.minIter), 0, 0)
        }
        p.anti = s.anti ? 1 : 0
        p.sampling = Int32(s.sampling)
        p.bailout = 4
        p.sampleRadius = 2.2
        p.julia = s2.julia ? 1 : 0
        p.cRe = s2.cRe
        p.cIm = s2.cIm
        guard let bb = fc_bb_create(formula.ptr, &p, seed) else { return nil }
        ptr = bb
        self.formula = formula
        self.width = width
        self.height = height
        layers = s.nebula ? 3 : 1
    }

    deinit { fc_bb_free(ptr) }

    func run(_ samples: Int64, token: CancelToken?) {
        fc_bb_run(ptr, samples, token?.cPointer)
    }

    var samples: Int64 { fc_bb_samples(ptr) }
    var methodName: String { fc_bb_method(ptr) == 2 ? T("メトロポリス法") : T("一様サンプリング") }

    func image(look s: BuddhaSettings, gradient: GradientPalette) -> CGImage? {
        var lk = fc_bb_look()
        func t(_ c: RGB) -> (Float, Float, Float) { (c.r, c.g, c.b) }
        if layers == 3 {
            lk.color = (t(s.colorR), t(s.colorG), t(s.colorB))
        } else {
            lk.color = (t(s.colorR), t(s.colorR), t(s.colorR))
        }
        lk.exposure = Float(s.exposure)
        lk.gamma = Float(s.gamma)
        lk.blackPoint = Float(s.blackPoint)
        lk.bg = t(s.background)
        var out = [UInt32](repeating: 0, count: width * height)
        var packed: [UInt32] = []
        if layers == 3 ? s.layerGradient ?? false : s.useGradient {
            packed = gradient.lut(1024).map { $0.packed }
            // 表の終わりは最初の色へ戻る。3 層では、いちばん濃い所が最初の色に戻らないように、最後の色までを使う
            if layers == 3, let last = gradient.sortedStops.last {
                packed = Array(packed.prefix(max(2, Int((last.position * 1024).rounded(.up)))))
            }
        }
        packed.withUnsafeBufferPointer { lb in
            if !packed.isEmpty {
                lk.lut = lb.baseAddress
                lk.lutN = Int32(packed.count)
            }
            out.withUnsafeMutableBufferPointer { ob in
                fc_bb_render(ptr, &lk, ob.baseAddress)
            }
        }
        return makeCGImage(out, width, height)
    }

    /// 目標の標本数まで一気に計算する（書き出し用）
    static func renderBlocking(formula: CompiledFormula, settings s: BuddhaSettings, settings2D s2: Settings2D, region: Region2D,
                               width: Int, height: Int, samples: Int64, gradient: GradientPalette, token: CancelToken?) -> CGImage? {
        guard let sess = BuddhaSession(formula: formula, settings: s, settings2D: s2, region: region, width: width, height: height) else { return nil }
        // 画素数に比例して標本を増やす（基準：100万画素）
        if token?.report == nil {
            sess.run(samples, token: token)
        } else {
            // 進み具合を出すために小分けにする
            let n: Int64 = 40
            for i in 0..<n {
                if let token, token.isCancelled { return nil }
                sess.run(samples * (i + 1) / n - samples * i / n, token: token)
                token?.step(of: Int(n))
            }
        }
        if let token, token.isCancelled { return nil }
        return sess.image(look: s, gradient: gradient)
    }
}
