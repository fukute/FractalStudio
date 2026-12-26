//  指での操作を受け付ける描画ビュー（iOS / iPadOS 専用）
//
//  macOS 版は Fractal/CanvasView.swift（マウス操作）。
//  SwiftUI からはどちらも FractalCanvas という同じ名前で使うので、
//  画面を組み立てる側のコードは共通のままでよい。
//
//  操作の割り当て
//      1 本指でなぞる      平面：位置を動かす／高低差・立体：向きを変える
//      2 本指でなぞる      位置を動かす（どの表示方式でも）
//      つまむ              拡大・縮小（どの表示方式でも、指の間の点を中心に）
//      軽くたたく          その点を中心に拡大（macOS の左クリックと同じ）
//      2 本指でたたく      縮小
//      長押し              macOS の option + クリック（ジュリア集合の c を拾うなど）
//      2 回たたく          高低差のとき、その点を 2 倍に拡大
//
//  指に絵が付いてくるようにする工夫
//      なぞる・つまむの間は計算をせず、いまの絵をそのまま動かす・拡大する（GPU の合成だけ
//      なので計算の重さに関係なくなめらか）。指を離したときに 1 回だけ計算を頼み、
//      新しい絵が届くまで、動かした位置のまま見せておく。
//
#if os(iOS)
import SwiftUI
import UIKit

final class CanvasTouchView: UIView, UIGestureRecognizerDelegate {
    var image: CGImage? {
        didSet {
            guard image !== oldValue else { return }
            held = .identity            // 新しい絵は動かしたあとの範囲を描いたもの
            withoutAnimation { imageLayer.contents = image }
            placeImage()
        }
    }
    /// 1 本指で向きを変える表示方式か（高低差・立体）
    var is3D = false
    /// つまんだとき、離すまで絵の拡大だけで見せるか（立体はカメラの距離なのでその都度描く）
    var pinchesImage = true
    /// スライダ操作中などの、画面上の拡大率（1 = そのまま）
    var displayZoom: CGFloat = 1 {
        didSet { if displayZoom != oldValue { placeImage() } }
    }

    var onResize: ((CGSize) -> Void)?
    var onClick: ((CGPoint, ClickModifiers) -> Void)?
    var onDoubleClick: ((CGPoint) -> Void)?
    /// 立体で 2 本指を置いたとき・つまんだとき
    var onGrab: ((CGPoint) -> Void)?
    var onDolly: ((Double) -> Void)?
    var onOrbit: ((CGFloat, CGFloat) -> Void)?
    var onPan: ((CGFloat, CGFloat) -> Void)?
    /// なぞる・つまむを終えたとき
    var onGestureEnd: ((TouchMove) -> Void)?

    private let imageLayer = CALayer()
    /// 操作中の動かし方（画面の座標。元の位置 → いまの位置）
    private var live = CGAffineTransform.identity
    /// 指を離してから新しい絵が届くまでの間、見せておく動かし方
    private var held = CGAffineTransform.identity
    private var lastPanPoint: CGPoint = .zero
    private var lastTouches = 0
    private var activeGestures = 0
    /// 今回の操作で 2 本指を使ったか。片方の指を先に離しても、残りの指で向きが変わらないようにする
    private var twoFingered = false
    /// 指の間の点（画面の座標）。操作を終えたとき、ここにある絵の点を基準に反映する
    private var grip = CGPoint.zero
    private var reported = CGSize.zero

    override init(frame: CGRect) {
        super.init(frame: frame)
        setUp()
    }

    required init?(coder: NSCoder) {
        super.init(coder: coder)
        setUp()
    }

    private func setUp() {
        backgroundColor = .black
        isOpaque = true
        isMultipleTouchEnabled = true
        clipsToBounds = true
        // 縦横を変えた直後など、絵と画面の縦横比が違うときもゆがませない
        imageLayer.contentsGravity = .resizeAspectFill
        layer.addSublayer(imageLayer)

        let drag = UIPanGestureRecognizer(target: self, action: #selector(handleDrag(_:)))
        drag.maximumNumberOfTouches = 2
        drag.delegate = self
        addGestureRecognizer(drag)

        let pinch = UIPinchGestureRecognizer(target: self, action: #selector(handlePinch(_:)))
        pinch.delegate = self
        addGestureRecognizer(pinch)

        let tap = UITapGestureRecognizer(target: self, action: #selector(handleTap(_:)))
        addGestureRecognizer(tap)

        let twice = UITapGestureRecognizer(target: self, action: #selector(handleDoubleTap(_:)))
        twice.numberOfTapsRequired = 2
        twice.delegate = self
        addGestureRecognizer(twice)

        let twoTap = UITapGestureRecognizer(target: self, action: #selector(handleTwoFingerTap(_:)))
        twoTap.numberOfTouchesRequired = 2
        addGestureRecognizer(twoTap)

        let hold = UILongPressGestureRecognizer(target: self, action: #selector(handleHold(_:)))
        hold.minimumPressDuration = 0.45
        addGestureRecognizer(hold)
    }

    /// 同時に受け付けてよい組み合わせ。
    /// つまむ＋なぞる：片方だけになると、2 本指で拡大か移動のどちらかができなくなる。
    /// たたく＋2 回たたく：1 回目のたたきを待たせない
    func gestureRecognizer(_ g: UIGestureRecognizer,
                           shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer) -> Bool {
        if g is UITapGestureRecognizer && other is UITapGestureRecognizer { return true }
        let pair = [g, other]
        let hasPan = pair.contains { $0 is UIPanGestureRecognizer }
        let hasPinch = pair.contains { $0 is UIPinchGestureRecognizer }
        return hasPan && hasPinch
    }

    // ------------------------------------------------------------ 大きさ
    override func layoutSubviews() {
        super.layoutSubviews()
        if reported != bounds.size { held = .identity }
        placeImage()
        reportSize()
    }

    private func reportSize() {
        guard bounds.width > 1, bounds.height > 1, reported != bounds.size else { return }
        reported = bounds.size
        let scale = window?.screen.scale ?? UIScreen.main.scale
        onResize?(CGSize(width: bounds.width * scale, height: bounds.height * scale))
    }

    /// 0〜1 に直した位置（左上が原点）
    private func normalized(_ p: CGPoint) -> CGPoint {
        CGPoint(x: max(0, min(1, p.x / max(bounds.width, 1))),
                y: max(0, min(1, p.y / max(bounds.height, 1))))
    }

    // ------------------------------------------------------------ 絵の置き場所
    private func withoutAnimation(_ f: () -> Void) {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        f()
        CATransaction.commit()
    }

    /// p を動かさずに s 倍する
    private func scaling(_ s: CGFloat, about p: CGPoint) -> CGAffineTransform {
        CGAffineTransform(a: s, b: 0, c: 0, d: s, tx: p.x * (1 - s), ty: p.y * (1 - s))
    }

    /// いま出ている絵の動かし方（元の位置 → 画面の位置）
    private var shown: CGAffineTransform {
        let z = min(64, max(1.0 / 64, displayZoom))
        return held.concatenating(live)
            .concatenating(scaling(z, about: CGPoint(x: bounds.width / 2, y: bounds.height / 2)))
    }

    /// 画面の点 p に、動かす前はどこの点があったか（0〜1。画面の外にもなる）
    private func source(of p: CGPoint, _ t: CGAffineTransform) -> CGPoint {
        CGPoint(x: (p.x - t.tx) / t.a / max(bounds.width, 1), y: (p.y - t.ty) / t.d / max(bounds.height, 1))
    }

    private func placeImage() {
        let c = CGPoint(x: bounds.width / 2, y: bounds.height / 2)
        let t = shown
        withoutAnimation {
            imageLayer.bounds = bounds
            imageLayer.position = c
            // レイヤの変形は中心が基準なので、左上基準の動かし方から直す
            imageLayer.setAffineTransform(CGAffineTransform(a: t.a, b: 0, c: 0, d: t.d,
                                                            tx: t.tx + (t.a - 1) * c.x, ty: t.ty + (t.d - 1) * c.y))
        }
    }

    private func beginGesture() {
        if activeGestures == 0 { twoFingered = false }
        activeGestures += 1
    }

    /// 2 本指で触れている。立体では、最初に触れた点を基準として覚えてもらう
    private func touchWithTwo(at p: CGPoint) {
        grip = p
        guard !twoFingered else { return }
        twoFingered = true
        if !pinchesImage { onGrab?(normalized(p)) }
    }

    /// 指を離した。動かした分をまとめて反映してもらい、絵は届くまでそのまま見せる
    private func endGesture() {
        activeGestures = max(0, activeGestures - 1)
        guard activeGestures == 0, live != .identity else { return }
        let move = TouchMove(from: source(of: grip, live), onImage: source(of: grip, shown),
                             to: source(of: grip, .identity), fraction: 1 / Double(live.a))
        held = held.concatenating(live)
        live = .identity
        onGestureEnd?(move)
        placeImage()
    }

    // ------------------------------------------------------------ 操作
    @objc private func handleDrag(_ g: UIPanGestureRecognizer) {
        let p = g.location(in: self)
        switch g.state {
        case .began:
            beginGesture()
            lastPanPoint = p
            lastTouches = g.numberOfTouches
            if lastTouches >= 2 { touchWithTwo(at: p) }
        case .changed:
            // 指の本数が変わると位置（指の間の点）が飛ぶので、そこは動いたことにしない
            if g.numberOfTouches != lastTouches {
                lastTouches = g.numberOfTouches
                lastPanPoint = p
                return
            }
            let dx = p.x - lastPanPoint.x, dy = p.y - lastPanPoint.y
            lastPanPoint = p
            if g.numberOfTouches >= 2 {
                touchWithTwo(at: p)
            } else if is3D {
                // 向きは macOS 版と同じく「動いた点の数」をそのまま渡す
                if !twoFingered { onOrbit?(dx, dy) }
                return
            } else {
                grip = p
            }
            if pinchesImage {
                live = live.concatenating(CGAffineTransform(translationX: dx, y: dy))
                placeImage()
            } else {
                // 立体：「画面の何割動いたか」で渡す
                onPan?(dx / max(bounds.width, 1), dy / max(bounds.height, 1))
            }
        case .ended, .cancelled, .failed:
            endGesture()
        default:
            break
        }
    }

    @objc private func handlePinch(_ g: UIPinchGestureRecognizer) {
        switch g.state {
        case .began:
            beginGesture()
            fallthrough
        case .changed:
            let s = g.scale
            // 片方の指を離したあとは、位置が残りの指のほうへ飛ぶので受け付けない
            guard g.numberOfTouches >= 2, s > 0, s.isFinite else { return }
            g.scale = 1
            let p = g.location(in: self)
            touchWithTwo(at: p)
            if pinchesImage {
                let k = min(200, max(0.02, live.a * s)) / live.a
                live = live.concatenating(scaling(k, about: p))
                placeImage()
            } else {
                onDolly?(1.0 / Double(s))
            }
        case .ended, .cancelled, .failed:
            endGesture()
        default:
            break
        }
    }

    /// たたいた点を中心に、計算を待たずに絵を拡大・縮小して見せておく
    private func zoomInPlace(_ s: CGFloat, at p: CGPoint) {
        held = held.concatenating(scaling(s, about: p))
        placeImage()
    }

    @objc private func handleTap(_ g: UITapGestureRecognizer) {
        guard g.state == .ended, !is3D else { return }
        let p = g.location(in: self)
        onClick?(normalized(p), [])
        zoomInPlace(2, at: p)
    }

    @objc private func handleDoubleTap(_ g: UITapGestureRecognizer) {
        guard g.state == .ended, is3D else { return }
        onDoubleClick?(normalized(g.location(in: self)))
    }

    @objc private func handleTwoFingerTap(_ g: UITapGestureRecognizer) {
        guard g.state == .ended, !is3D else { return }
        // macOS の shift + クリックと同じ（縮小）
        let p = g.location(in: self)
        onClick?(normalized(p), [.shift])
        zoomInPlace(0.5, at: p)
    }

    @objc private func handleHold(_ g: UILongPressGestureRecognizer) {
        guard g.state == .began else { return }
        onClick?(normalized(g.location(in: self)), [.option])
    }
}

struct FractalCanvas: UIViewRepresentable {
    @ObservedObject var model: FractalModel

    func makeUIView(context: Context) -> CanvasTouchView {
        let v = CanvasTouchView()
        let m = model
        v.onResize = { m.viewResized($0) }
        v.onClick = { p, mods in m.click(at: p, modifiers: mods) }
        v.onDoubleClick = { m.doubleClick(at: $0) }
        v.onGrab = { m.grab(at: $0) }
        v.onDolly = { m.dolly($0) }
        v.onOrbit = { dx, dy in m.orbit(dx: dx, dy: dy) }
        v.onPan = { dx, dy in m.pan(dx: dx, dy: dy) }
        v.onGestureEnd = { m.applyGesture($0) }
        return v
    }

    func updateUIView(_ v: CanvasTouchView, context: Context) {
        v.image = model.image
        v.is3D = model.mode == .relief || model.mode == .space
        v.pinchesImage = model.mode != .space
        v.displayZoom = CGFloat(model.displayZoom)
    }
}
#endif  // os(iOS)
