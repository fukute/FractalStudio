import Foundation
import Metal

/// GPU への投入のしかた。世代の違う GPU（古い iPad、Intel Mac の GPU など）でも
/// 同じように動くように、決め打ちの値を使わずここにまとめる
enum GPUDispatch {
    /// 一度に組にする画素の大きさ（スレッドグループ）。side×side から始めて、上限に収まるまで半分にする。
    /// 上限はシェーダの複雑さと GPU の世代で変わるので、必ずパイプラインに尋ねる
    static func group(_ limit: Int, side: Int) -> (w: Int, h: Int) {
        var w = side, h = side
        while w * h > max(1, limit) {
            if h >= w { h /= 2 } else { w /= 2 }
        }
        return (w, h)
    }

    /// width×height の画素を計算させる。
    ///
    /// 端数をぴったり合わせてくれる dispatchThreads は A11 以降の GPU でしか使えない
    /// （A9・A10 の iPad では実行時に止まる）。そこで組の数を切り上げて投入し、
    /// はみ出した画素はカーネルの先頭で捨てる
    static func run(_ enc: MTLComputeCommandEncoder, _ pipeline: MTLComputePipelineState,
                    width: Int, height: Int, side: Int) {
        let g = group(pipeline.maxTotalThreadsPerThreadgroup, side: side)
        enc.dispatchThreadgroups(MTLSize(width: (width + g.w - 1) / g.w, height: (height + g.h - 1) / g.h, depth: 1),
                                 threadsPerThreadgroup: MTLSize(width: g.w, height: g.h, depth: 1))
    }

    /// 1 回に投入する行数を、かかった時間を見て決める。
    /// 長すぎると、その間は画面の表示や中断が待たされ、さらに長いと OS に打ち切られる
    struct Pacer {
        private(set) var rows: Int
        private let most: Int
        /// 画面の表示も同じ GPU が受け持つので（Intel Mac や iPad など）、1 回を短くして割り込めるようにする
        private let target = 0.06

        /// most：速い GPU でもこれより多くはまとめない。first：最初の 1 回（遅い GPU でも長引かない量）
        init(most: Int, first: Int) {
            self.most = max(1, most)
            rows = max(1, min(self.most, first))
        }

        mutating func took(_ seconds: Double) {
            rows = max(1, min(most, Int(Double(rows) * min(4, target / max(1e-4, seconds)))))
        }
    }
}
