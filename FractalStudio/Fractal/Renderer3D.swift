import Foundation
import Metal
import CoreGraphics
import simd

/// Metal（GPU）によるレイマーチング・レンダラ
final class Renderer3D {
    static let shared = Renderer3D()
    /// GPU があるかどうかだけを見る。shared を作るとシェーダの組み立てまで走って
    /// 画面が固まるので、画面側の判定にはこちらを使う
    static let hasDevice = MTLCreateSystemDefaultDevice() != nil

    let device: MTLDevice?
    let queue: MTLCommandQueue?
    let pipeline: MTLComputePipelineState?
    private let lock = NSLock()

    var isAvailable: Bool { pipeline != nil }

    private init() {
        let d = MTLCreateSystemDefaultDevice()
        device = d
        queue = d?.makeCommandQueue()
        var p: MTLComputePipelineState? = nil
        if let d, let lib = d.makeDefaultLibrary(), let f = lib.makeFunction(name: "raymarch") {
            p = try? d.makeComputePipelineState(function: f)
        }
        pipeline = p
    }

    struct Output {
        let image: CGImage
        let depth: [Float]
        let width: Int
        let height: Int
    }

    static func makeParams(camera cam: Camera3D, settings s: Settings3D, width: Int, height: Int, aa: Int) -> Params3D {
        let b = cam.basis()
        var p = Params3D()
        func f4(_ v: SIMD3<Double>, _ w: Float = 0) -> SIMD4<Float> {
            SIMD4<Float>(Float(v.x), Float(v.y), Float(v.z), w)
        }
        p.camPos = f4(b.pos)
        p.camFwd = f4(b.fwd)
        p.camRight = f4(b.right)
        p.camUp = f4(b.up, Float(tan(cam.fov * .pi / 360)))
        if s.type == .juliaRelief {
            p.juliaC = SIMD4<Float>(Float(s.reliefRe), Float(s.reliefIm), 0, 0)
        } else {
            p.juliaC = SIMD4<Float>(Float(s.qx), Float(s.qy), Float(s.qz), Float(s.qw))
        }
        let az = s.lightAzimuth * .pi / 180
        let el = s.lightElevation * .pi / 180
        var L: SIMD3<Double>
        if s.lightFollowsCamera {
            let x = cos(el) * sin(az), y = sin(el), z = cos(el) * cos(az)
            L = b.right * x + b.up * y - b.fwd * z
        } else {
            L = SIMD3<Double>(cos(el) * sin(az), sin(el), cos(el) * cos(az))
        }
        p.lightDir = f4(simd_normalize(L), Float(s.specular))
        let top = s.bgTop.linear, bot = s.bgBottom.linear
        p.bgTop = SIMD4<Float>(top.r, top.g, top.b, 1)
        p.bgBottom = SIMD4<Float>(bot.r, bot.g, bot.b, 1)
        p.misc = SIMD4<Float>(Float(s.power), Float(s.boxScale), Float(s.heightScale), Float(s.colorDensity))
        p.misc2 = SIMD4<Float>(Float(s.colorOffset), Float(s.ao), s.shadows ? 1 : 0, Float(s.fog))
        p.misc3 = SIMD4<Float>(Float(s.detail), Float(max(cam.distance * 30, 20)), Float(s.boundRadius), Float(cam.distance))
        p.ip = SIMD4<Int32>(Int32(s.type.rawValue), Int32(s.maxIter), Int32(s.maxSteps), Int32(width))
        p.ip2 = SIMD4<Int32>(Int32(height), Int32(max(1, aa)), 0, 256)
        p.ip3 = SIMD4<Int32>(0, 0, 0, 0)
        return p
    }

    static func gradientData(_ palette: GradientPalette) -> [SIMD4<Float>] {
        palette.lut(256).map { c in
            let l = c.linear
            return SIMD4<Float>(l.r, l.g, l.b, 1)
        }
    }

    func render(params inP: Params3D, gradient: [SIMD4<Float>], width: Int, height: Int,
                token: CancelToken?) -> Output? {
        guard let device, let queue, let pipeline, width > 0, height > 0 else { return nil }
        lock.lock()
        defer { lock.unlock() }
        let count = width * height
        guard let colorBuf = device.makeBuffer(length: count * 4, options: .storageModeShared),
              let depthBuf = device.makeBuffer(length: count * 4, options: .storageModeShared),
              let gradBuf = device.makeBuffer(bytes: gradient,
                                              length: MemoryLayout<SIMD4<Float>>.stride * gradient.count,
                                              options: .storageModeShared) else { return nil }
        var params = inP
        params.ip2.w = Int32(gradient.count)
        // GPU のタイムアウトを避けるため横帯に分割して描画
        let strip = max(8, min(128, 2_000_000 / max(1, width * Int(params.ip2.y * params.ip2.y)) ))
        var pacer = GPUDispatch.Pacer(most: strip, first: 8)
        var y = 0
        while y < height {
            if let token, token.isCancelled { return nil }
            let rows = min(pacer.rows, height - y)
            params.ip2.z = Int32(y)
            params.ip3.x = Int32(rows)
            guard let cb = queue.makeCommandBuffer(), let enc = cb.makeComputeCommandEncoder() else { return nil }
            enc.setComputePipelineState(pipeline)
            enc.setBytes(&params, length: MemoryLayout<Params3D>.stride, index: 0)
            enc.setBuffer(colorBuf, offset: 0, index: 1)
            enc.setBuffer(gradBuf, offset: 0, index: 2)
            enc.setBuffer(depthBuf, offset: 0, index: 3)
            GPUDispatch.run(enc, pipeline, width: width, height: rows, side: 16)
            enc.endEncoding()
            let t0 = Date()
            cb.commit()
            cb.waitUntilCompleted()
            if cb.status != .completed { return nil }       // 黒い絵を保存してしまわないように
            token?.step(rows, of: height)
            pacer.took(Date().timeIntervalSince(t0))
            y += rows
        }
        let data = Data(bytes: colorBuf.contents(), count: count * 4)
        let dptr = depthBuf.contents().bindMemory(to: Float.self, capacity: count)
        let depth = Array(UnsafeBufferPointer(start: dptr, count: count))
        guard let img = makeCGImage(data: data, width, height) else { return nil }
        return Output(image: img, depth: depth, width: width, height: height)
    }
}
