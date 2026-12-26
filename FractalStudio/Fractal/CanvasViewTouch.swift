//  指での操作を受け付ける描画ビュー（iOS / iPadOS 専用）
//
//  macOS 版は Fractal/CanvasView.swift（マウス操作）。
//  SwiftUI からはどちらも FractalCanvas という同じ名前で使うので、
//  画面を組み立てる側のコードは共通のままでよい。
//
//  操作の割り当て
//      1 本指でなぞる      平面：表示を動かす／立体：向きを変える
//      2 本指でなぞる      立体のときに表示を動かす
//      つまむ              拡大・縮小（指の間の点を中心に）
//      軽くたたく          その点を中心に拡大（macOS の左クリックと同じ）
//      2 本指でたたく      縮小
//      長押し              macOS の option + クリック（ジュリア集合の c を拾うなど）
//
#if os(iOS)
import SwiftUI
import UIKit

final class CanvasTouchView: UIView, UIGestureRecognizerDelegate {
    var image: CGImage? {
        didSet { if image !== oldValue { setNeedsDisplay() } }
    }
    var is3D = false
    /// スライダ操作中の画面上の拡大率（1 = そのまま）
    var displayZoom: CGFloat = 1 {
        didSet { if displayZoom != oldValue { setNeedsDisplay() } }
    }

    var onResize: ((CGSize) -> Void)?
    var onClick: ((CGPoint, ClickModifiers) -> Void)?
    var onDoubleClick: ((CGPoint) -> Void)?
    var onRightClick: ((CGPoint) -> Void)?
    var onScroll: ((CGPoint, Double) -> Void)?
    var onOrbit: ((CGFloat, CGFloat) -> Void)?
    var onPan: ((CGFloat, CGFloat) -> Void)?

    private var lastPanPoint: CGPoint = .zero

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
        contentMode = .redraw

        let drag = UIPanGestureRecognizer(target: self, action: #selector(handleDrag(_:)))
        drag.maximumNumberOfTouches = 2
        drag.delegate = self
        addGestureRecognizer(drag)

        let pinch = UIPinchGestureRecognizer(target: self, action: #selector(handlePinch(_:)))
        pinch.delegate = self
        addGestureRecognizer(pinch)

        let tap = UITapGestureRecognizer(target: self, action: #selector(handleTap(_:)))
        addGestureRecognizer(tap)

        let twoTap = UITapGestureRecognizer(target: self, action: #selector(handleTwoFingerTap(_:)))
        twoTap.numberOfTouchesRequired = 2
        addGestureRecognizer(twoTap)

        let hold = UILongPressGestureRecognizer(target: self, action: #selector(handleHold(_:)))
        hold.minimumPressDuration = 0.45
        addGestureRecognizer(hold)
    }

    /// つまむ操作となぞる操作を同時に受け付ける。
    /// こうしないと、2 本指のとき片方だけが働いて拡大か移動のどちらかができなくなる
    func gestureRecognizer(_ g: UIGestureRecognizer,
                           shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer) -> Bool {
        let pair = [g, other]
        let hasPan = pair.contains { $0 is UIPanGestureRecognizer }
        let hasPinch = pair.contains { $0 is UIPinchGestureRecognizer }
        return hasPan && hasPinch
    }

    // ------------------------------------------------------------ 大きさ
    override func layoutSubviews() {
        super.layoutSubviews()
        reportSize()
        setNeedsDisplay()
    }

    private func reportSize() {
        guard bounds.width > 1, bounds.height > 1 else { return }
        let scale = window?.screen.scale ?? UIScreen.main.scale
        onResize?(CGSize(width: bounds.width * scale, height: bounds.height * scale))
    }

    /// 0〜1 に直した位置（左上が原点）
    private func normalized(_ p: CGPoint) -> CGPoint {
        CGPoint(x: max(0, min(1, p.x / max(bounds.width, 1))),
                y: max(0, min(1, p.y / max(bounds.height, 1))))
    }

    // ------------------------------------------------------------ 描画
    override func draw(_ rect: CGRect) {
        guard let ctx = UIGraphicsGetCurrentContext() else { return }
        ctx.setFillColor(UIColor.black.cgColor)
        ctx.fill(bounds)
        guard let image else { return }

        ctx.interpolationQuality = .high
        let iw = CGFloat(image.width), ih = CGFloat(image.height)
        let z = min(64, max(1.0 / 64, displayZoom))

        // CGImage は下が原点なので、上下を入れ替えてから描く
        ctx.saveGState()
        ctx.translateBy(x: 0, y: bounds.height)
        ctx.scaleBy(x: 1, y: -1)

        if z >= 1 {
            // 拡大：真ん中だけを切り出して全面に描く
            let cw = iw / z, ch = ih / z
            let src = CGRect(x: (iw - cw) / 2, y: (ih - ch) / 2, width: cw, height: ch)
            if let cropped = image.cropping(to: src) {
                ctx.draw(cropped, in: CGRect(origin: .zero, size: bounds.size))
            }
        } else {
            let dw = bounds.width * z, dh = bounds.height * z
            let r = CGRect(x: (bounds.width - dw) / 2, y: (bounds.height - dh) / 2, width: dw, height: dh)
            ctx.draw(image, in: r)
        }
        ctx.restoreGState()
    }

    // ------------------------------------------------------------ 操作
    @objc private func handleDrag(_ g: UIPanGestureRecognizer) {
        let p = g.location(in: self)
        switch g.state {
        case .began:
            lastPanPoint = p
        case .changed:
            let rawX = p.x - lastPanPoint.x
            let rawY = p.y - lastPanPoint.y
            lastPanPoint = p
            // 立体のときは、1 本指で向きを変え、2 本指で表示を動かす。
            // 向きは macOS 版と同じく「動いた点の数」をそのまま渡す。
            // 表示の移動は「画面の何割動いたか」で渡す（macOS 版と同じ）
            if is3D && g.numberOfTouches < 2 {
                onOrbit?(rawX, rawY)
            } else {
                onPan?(rawX / max(bounds.width, 1), rawY / max(bounds.height, 1))
            }
        default:
            break
        }
    }

    @objc private func handlePinch(_ g: UIPinchGestureRecognizer) {
        guard g.state == .changed || g.state == .ended else { return }
        let s = g.scale
        guard s > 0, abs(log(Double(s))) > 0.02 else { return }
        g.scale = 1
        // 指を広げたら拡大。factor は「表示範囲を何分の一にするか」なので逆数
        onScroll?(normalized(g.location(in: self)), 1.0 / Double(s))
    }

    @objc private func handleTap(_ g: UITapGestureRecognizer) {
        guard g.state == .ended else { return }
        onClick?(normalized(g.location(in: self)), [])
    }

    @objc private func handleTwoFingerTap(_ g: UITapGestureRecognizer) {
        guard g.state == .ended else { return }
        // macOS の shift + クリックと同じ（縮小）
        onClick?(normalized(g.location(in: self)), [.shift])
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
        v.onRightClick = { m.rightClick(at: $0) }
        v.onScroll = { p, f in m.zoom(at: p, factor: f) }
        v.onOrbit = { dx, dy in m.orbit(dx: dx, dy: dy) }
        v.onPan = { dx, dy in m.pan(dx: dx, dy: dy) }
        return v
    }

    func updateUIView(_ v: CanvasTouchView, context: Context) {
        v.image = model.image
        v.is3D = model.mode == .relief || model.mode == .space
        v.displayZoom = CGFloat(model.displayZoom)
    }
}
#endif  // os(iOS)
