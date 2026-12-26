//  マウス操作を受け付ける描画ビュー（macOS 専用）
//  iOS / iPadOS 版は Fractal/CanvasViewTouch.swift（指での操作）。
//  どちらも SwiftUI からは同じ FractalCanvas という名前で使う。
#if os(macOS)
import SwiftUI
import AppKit

/// マウス操作を受け付ける描画ビュー
final class CanvasNSView: NSView {
    var image: CGImage? {
        didSet { if image !== oldValue { needsDisplay = true } }
    }
    var is3D = false
    /// 3D 表示でも通常のドラッグを範囲選択にする（高低差）。回転は ⇧ドラッグ
    var dragSelects = false
    var onDoubleClick: ((CGPoint) -> Void)?
    /// スライダ操作中の画面上の拡大率（1 = そのまま）
    var displayZoom: CGFloat = 1 {
        didSet { if displayZoom != oldValue { needsDisplay = true } }
    }

    var onResize: ((CGSize) -> Void)?
    var onSelectRect: ((CGRect) -> Void)?
    var onClick: ((CGPoint, NSEvent.ModifierFlags) -> Void)?
    var onRightClick: ((CGPoint) -> Void)?
    var onScroll: ((CGPoint, Double) -> Void)?
    var onOrbit: ((CGFloat, CGFloat) -> Void)?
    var onPan: ((CGFloat, CGFloat) -> Void)?

    private enum DragKind { case none, select, orbit, pan }
    private var dragKind: DragKind = .none
    private var dragStart: CGPoint?
    /// esc で取り消したときに知らせる
    var onDragCancelled: (() -> Void)?
    private var dragCurrent: CGPoint?
    private var lastPoint: CGPoint = .zero
    private var rightStart: CGPoint?
    private var rightMoved = false

    override var isFlipped: Bool { true }
    override var acceptsFirstResponder: Bool { true }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
    /// 背景まで自分で塗るので、裏にあるものを合成する必要はない
    override var isOpaque: Bool { true }

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        setUpLayer()
    }

    required init?(coder: NSCoder) {
        super.init(coder: coder)
        setUpLayer()
    }

    /// レイヤーに描くようにする。
    /// これをしないと、保存ダイアログなど別のウィンドウが重なったとき、
    /// 隠れていた部分の描き直しが取りこぼされて、その部分が黒いまま残ることがある
    private func setUpLayer() {
        wantsLayer = true
        layerContentsRedrawPolicy = .duringViewResize
        layer?.isOpaque = true
        layer?.backgroundColor = NSColor.black.cgColor
    }

    override func viewDidMoveToSuperview() {
        super.viewDidMoveToSuperview()
        needsDisplay = true
    }

    /// 別のウィンドウに隠れて戻ってきたときは、画面全体を描き直す
    override func viewDidHide() { needsDisplay = true }
    override func viewDidUnhide() { needsDisplay = true }

    override func setFrameSize(_ newSize: NSSize) {
        super.setFrameSize(newSize)
        needsDisplay = true
        reportSize()
    }

    override func viewDidChangeBackingProperties() {
        super.viewDidChangeBackingProperties()
        reportSize()
    }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        reportSize()
        needsDisplay = true
        occlusionObserver.map(NotificationCenter.default.removeObserver)
        occlusionObserver = nil
        if let win = window {
            occlusionObserver = NotificationCenter.default.addObserver(
                forName: NSWindow.didChangeOcclusionStateNotification, object: win, queue: .main) { [weak self] _ in
                self?.needsDisplay = true
            }
        }
    }

    private var occlusionObserver: NSObjectProtocol?
    deinit { occlusionObserver.map(NotificationCenter.default.removeObserver) }

    /// 描画領域の大きさを知らせる。同じ大きさなら何も起きないので、何度呼んでもよい。
    /// ウィンドウに入っていないとき（作られた直後と、外されたとき）は知らせない。
    /// 外されたビューが古い大きさを知らせると、その縦横比で絵が計算されてしまう
    func reportSize() {
        guard let window, bounds.width > 1, bounds.height > 1 else { return }
        let scale = window.backingScaleFactor
        onResize?(CGSize(width: bounds.width * scale, height: bounds.height * scale))
    }

    override func draw(_ dirtyRect: NSRect) {
        NSColor.black.setFill()
        bounds.fill()
        if let image {
            // 縦横比を保って描く（大きさが変わった直後でも像がゆがまない）。
            // 比が違うときは、はみ出す分を切り落として全面を埋める
            var iw = CGFloat(image.width), ih = CGFloat(image.height)
            let fullW = iw, fullH = ih
            let ratio = (iw / ih) / (bounds.width / max(bounds.height, 1))
            if ratio > 1.005 { iw /= ratio } else if ratio < 0.995 { ih *= ratio }
            let z = min(64, max(1.0 / 64, displayZoom))
            let hints = [NSImageRep.HintKey.interpolation: NSNumber(value: NSImageInterpolation.high.rawValue)]
            let ns = NSImage(cgImage: image, size: CGSize(width: fullW, height: fullH))
            if z >= 1 {
                // 拡大：画像の中央部分だけを切り出して全面に描く（巨大な矩形に描かない）
                let cw = iw / z, ch = ih / z
                let src = CGRect(x: (fullW - cw) / 2, y: (fullH - ch) / 2, width: cw, height: ch)
                ns.draw(in: bounds, from: src, operation: .copy, fraction: 1, respectFlipped: true, hints: hints)
            } else {
                let dw = bounds.width * z, dh = bounds.height * z
                let rect = CGRect(x: (bounds.width - dw) / 2, y: (bounds.height - dh) / 2, width: dw, height: dh)
                let src = CGRect(x: (fullW - iw) / 2, y: (fullH - ih) / 2, width: iw, height: ih)
                ns.draw(in: rect, from: src, operation: .copy, fraction: 1, respectFlipped: true, hints: hints)
            }
        }
        if dragKind == .select, let a = dragStart, let b = dragCurrent {
            let r = selectionRect(a, b)
            NSColor(white: 1, alpha: 0.12).setFill()
            r.fill(using: .sourceOver)
            let path = NSBezierPath(rect: r)
            path.lineWidth = 1.5
            let dash: [CGFloat] = [6, 4]
            path.setLineDash(dash, count: 2, phase: 0)
            NSColor.white.setStroke()
            path.stroke()
            let cross = NSBezierPath()
            cross.move(to: CGPoint(x: r.midX - 6, y: r.midY))
            cross.line(to: CGPoint(x: r.midX + 6, y: r.midY))
            cross.move(to: CGPoint(x: r.midX, y: r.midY - 6))
            cross.line(to: CGPoint(x: r.midX, y: r.midY + 6))
            cross.lineWidth = 1
            cross.stroke()
        }
    }

    /// 表示の縦横比を保った選択矩形
    private func selectionRect(_ a: CGPoint, _ b: CGPoint) -> CGRect {
        let aspect = bounds.height / max(bounds.width, 1)
        var w = abs(b.x - a.x), h = abs(b.y - a.y)
        if h < w * aspect { h = w * aspect } else { w = h / aspect }
        let x = b.x >= a.x ? a.x : a.x - w
        let y = b.y >= a.y ? a.y : a.y - h
        return CGRect(x: x, y: y, width: w, height: h)
    }

    private func normalized(_ p: CGPoint) -> CGPoint {
        CGPoint(x: p.x / max(bounds.width, 1), y: p.y / max(bounds.height, 1))
    }

    /// esc キー：いまのドラッグ（範囲選択・移動・回転）を取り消す
    override func keyDown(with e: NSEvent) {
        if e.keyCode == 53 {           // esc
            cancelDrag()
            return
        }
        super.keyDown(with: e)
    }

    /// メニューの「取り消し」や esc からも呼ばれる
    override func cancelOperation(_ sender: Any?) { cancelDrag() }

    func cancelDrag() {
        guard dragKind != .none || dragStart != nil else { return }
        dragKind = .none
        dragStart = nil
        dragCurrent = nil
        rightStart = nil
        needsDisplay = true
        onDragCancelled?()
    }

    override func mouseDown(with e: NSEvent) {
        window?.makeFirstResponder(self)
        let p = convert(e.locationInWindow, from: nil)
        dragStart = p
        dragCurrent = p
        lastPoint = p
        if is3D {
            let shift = e.modifierFlags.contains(.shift)
            dragKind = (dragSelects ? !shift : shift) ? .select : .orbit
        } else {
            dragKind = e.modifierFlags.contains(.command) ? .pan : .select
        }
    }

    override func mouseDragged(with e: NSEvent) {
        let p = convert(e.locationInWindow, from: nil)
        switch dragKind {
        case .orbit:
            onOrbit?(p.x - lastPoint.x, p.y - lastPoint.y)
        case .pan:
            onPan?((p.x - lastPoint.x) / max(bounds.width, 1), (p.y - lastPoint.y) / max(bounds.height, 1))
        case .select:
            dragCurrent = p
            needsDisplay = true
        case .none:
            break
        }
        lastPoint = p
    }

    override func mouseUp(with e: NSEvent) {
        let p = convert(e.locationInWindow, from: nil)
        defer {
            dragKind = .none
            dragStart = nil
            dragCurrent = nil
            needsDisplay = true
        }
        guard let a = dragStart else { return }
        let dist = hypot(p.x - a.x, p.y - a.y)
        if dist < 4 {
            // 平面では、⇧・⌥ を押しながらの速い連続クリックは 1 回ずつのクリックとして扱う。
            // 続けて 4 回クリックしたら、ダブルクリック 2 回分（3 回目では拡大しない）
            let special = !e.modifierFlags.isDisjoint(with: [.shift, .option])
            let isDouble = is3D ? e.clickCount >= 2 : (e.clickCount % 2 == 0 && !special)
            if isDouble {
                onDoubleClick?(normalized(p))
            } else {
                onClick?(normalized(p), e.modifierFlags)
            }
            return
        }
        if dragKind == .select {
            let r = selectionRect(a, p)
            onSelectRect?(CGRect(x: r.minX / bounds.width, y: r.minY / bounds.height,
                                 width: r.width / bounds.width, height: r.height / bounds.height))
        }
    }

    override func rightMouseDown(with e: NSEvent) {
        let p = convert(e.locationInWindow, from: nil)
        rightStart = p
        rightMoved = false
        lastPoint = p
    }

    override func rightMouseDragged(with e: NSEvent) {
        let p = convert(e.locationInWindow, from: nil)
        if let s = rightStart, hypot(p.x - s.x, p.y - s.y) > 3 { rightMoved = true }
        if rightMoved {
            onPan?((p.x - lastPoint.x) / max(bounds.width, 1), (p.y - lastPoint.y) / max(bounds.height, 1))
        }
        lastPoint = p
    }

    override func rightMouseUp(with e: NSEvent) {
        let p = convert(e.locationInWindow, from: nil)
        if !rightMoved { onRightClick?(normalized(p)) }
        rightStart = nil
    }

    override func scrollWheel(with e: NSEvent) {
        let p = convert(e.locationInWindow, from: nil)
        let dy = e.hasPreciseScrollingDeltas ? e.scrollingDeltaY : e.scrollingDeltaY * 8
        if dy == 0 { return }
        let factor = exp(-Double(dy) * 0.01)
        onScroll?(normalized(p), factor)
    }
}

struct FractalCanvas: NSViewRepresentable {
    @ObservedObject var model: FractalModel

    func makeNSView(context: Context) -> CanvasNSView {
        let v = CanvasNSView()
        let m = model
        v.onResize = { m.viewResized($0) }
        v.onSelectRect = { m.zoom(toNormalizedRect: $0) }
        v.onClick = { p, flags in m.click(at: p, modifiers: ClickModifiers(flags)) }
        v.onRightClick = { m.rightClick(at: $0) }
        v.onDoubleClick = { m.doubleClick(at: $0) }
        v.onScroll = { p, f in m.zoom(at: p, factor: f) }
        v.onOrbit = { dx, dy in m.orbit(dx: dx, dy: dy) }
        v.onPan = { dx, dy in m.pan(dx: dx, dy: dy) }
        v.onDragCancelled = { m.statusText = T("選択を取り消しました（esc）") }
        return v
    }

    func updateNSView(_ v: CanvasNSView, context: Context) {
        v.image = model.image
        v.is3D = model.mode == .relief || model.mode == .space
        v.displayZoom = CGFloat(model.displayZoom)
        v.dragSelects = model.mode == .relief
        // 計算に使う大きさが、いま見えている大きさとずれていたらここで直る
        v.reportSize()
    }
}

#endif  // os(macOS)
