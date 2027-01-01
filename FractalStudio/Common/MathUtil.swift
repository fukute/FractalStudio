import Foundation
import CoreGraphics
import ImageIO
import UniformTypeIdentifiers
#if os(macOS)
import AppKit
#endif

@inline(__always) func clampf(_ x: Float, _ a: Float, _ b: Float) -> Float { min(max(x, a), b) }
@inline(__always) func lerpf(_ a: Float, _ b: Float, _ t: Float) -> Float { a + (b - a) * t }
@inline(__always) func fractf(_ x: Float) -> Float { x - floorf(x) }
@inline(__always) func smoothstepf(_ e0: Float, _ e1: Float, _ x: Float) -> Float {
    let t = clampf((x - e0) / (e1 - e0), 0, 1)
    return t * t * (3 - 2 * t)
}

/// レンダリング中断用トークン（C コアからも参照できるフラグ）
final class CancelToken {
    let flag: UnsafeMutablePointer<Int32>
    init() {
        flag = UnsafeMutablePointer<Int32>.allocate(capacity: 1)
        flag.initialize(to: 0)
    }
    deinit { flag.deallocate() }
    var isCancelled: Bool { flag.pointee != 0 }
    func cancel() { flag.pointee = 1 }
    var cPointer: UnsafePointer<Int32> { UnsafePointer(flag) }

    // ---- 進み具合（書き出しのときだけ使う。report を入れなければ何もしない）
    /// 0〜1 の進み具合を受け取る。どのスレッドから呼ばれるか分からない
    var report: ((Double) -> Void)?
    private let lock = NSLock()
    private var from = 0.0, to = 1.0, count = 0, shown = -1.0

    /// ここからの仕事が、全体の何割から何割に当たるか
    func stage(_ a: Double, _ b: Double) {
        guard let report else { return }
        lock.lock()
        from = a; to = b; count = 0; shown = a
        lock.unlock()
        report(a)
    }

    /// いまの仕事 total 個のうち n 個が終わった
    func step(_ n: Int = 1, of total: Int) {
        guard let report else { return }
        lock.lock()
        count += n
        let p = from + (to - from) * min(1, Double(count) / Double(max(1, total)))
        let show = p - shown >= 0.01
        if show { shown = p }
        lock.unlock()
        if show { report(p) }
    }
}

/// 行ごとに並列で回す。中断されたら残りの行は飛ばす（呼び出し側で中断を確かめて結果を捨てる）
@inline(__always)
func parallelRows(_ n: Int, _ token: CancelToken? = nil, _ body: (Int) -> Void) {
    DispatchQueue.concurrentPerform(iterations: n) { y in
        if let token, token.isCancelled { return }
        body(y)
    }
}

let sRGBSpace: CGColorSpace = CGColorSpace(name: CGColorSpace.sRGB) ?? CGColorSpaceCreateDeviceRGB()

/// RGBX(8bit) の配列から CGImage を作る（行0が上）
func makeCGImage(_ pixels: [UInt32], _ w: Int, _ h: Int) -> CGImage? {
    let data = pixels.withUnsafeBufferPointer { Data(buffer: $0) }
    return makeCGImage(data: data, w, h)
}

func makeCGImage(data: Data, _ w: Int, _ h: Int) -> CGImage? {
    guard let provider = CGDataProvider(data: data as CFData) else { return nil }
    return CGImage(width: w, height: h, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: w * 4,
                   space: sRGBSpace,
                   bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
                   provider: provider, decode: nil, shouldInterpolate: true, intent: .defaultIntent)
}

/// CoreGraphics 描画用（原点は左下・y 上向き）
func makeBitmapContext(_ w: Int, _ h: Int) -> CGContext? {
    let ctx = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8, bytesPerRow: 0,
                        space: sRGBSpace, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)
    ctx?.setShouldAntialias(true)
    ctx?.interpolationQuality = .high
    return ctx
}

func fillVerticalGradient(_ ctx: CGContext, _ w: Int, _ h: Int, top: RGB, bottom: RGB) {
    let colors = [bottom.cgColor, top.cgColor] as CFArray
    let locs: [CGFloat] = [0, 1]
    if let g = CGGradient(colorsSpace: sRGBSpace, colors: colors, locations: locs) {
        ctx.drawLinearGradient(g, start: .zero, end: CGPoint(x: 0, y: h), options: [])
    }
}

func makeGradient(_ colors: [CGColor], _ locs: [CGFloat]) -> CGGradient? {
    CGGradient(colorsSpace: sRGBSpace, colors: colors as CFArray, locations: locs)
}

/// ピクセルシェーダを行並列で実行して画像化。shader(x, y) の y=0 は上端
func renderPixels(width w: Int, height h: Int, token: CancelToken?, _ shader: (Int, Int) -> RGB) -> CGImage? {
    var px = [UInt32](repeating: 0xFF00_0000, count: w * h)
    px.withUnsafeMutableBufferPointer { buf in
        guard let base = buf.baseAddress else { return }
        DispatchQueue.concurrentPerform(iterations: h) { y in
            if let token, token.isCancelled { return }
            let row = y * w
            for x in 0..<w {
                base[row + x] = shader(x, y).packed
            }
        }
    }
    if let token, token.isCancelled { return nil }
    return makeCGImage(px, w, h)
}

enum ImageSaver {
    @discardableResult
    static func savePNG(_ image: CGImage, to url: URL) -> Bool {
        guard let dest = CGImageDestinationCreateWithURL(url as CFURL, UTType.png.identifier as CFString, 1, nil) else { return false }
        CGImageDestinationAddImage(dest, image, nil)
        return CGImageDestinationFinalize(dest)
    }

    /// 書き出し先を決める。
    /// macOS は保存ダイアログ。iOS / iPadOS にはその仕組みが無いので、
    /// アプリの「書類」フォルダに置く（「ファイル」アプリから取り出せる）
    static func chooseURL(defaultName: String, type: UTType) -> URL? {
#if os(macOS)
        let panel = NSSavePanel()
        panel.allowedContentTypes = [type]
        panel.nameFieldStringValue = defaultName
        panel.canCreateDirectories = true
        return panel.runModal() == .OK ? panel.url : nil
#else
        return PlatformPaths.uniqueURL(name: defaultName)
#endif
    }
}

extension CGPoint {
    static func + (a: CGPoint, b: CGPoint) -> CGPoint { CGPoint(x: a.x + b.x, y: a.y + b.y) }
    static func - (a: CGPoint, b: CGPoint) -> CGPoint { CGPoint(x: a.x - b.x, y: a.y - b.y) }
    static func * (a: CGPoint, s: CGFloat) -> CGPoint { CGPoint(x: a.x * s, y: a.y * s) }
    var length: CGFloat { (x * x + y * y).squareRoot() }
    /// 角度 a（0=上、正=右回り）方向に r 進んだ点
    func moved(angle a: CGFloat, by r: CGFloat) -> CGPoint {
        CGPoint(x: x + sin(a) * r, y: y + cos(a) * r)
    }
    /// 数学的な角度（0=右、反時計回り）で r 進んだ点
    func polar(_ a: CGFloat, _ r: CGFloat) -> CGPoint {
        CGPoint(x: x + cos(a) * r, y: y + sin(a) * r)
    }
}
