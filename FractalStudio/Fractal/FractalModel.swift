import SwiftUI
#if os(macOS)
import AppKit
#endif
import UniformTypeIdentifiers
import simd

/// なぞる・つまむ操作 1 回分の結果。位置はどれも 0〜1（左上が原点）
struct TouchMove {
    /// 指の下にあった点。いまの表示範囲で見た位置
    var from: CGPoint
    /// 同じ点の、画面に出ている絵の上での位置。前の操作の絵がまだ届いていないときは from と違う
    var onImage: CGPoint
    /// 指を離した位置
    var to: CGPoint
    /// 表示範囲を何倍にするか（0.5 で 2 倍に拡大）
    var fraction: Double
}

/// 2D（数式）／高低差／3D フラクタル画面の状態とレンダリング制御
final class FractalModel: ObservableObject {
    // MARK: 設定
    @Published var mode: FractalDimensionMode = .plane {
        didSet { if mode != oldValue { modeChanged() } }
    }
    @Published var settings2D = Settings2D() {
        didSet { if settings2D != oldValue { formulaChanged() } }
    }
    @Published var region = Region2D(-0.6, 0, 3.6) {
        didSet { if region != oldValue { mapVersion += 1; scheduleRender() } }
    }
    @Published var baseRegion = Region2D(-0.6, 0, 3.6)
    @Published var colors = ColorSettings() {
        didSet { if colors != oldValue { colorsChanged() } }
    }
    @Published var gradient = GradientPalette.presets[0] {
        didSet { if gradient != oldValue { colorsChanged() } }
    }
    @Published var relief = ReliefSettings() {
        didSet { if relief != oldValue { reliefChanged(old: oldValue) } }
    }
    @Published var reliefCamera = ReliefRenderer.defaultCamera {
        didSet { if reliefCamera != oldValue { scheduleRender() } }
    }
    @Published var settings3D = Settings3D() {
        didSet { if settings3D != oldValue { scheduleRender() } }
    }
    @Published var camera = Fractal3DType.mandelbulb.defaultCamera {
        didSet { if camera != oldValue { scheduleRender() } }
    }

    // MARK: 出力・状態
    @Published var buddha = BuddhaSettings() {
        didSet { if buddha != oldValue { buddhaChanged(old: oldValue) } }
    }
    /// 画面に出ている絵。新しい絵が来たら、それまでの見かけの拡大（heldZoom）は役目を終える
    @Published var image: CGImage? {
        didSet {
            imageMode = mode
            if heldZoom != 1 { heldZoom = 1 }
        }
    }
    @Published var isRendering = false
    @Published var statusText = ""
    @Published var formulaError = ""
    @Published var methodText = ""
    @Published var gpuCompareNote = ""
    @Published var keyframes2D: [Region2D] = []
    @Published var keyframes3D: [Camera3D] = []
    @Published var autoKeyframe = false
    @Published var anim = AnimationSettings()
    @Published var autoZoom = AutoZoomSettings()
    /// 拡大先を探している間の進み具合
    @Published var searchProgress: Double?
    /// 書き出し中のコマ（画面に出して進み具合を目で見る）
    @Published var exportPreview: CGImage?
    @Published var exportProgress: Double? {
        didSet {
#if !os(macOS)
            // 動画を作っている間に画面が消えると、アプリごと止められて終わらない
            if (oldValue == nil) != (exportProgress == nil) { UIApplication.shared.isIdleTimerDisabled = exportProgress != nil }
#endif
        }
    }
    /// 描画の進み具合（0〜1）。分かるのはブッダブロだけ
    @Published private var renderProgress: Double?
    /// 画面に出す進み具合。書き出し中はそちらを優先する
    var progress: Double? { exportProgress ?? (isRendering ? renderProgress : nil) }
    @Published var stillSize: ExportSize = .fhd
    let metalAvailable = Renderer3D.hasDevice

    private(set) var viewPixelSize = CGSize(width: 1000, height: 700)
    /// 描画領域の大きさが分かったか（分かるまでは描かない）
    private var sized = false

    // 計算結果の使い回し。設定が変わるたびに番号を増やし、結果には作ったときの番号を付けておく。
    // 番号が同じなら計算し直さない（表示方式を切り替えて戻っただけなら、何も計算しなくてよい）
    /// 反復計算に効く設定（式・範囲・大きさ・軌道統計）の番号
    private var mapVersion = 1
    /// 高低差の地形の形と色に効く設定の番号
    private var lookVersion = 1
    private var terrainVersion: Int { mapVersion << 32 | lookVersion }
    private var planeMap: IterationMap?
    private var planeMapVersion = 0
    /// planeMap がなめらか仕上げまで済んだものか
    private var planeMapDone = false
    private var reliefMap: IterationMap?
    private var reliefMapVersion = 0
    /// まわりの地形の反復計算の結果（版は mapVersion）
    private var reliefOuterMaps: (version: Int, maps: [IterationMap])?
    private var reliefData: ReliefData?
    /// 見えている所だけの細かい地形と、その元にした全体の地形
    private var reliefWindow: (base: ReliefData, data: ReliefData)?
    /// 表示方式ごとの、描き終わった絵と、そのときの設定
    private typealias Finished = (inputs: RenderInputs, image: CGImage, method: String, status: String)
    private var finished: [FractalDimensionMode: Finished] = [:]
    /// 高低差の、描き方（ひとつ前の版かどうか）ごとの絵
    private var reliefLooks: [Bool: Finished] = [:]
    /// いま画面に出ている絵を描いた表示方式
    private var imageMode: FractalDimensionMode = .plane
    private var lastDepth: (values: [Float], w: Int, h: Int, camera: Camera3D)?
    /// 立体で 2 本指でつかんでいる点
    private var grabbed: SIMD3<Double>?
    private var token: CancelToken?
    private var exportToken: CancelToken?
    private var renderScheduled = false
    private var scheduleID = 0
    /// すぐに出す下絵を計算中か。この間は次の注文が来ても、下絵が出るまで少しだけ待つ
    /// （そうしないと、動かし続けている間は計算が打ち切られ続けて何も出ない）
    private var quickBusy = false
    private var quickStart = Date.distantPast
    private var renderAgain = false
    private var recolorToken: CancelToken?
    private var recolorBusy = false
    private var recolorAgain = false
    private let renderQueue = DispatchQueue(label: "fractal.render", qos: .userInitiated)
    private var buddhaSession: BuddhaSession?
    private var history2D: [Region2D] = []
    private var history3D: [Camera3D] = []
    private var interacting = false
    private var interactionEnd: DispatchWorkItem?

    init() {
        // GPU の準備（シェーダの組み立て）は時間がかかるので、裏で先に済ませておく
        DispatchQueue.global(qos: .userInitiated).async { [renderQueue] in
            _ = FractalGPU.shared.isAvailable
            // GPU と CPU の速さ比べは、描画と重ならないように同じ列で行う
            renderQueue.async { FractalGPU.shared.measureSpeed() }
            _ = Renderer3D.shared.isAvailable
        }
        // 最初の計算は描画領域の大きさが分かってから（viewResized）。念のため、来なければ仮の大きさで描く
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.5) { [weak self] in
            guard let self, !self.sized else { return }
            self.scheduleRender()
        }
    }

    /// 絵を決める設定ひとそろい。前に描いた絵をそのまま使えるかの判定に使う
    private struct RenderInputs: Equatable {
        var size: CGSize
        var gradient: GradientPalette
        var settings2D: Settings2D?
        var region: Region2D?
        var baseScale: Double?
        var colors: ColorSettings?
        var relief: ReliefSettings?
        var reliefCamera: Camera3D?
        var settings3D: Settings3D?
        var camera: Camera3D?
    }

    private var currentInputs: RenderInputs {
        var i = RenderInputs(size: viewPixelSize, gradient: gradient)
        if mode == .space {
            i.settings3D = settings3D
            i.camera = camera
        } else {
            i.settings2D = settings2D
            i.region = region
            i.baseScale = baseRegion.scale
            i.colors = colors
            if mode == .relief {
                i.relief = relief
                i.reliefCamera = reliefCamera
            }
        }
        return i
    }

    private func modeChanged() {
        heldZoom = 1
        pendingZoom = 1
        sliderZoom = nil
        frozenSliderRange = nil
        // 前に描いたときから何も変わっていなければ、その絵をそのまま出す
        if mode != .buddha, let f = finished[mode], f.inputs == currentInputs {
            stopRendering()
            scheduleID += 1             // 予約済みの計算も取りやめる
            renderScheduled = false
            isRendering = false
            image = f.image
            methodText = f.method
            statusText = f.status
            return
        }
        methodText = ""
        statusText = T("計算中…")
        scheduleRender(force: true)
    }

    /// 描き終わった絵を覚えておく
    private func remember(_ i: RenderInputs) {
        guard mode != .buddha, i == currentInputs, let image else { return }
        finished[mode] = (i, image, methodText, statusText)
        if mode == .relief { reliefLooks[relief.isPrevious] = finished[mode] }
    }

    /// tk で始めた計算の結果を、まだ画面に出してよいか
    private func isCurrent(_ tk: CancelToken) -> Bool { token === tk && !tk.isCancelled }

    // MARK: - 数式・種類

    func applyPreset(_ p: FormulaPreset) {
        var s = settings2D
        s.formula = p.formula
        s.z0 = p.z0
        s.julia = p.julia
        s.cRe = p.c.0
        s.cIm = p.c.1
        s.convergence = p.convergence
        s.bailout = p.bailout
        s.maxIter = p.maxIter
        history2D.removeAll()
        baseRegion = p.region
        settings2D = s
        region = p.region
    }

    private func formulaChanged() {
        var err = ""
        if FormulaEngine.compiled(settings2D, error: &err) == nil {
            formulaError = err
            return
        }
        formulaError = ""
        mapVersion += 1
        scheduleRender()
    }

    func selectType3D(_ t: Fractal3DType) {
        var s = settings3D
        s.type = t
        s.maxIter = t.defaultIter
        s.colorDensity = t == .mandelbox ? 0.5 : 2.0
        settings3D = s
        history3D.removeAll()
        camera = t.defaultCamera
    }

    func resetView() {
        switch mode {
        case .plane, .buddha:
            pushHistory()
            region = baseRegion
        case .relief:
            reliefCamera = ReliefRenderer.defaultCamera
        case .space:
            pushHistory()
            camera = settings3D.type.defaultCamera
        }
    }

    func undoView() {
        if mode == .space { if let c = history3D.popLast() { camera = c } }
        else if let r = history2D.popLast() { region = r }
    }

    var canUndo: Bool { mode == .space ? !history3D.isEmpty : !history2D.isEmpty }

    private func pushHistory() {
        if mode == .space {
            history3D.append(camera)
            if history3D.count > 300 { history3D.removeFirst() }
        } else {
            history2D.append(region)
            if history2D.count > 300 { history2D.removeFirst() }
        }
    }

    // MARK: - キャンバス操作

    private var resizeWork: DispatchWorkItem?

    /// 描画領域の大きさが変わったとき。サイズが落ち着いてから描き直す（チラつき防止）
    func viewResized(_ size: CGSize) {
        let w = max(16, size.width.rounded()), h = max(16, size.height.rounded())
        if sized && abs(w - viewPixelSize.width) < 2 && abs(h - viewPixelSize.height) < 2 { return }
        let first = !sized
        sized = true
        viewPixelSize = CGSize(width: w, height: h)
        resizeWork?.cancel()
        let item = DispatchWorkItem { [weak self] in
            guard let self else { return }
            self.mapVersion += 1
            self.scheduleRender()
        }
        resizeWork = item
        DispatchQueue.main.asyncAfter(deadline: .now() + (first ? 0.01 : 0.3), execute: item)
    }

    // MARK: - 画面上のズーム（スライダ・±ボタン）

    /// 拡大率の常用対数
    var zoomExponent: Double {
        get {
            switch mode {
            case .space:
                return log10(max(1e-300, settings3D.type.defaultCamera.distance / max(1e-300, camera.distance)))
            default:
                return log10(max(1e-300, baseRegion.scale / max(1e-300, region.scale)))
            }
        }
        set {
            let v = min(max(newValue, zoomRange.lowerBound), zoomRange.upperBound)
            switch mode {
            case .space:
                var c = camera
                c.distance = settings3D.type.defaultCamera.distance / pow(10, v)
                camera = c
            default:
                var r = region
                r.scale = baseRegion.scale / pow(10, v)
                region = r
            }
        }
    }

    /// 到達できる深さ（計算方式による）
    var zoomRange: ClosedRange<Double> {
        switch mode {
        case .space: return -1...8
        case .buddha: return -1...10
        default:
            var err = ""
            let pert = FormulaEngine.compiled(settings2D, error: &err)?.perturbable ?? false
            return -1...(pert ? 300.0 : 28.0)
        }
    }

    /// スライダで動かしている途中の値（離すまで計算しない）
    @Published var sliderZoom: Double?
    private var frozenSliderRange: ClosedRange<Double>?

    var zoomSliderValue: Double {
        get { sliderZoom ?? zoomExponent }
        set { sliderZoom = min(max(newValue, zoomSliderRange.lowerBound), zoomSliderRange.upperBound) }
    }

    /// スライダの範囲：今の拡大率の前後 ±8 桁（ドラッグ中は固定）
    var zoomSliderRange: ClosedRange<Double> {
        if let r = frozenSliderRange { return r }
        let cur = zoomExponent, full = zoomRange
        let lo = max(full.lowerBound, cur - 8), hi = min(full.upperBound, max(cur + 8, lo + 1))
        return lo...hi
    }

    /// ドラッグ中の画面上の拡大（計算せずに今の画像を拡大・縮小して見せる）
    var displayZoom: Double {
        var z = pendingZoom * heldZoom
        if let s = sliderZoom { z *= pow(10, s - zoomExponent) }
        return min(64, max(1.0 / 64, z))
    }

    /// ホイールでの拡大のうち、まだ計算に反映していない分
    @Published var pendingZoom: Double = 1
    /// 拡大率を確定してから新しい絵が届くまでの間、いまの絵を拡大して見せておく分。
    /// これが無いと、指やスライダを離した瞬間に元の大きさへ戻って見える
    @Published private(set) var heldZoom: Double = 1
    private var wheelWork: DispatchWorkItem?

    private var zoomExponentRaw: Double { log10(max(1e-300, baseRegion.scale / max(1e-300, region.scale))) }

    var zoomLabel: String {
        let e = sliderZoom ?? zoomExponent
        if e < 4 { return String(format: "×%.3g", pow(10, e)) }
        return String(format: "×10^%.1f", e)
    }

    /// ボタンでの拡大縮小（factor < 1 で拡大）。画面中央を中心に
    func zoomStep(_ factor: Double) {
        pushHistory()
        heldZoom /= factor
        switch mode {
        case .space:
            if factor < 1 { aimAtSurface() }
            camera.distance = max(1e-9, camera.distance * factor)
        default:
            var r = region
            r.scale = region.scale * factor
            region = r
        }
    }

    /// 立体に近づく前に、画面中央に見えている表面を注視点にする。
    /// 物の中心を注視したまま近づくと、物の中に入って真っ黒になってしまう
    private func aimAtSurface() {
        guard let hit = hitPoint(at: CGPoint(x: 0.5, y: 0.5)) else { return }
        retarget(&camera, to: hit)
    }

    func zoomSliderEditing(_ editing: Bool) {
        // 画面の更新中に呼ばれることがあるので、次の周回で処理する（"Publishing changes from within view updates" の警告対策）
        DispatchQueue.main.async { [weak self] in self?.applySliderEditing(editing) }
    }

    private func applySliderEditing(_ editing: Bool) {
        if editing {
            frozenSliderRange = zoomSliderRange
            sliderZoom = zoomExponent
        } else {
            if let v = sliderZoom, abs(v - zoomExponent) > 1e-6 {
                pushHistory()
                heldZoom *= pow(10, v - zoomExponent)
                if mode == .space, v > zoomExponent { aimAtSurface() }
                zoomExponent = v
            }
            sliderZoom = nil
            frozenSliderRange = nil
        }
    }

    // ------------------------------------------------------------ カメラのスライダ（絵の右下）

    /// 距離のスライダを動かしている間の基準。近い所ほど細かく動くように、対数で扱う
    private struct DistanceDrag {
        var value: Double                    // つまみの位置（距離の常用対数）
        let origin: Double                   // 動かし始めたときの位置
        let distance: Double                 // 動かし始めたときの距離
        let range: ClosedRange<Double>       // 途中で範囲が変わると、つまみが跳ねる
    }
    @Published private var distanceDrag: DistanceDrag?

    var cameraDistance: Double { mode == .relief ? reliefCamera.distance : camera.distance }
    var cameraFov: Double { mode == .relief ? reliefCamera.fov : camera.fov }
    private var distanceExponent: Double { log10(max(1e-9, cameraDistance)) }

    var distanceSliderRange: ClosedRange<Double> {
        if let d = distanceDrag { return d.range }
        // 指でもっと近づいているときは、そこまで届くように広げる
        let v = distanceExponent
        return mode == .relief ? min(log10(0.05), v)...max(1, v) : min(-3, v)...max(log10(20), v)
    }

    var distanceSliderValue: Double {
        get { distanceDrag?.value ?? distanceExponent }
        set {
            if distanceDrag == nil { beginDistanceDrag() }
            guard let d = distanceDrag, newValue != d.value else { return }
            distanceDrag?.value = newValue
            beginInteraction()
            let to = d.distance * pow(10, newValue - d.origin)
            if mode == .relief { reliefCamera.distance = to } else { camera.distance = to }
        }
    }

    private func beginDistanceDrag() {
        let v = distanceExponent, range = distanceSliderRange
        if mode == .space {
            pushHistory()
            aimAtSurface()       // 見え方は変わらない。物の中まで入ってしまわないようにする
        }
        distanceDrag = DistanceDrag(value: v, origin: v, distance: cameraDistance, range: range)
    }

    func distanceSliderEditing(_ editing: Bool) {
        guard !editing else { return }
        DispatchQueue.main.async { [weak self] in self?.distanceDrag = nil }
    }

    var fovSliderRange: ClosedRange<Double> { mode == .relief ? 10...90 : 5...100 }

    var fovSliderValue: Double {
        get { min(max(cameraFov, fovSliderRange.lowerBound), fovSliderRange.upperBound) }
        set {
            guard newValue != cameraFov else { return }
            beginInteraction()
            if mode == .relief { reliefCamera.fov = newValue } else { camera.fov = newValue }
        }
    }

    func fovSliderEditing(_ editing: Bool) {
        guard editing, mode == .space else { return }
        DispatchQueue.main.async { [weak self] in self?.pushHistory() }
    }

    private var aspectHW: Double { Double(viewPixelSize.height / max(1, viewPixelSize.width)) }

    /// 正規化画面座標 → 中心からのずれ（複素平面）
    private func offsetAt(_ n: CGPoint) -> (dx: Double, dy: Double) {
        ((Double(n.x) - 0.5) * region.scale, (0.5 - Double(n.y)) * region.scale * aspectHW)
    }

    private func shifted(_ r: Region2D, dx: Double, dy: Double, scale: Double) -> Region2D {
        var n = r
        n.scale = scale
        let dg = n.digits
        n.cx = BigNum.offset(r.cx, dx, digits: dg)
        n.cy = BigNum.offset(r.cy, dy, digits: dg)
        return n
    }

    func zoom(toNormalizedRect r: CGRect) {
        let frac = Double(max(r.width, r.height))
        guard frac > 0.0005 else { return }
        switch mode {
        case .plane, .buddha:
            if autoKeyframe && keyframes2D.isEmpty { keyframes2D.append(region) }
            pushHistory()
            let o = offsetAt(CGPoint(x: r.midX, y: r.midY))
            region = shifted(region, dx: o.dx, dy: o.dy, scale: region.scale * frac)
            if autoKeyframe { keyframes2D.append(region) }
        case .relief:
            // 地形上の選択範囲 → 2D の表示範囲を拡大
            guard let d = reliefData,
                  let hit = ReliefRenderer.pick(d, settings: relief, camera: reliefCamera, width: Int(viewPixelSize.width / 2),
                                                height: Int(viewPixelSize.height / 2), u: Double(r.midX), v: Double(r.midY)) else { return }
            let o = ReliefRenderer.worldToComplexOffset(d, x: hit.x, z: hit.z)
            if autoKeyframe && keyframes2D.isEmpty { keyframes2D.append(region) }
            pushHistory()
            region = shifted(d.region, dx: o.dx, dy: o.dy, scale: d.region.scale * frac * 1.5)
            if autoKeyframe { keyframes2D.append(region) }
        case .space:
            if autoKeyframe && keyframes3D.isEmpty { keyframes3D.append(camera) }
            pushHistory()
            zoom3D(center: CGPoint(x: r.midX, y: r.midY), fraction: frac)
            if autoKeyframe { keyframes3D.append(camera) }
        }
    }

    func zoom(at point: CGPoint, factor: Double) {
        switch mode {
        case .plane, .buddha:
            let o = offsetAt(point)
            region = shifted(region, dx: o.dx * (1 - factor), dy: o.dy * (1 - factor), scale: region.scale * factor)
        case .relief:
            // 高低差：カメラを近づけるのではなく複素平面の範囲を狭めて計算し直す（拡大しても細部が出る）。
            // ホイールを回している間は今の画像を拡大して見せ、止まったら計算する
            pendingZoom = min(1e6, max(1e-6, pendingZoom / factor))
            wheelWork?.cancel()
            let item = DispatchWorkItem { [weak self] in
                guard let self else { return }
                let z = self.pendingZoom
                self.pendingZoom = 1
                if abs(z - 1) > 1e-3 {
                    var r = self.region
                    r.scale = self.region.scale / z
                    self.heldZoom *= z
                    self.region = r
                }
            }
            wheelWork = item
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.3, execute: item)
        case .space:
            camera.distance = max(1e-6, camera.distance * factor)
        }
    }

    /// ダブルクリック・ダブルタップ：その点を 2 倍に拡大（計算し直す）
    func doubleClick(at point: CGPoint) {
        switch mode {
        case .plane, .buddha:
            pushHistory()
            zoom(at: point, factor: 0.5)
        case .relief:
            let s = 1.0 / 3.0     // 範囲選択の拡大は 選択幅×1.5 なので、1/3 で 2 倍
            zoom(toNormalizedRect: CGRect(x: Double(point.x) - s / 2, y: Double(point.y) - s / 2, width: s, height: s))
        case .space:
            break
        }
    }

    /// 1 回のクリック。何も押していなければ何もしない
    /// （平面で拡大していた頃は、ボタンを押し損ねたときに絵が拡大されてしまった）
    func click(at point: CGPoint, modifiers: ClickModifiers) {
        switch mode {
        case .plane, .buddha:
            if modifiers.contains(.option) { pickJulia(at: point); return }
            guard modifiers.contains(.shift) else { return }
            pushHistory()
            zoom(at: point, factor: 2.0)
        case .relief:
            if modifiers.contains(.option), let d = reliefData,
               let hit = ReliefRenderer.pick(d, settings: relief, camera: reliefCamera, width: Int(viewPixelSize.width / 2),
                                             height: Int(viewPixelSize.height / 2), u: Double(point.x), v: Double(point.y)) {
                retarget(&reliefCamera, to: hit)
            }
        case .space:
            if modifiers.contains(.option), let hit = hitPoint(at: point) {
                pushHistory()
                retarget(&camera, to: hit)
            }
        }
    }

    private func retarget(_ cam: inout Camera3D, to hit: SIMD3<Double>) {
        let pos = cam.position
        guard simd_length(pos - hit) > 1e-9 else { return }     // 向きが決まらない
        var c = cam
        c.target = hit
        c.distance = max(1e-6, simd_length(pos - hit))
        let u = simd_normalize(pos - hit)
        c.pitch = asin(max(-1, min(1, u.y)))
        c.yaw = atan2(u.x, u.z)
        cam = c
    }

    func rightClick(at point: CGPoint) {
        switch mode {
        case .plane, .buddha:
            pushHistory()
            zoom(at: point, factor: 2.0)
        case .relief:
            pushHistory()
            var r = region
            r.scale = region.scale * 2
            region = r
        case .space: camera.distance *= 1.6
        }
    }

    func pan(dx: CGFloat, dy: CGFloat) {
        switch mode {
        case .plane, .buddha:
            region = shifted(region, dx: -Double(dx) * region.scale, dy: Double(dy) * region.scale * aspectHW, scale: region.scale)
        case .relief:
            beginInteraction()
            panCamera(&reliefCamera, dx: dx, dy: dy)
        case .space:
            beginInteraction()
            panCamera(&camera, dx: dx, dy: dy, at: grabbed)
        }
    }

    /// 指でなぞった・つまんだ結果をまとめて反映する（指を離したときに 1 回だけ呼ぶ）。
    /// 指の下にあった点が、指を離した所に来るようにする
    func applyGesture(_ g: TouchMove) {
        guard g.fraction > 0, g.fraction.isFinite, mode != .space else { return }
        pushHistory()
        if mode == .relief {
            region = reliefRegion(after: g)
        } else {
            let a = offsetAt(g.from), b = offsetAt(g.to)
            region = shifted(region, dx: a.dx - b.dx * g.fraction, dy: a.dy - b.dy * g.fraction, scale: region.scale * g.fraction)
        }
    }

    /// 高低差で指を動かしたあとの表示範囲。
    /// 指の下の地形の点を求め、その点が離した所（同じ高さの水平面の上）に来るように範囲をずらす
    private func reliefRegion(after g: TouchMove) -> Region2D {
        let scale = region.scale * g.fraction
        let W = max(1, viewPixelSize.width), H = max(1, viewPixelSize.height)
        guard let d = reliefData else { return shifted(region, dx: 0, dy: 0, scale: scale) }
        let cam = reliefCamera, eye = cam.position
        let wide = d.outer.isEmpty ? 1.0 : 6.0       // まわりも描いているときは、そこもつかめる
        let half = Double(d.gw) / Double(d.gh) * wide
        /// 画面の点の先にある、高さ y の水平面の点。地形の外は縁に寄せる
        func onLevel(_ p: CGPoint, _ y: Double) -> SIMD3<Double>? {
            let v = cam.rayDirection(u: Double(p.x), v: Double(p.y), aspect: Double(W / H))
            guard abs(v.y) > 1e-4 else { return nil }
            let t = (y - eye.y) / v.y
            guard t > 0 else { return nil }
            let q = eye + v * t
            return SIMD3(max(-half, min(half, q.x)), y, max(-wide, min(wide, q.z)))
        }
        // 前の操作の絵がまだ届いていないときは、いま出ている絵（＝前の地形）の上の位置で探す
        let seen = d.region == region ? g.from : g.onImage
        let hit = ReliefRenderer.pick(d, settings: relief, camera: cam, width: Int(W / 2), height: Int(H / 2),
                                      u: Double(seen.x), v: Double(seen.y)) ?? onLevel(seen, 0)
        guard let a = hit, let b = onLevel(g.to, a.y) else { return shifted(region, dx: 0, dy: 0, scale: scale) }
        let oa = ReliefRenderer.worldToComplexOffset(d, x: a.x, z: a.z)
        let ob = ReliefRenderer.worldToComplexOffset(d, x: b.x, z: b.z)
        let k = scale / d.region.scale
        return shifted(d.region, dx: oa.dx - ob.dx * k, dy: oa.dy - ob.dy * k, scale: scale)
    }

    /// 立体で 2 本指を置いた。その点（物の表面。背景なら注視点と同じ奥行き）を、離すまで基準にする
    func grab(at point: CGPoint) {
        guard mode == .space else { return }
        if let hit = hitPoint(at: point) { grabbed = hit; return }
        let v = camera.rayDirection(u: Double(point.x), v: Double(point.y), aspect: 1 / aspectHW)
        grabbed = camera.position + v * (camera.distance / max(1e-3, simd_dot(v, camera.basis().fwd)))
    }

    /// 立体でつまんだ。向きを変えずに、つかんだ点へ近づく・離れる（その点は画面の同じ所に留まる）
    func dolly(_ factor: Double) {
        guard mode == .space, factor > 0, factor.isFinite else { return }
        beginInteraction()
        let f = max(factor, 1e-6 / camera.distance)
        var c = camera
        if let a = grabbed { c.target = a + (c.target - a) * f }
        c.distance *= f
        camera = c
    }

    private func panCamera(_ cam: inout Camera3D, dx: CGFloat, dy: CGFloat, at grabbed: SIMD3<Double>? = nil) {
        let b = cam.basis()
        // つかんだ点があれば、その奥行きで指に付いてくる速さにする
        let depth = grabbed.map { max(1e-9, simd_dot($0 - b.pos, b.fwd)) } ?? cam.distance
        let k = depth * tan(cam.fov * .pi / 360) * 2
        cam.target = cam.target - b.right * (Double(dx) * k / aspectHW) + b.up * (Double(dy) * k)
    }

    func orbit(dx: CGFloat, dy: CGFloat) {
        if mode == .relief {
            beginInteraction()
            reliefCamera.yaw -= Double(dx) * 0.008
            reliefCamera.pitch = max(0.03, min(1.55, reliefCamera.pitch + Double(dy) * 0.008))
        } else {
            beginInteraction()
            camera.yaw -= Double(dx) * 0.008
            camera.pitch = max(-1.55, min(1.55, camera.pitch + Double(dy) * 0.008))
        }
    }

    /// ドラッグ中は低解像度で描く
    private func beginInteraction() {
        interacting = true
        interactionEnd?.cancel()
        let w = DispatchWorkItem { [weak self] in
            self?.interacting = false
            self?.scheduleRender()
        }
        interactionEnd = w
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.25, execute: w)
    }

    private func pickJulia(at point: CGPoint) {
        guard !settings2D.julia else { return }
        let o = offsetAt(point)
        let x = region.cxDouble + o.dx, y = region.cyDouble + o.dy
        var s = settings2D
        s.julia = true
        s.cRe = x
        s.cIm = y
        s.z0 = "0"
        history2D.removeAll()
        settings2D = s
        baseRegion = Region2D(0, 0, 3.6)
        region = baseRegion
        statusText = String(format: T("ジュリア集合 c = %.8f %+.8fi"), x, y)
    }

    private func hitPoint(at n: CGPoint) -> SIMD3<Double>? {
        guard let d = lastDepth else { return nil }
        let camera = d.camera            // 奥行きは、その絵を描いたときのカメラで測ったもの
        let aspect = Double(d.w) / Double(d.h)
        let cx = Int(Double(n.x) * Double(d.w)), cy = Int(Double(n.y) * Double(d.h))
        var best: (t: Double, ox: Int, oy: Int)? = nil
        let rad = max(2, d.w / 100)
        for oy in -rad...rad {
            for ox in -rad...rad {
                let x = cx + ox, y = cy + oy
                guard x >= 0, y >= 0, x < d.w, y < d.h else { continue }
                let t = Double(d.values[y * d.w + x])
                if t > 0 {
                    if let b = best, b.ox * b.ox + b.oy * b.oy <= ox * ox + oy * oy { continue }
                    best = (t, ox, oy)
                }
            }
        }
        guard let b = best else { return nil }
        let u = (Double(cx + b.ox) + 0.5) / Double(d.w), v = (Double(cy + b.oy) + 0.5) / Double(d.h)
        return camera.position + camera.rayDirection(u: u, v: v, aspect: aspect) * b.t
    }

    private func zoom3D(center: CGPoint, fraction: Double) {
        if let hit = hitPoint(at: center), simd_length(hit - camera.position) > 1e-12 {
            let pos = camera.position
            let dist = simd_length(hit - pos)
            let u = simd_normalize(pos - hit)
            var c = camera
            c.target = hit
            c.distance = max(1e-6, dist * fraction)
            c.pitch = asin(max(-1, min(1, u.y)))
            c.yaw = atan2(u.x, u.z)
            camera = c
        } else {
            camera.distance = max(1e-6, camera.distance * fraction)
        }
    }

    // MARK: - レンダリング

    /// 描き直しを頼む。続けて呼ばれても 1 回にまとめる。
    /// force：下絵を待たずに、いますぐ前の計算を捨てる（表示方式の切り替えなど）
    func scheduleRender(force: Bool = false, delay: Double = 0.02) {
        if !force, quickBusy {
            // 下絵がもうすぐ出る。出してから次を描く（動かしている間も絵が付いてくるように）。
            // ただし長くは待たない
            let left = 0.4 - Date().timeIntervalSince(quickStart)
            if left > 0 {
                if !renderAgain {
                    renderAgain = true
                    let tk = token
                    DispatchQueue.main.asyncAfter(deadline: .now() + left) { [weak self] in
                        guard let self, self.renderAgain, self.token === tk else { return }
                        self.scheduleRender(force: true)
                    }
                }
                return
            }
        }
        stopRendering()
        if renderScheduled { return }
        renderScheduled = true
        scheduleID += 1
        let id = scheduleID
        DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak self] in
            guard let self, self.scheduleID == id else { return }
            self.renderScheduled = false
            self.startRender()
        }
    }

    /// 進行中の計算を捨てる
    private func stopRendering() {
        token?.cancel()
        recolorToken?.cancel()
        quickBusy = false
        renderAgain = false
    }

    /// 下絵ができた。次の注文が待っていればすぐに出して取りかかる。
    /// 戻り値が false なら、この計算の続き（仕上げ）はもう要らない
    @discardableResult
    private func quickDone(_ tk: CancelToken, _ img: CGImage?, showNow: Bool) -> Bool {
        guard isCurrent(tk) else { return false }
        quickBusy = false
        let again = renderAgain
        if let img, showNow || again { image = img }
        if again { scheduleRender(force: true, delay: 0) }
        return !again
    }

    private func colorsChanged() {
        if mode == .buddha { retoneBuddha(); return }
        lookVersion += 1
        // 軌道統計を使う着色方式に変えたときは反復計算からやり直す
        if let k = (mode == .relief ? reliefMap : planeMap)?.orbitKey, k != colors.orbitKey,
           colors.method.orbitStat != 0 || k != [0] {
            mapVersion += 1
        }
        if mode == .plane, planeMap != nil, planeMapVersion == mapVersion, !isRendering {
            recolor()
        } else {
            scheduleRender()
        }
    }

    /// 反復計算はそのままで色だけ塗り直す。まず間引いた下絵を出し、そのあと仕上げる。
    /// スライダを動かしている間は下絵だけを次々に出す（全画素の着色を何十回もためない）
    private func recolor() {
        guard let map = planeMap else { return }
        recolorToken?.cancel()
        if recolorBusy { recolorAgain = true; return }
        recolorBusy = true
        let tk = CancelToken()
        recolorToken = tk
        let c = colors, lut = gradient.lut(1024), ver = mapVersion, inputs = currentInputs
        renderQueue.async { [weak self] in
            let q = FormulaEngine.colorize(map.thinned(to: RenderBudget.quickPixels), colors: c, lut: lut)
            DispatchQueue.main.async {
                guard let self else { return }
                self.recolorBusy = false
                let again = self.recolorAgain
                self.recolorAgain = false
                guard self.mode == .plane, self.mapVersion == ver else { return }
                if let q { self.image = q }
                if again { self.recolor() }
            }
            guard let img = FormulaEngine.colorize(map, colors: c, lut: lut, token: tk) else { return }
            DispatchQueue.main.async {
                guard let self, !tk.isCancelled, self.recolorToken === tk, self.mode == .plane, self.mapVersion == ver else { return }
                self.image = img
                self.remember(inputs)
            }
        }
    }

    private func reliefChanged(old: ReliefSettings) {
        if old.isPrevious != relief.isPrevious {
            lookVersion += 1
            // 見比べるために行き来するので、前に描いた絵があればすぐに出す
            if mode == .relief, let f = reliefLooks[relief.isPrevious], f.inputs == currentInputs {
                stopRendering()
                scheduleID += 1
                renderScheduled = false
                isRendering = false
                image = f.image
                methodText = f.method
                statusText = f.status
                finished[.relief] = f
            } else {
                scheduleRender()
            }
            return
        }
        // 光やカメラだけなら地形は作り直さない
        var a = old, b = relief
        a.lightAzimuth = 0; b.lightAzimuth = 0
        a.lightElevation = 0; b.lightElevation = 0
        a.shadows = false; b.shadows = false
        a.specular = 0; b.specular = 0
        a.fog = 0; b.fog = 0
        a.supersample = false; b.supersample = false
        a.bgTop = .black; b.bgTop = .black
        a.bgBottom = .black; b.bgBottom = .black
        a.water = false; b.water = false
        a.waterLevel = 0; b.waterLevel = 0
        a.shininess = 0; b.shininess = 0
        a.shadeSoftness = 0; b.shadeSoftness = 0
        a.fill = 0; b.fill = 0
        a.brightness = 1; b.brightness = 1
        if a != b { lookVersion += 1 }
        scheduleRender()
    }

    /// 地形グリッドの大きさ：出力画素数 × 細かさ（上限 4096 幅・約1600万点）
    static func gridSize(_ w: Int, _ h: Int, detail: Double, maxCells: Double = 24_000_000) -> (Int, Int) {
        let aspect = Double(max(1, h)) / Double(max(1, w))
        var gw = Double(max(64, w)) * detail
        gw = min(gw, 8192, (maxCells / aspect).squareRoot())
        let iw = max(64, Int(gw))
        return (iw, max(32, Int(Double(iw) * aspect)))
    }

    /// 高さで色付けするときに使うグラデーションの範囲（最後の色の位置まで）
    private var tintRange: Float {
        Float(max(0.05, gradient.sortedStops.last?.position ?? 1))
    }

    // MARK: - 高低差のスタイル

    func applyReliefStyle(_ st: ReliefStyle) {
        var r = ReliefSettings()
        var cam = ReliefRenderer.defaultCamera
        var col = colors
        col.method = .smooth
        switch st {
        case .map44:
            r.mapping = .potential
            r.steepness = 2.2
            r.maxSlope = 0
            r.heightScale = 0.3
            r.heightTint = 0.6
            r.specular = 0.8
            r.shininess = 60
            r.fog = 0
            r.ao = 0.6
            r.lightAzimuth = -160
            r.lightElevation = 40
            r.fill = 0                  // 背景の空が明るいので、足さなくてよい
            r.brightness = 1
            r.bgTop = RGB(hex: 0xF2F2F2)
            r.bgBottom = RGB(hex: 0xA8A8A8)
            cam = Camera3D(tx: 0, ty: 0, tz: 0.15, distance: 2.2, yaw: 0, pitch: 0.85, fov: 40)
            col.interior = RGB(hex: 0xC8261C)
            gradient = GradientPalette.named("Map 44（銀と赤）")
        case .mountain:
            r.mapping = .potential
            r.steepness = 1.6
            r.maxSlope = 0
            r.heightScale = 0.45
            r.heightTint = 1
            r.specular = 0.1
            r.fog = 0.25
            r.water = true
            r.waterLevel = 0.06
            r.fill = 0                  // 背景の空が明るいので、足さなくてよい
            r.brightness = 1
            r.bgTop = RGB(hex: 0x6E9CD8)
            r.bgBottom = RGB(hex: 0xDCE6F0)
            cam = Camera3D(tx: 0, ty: 0, tz: 0.1, distance: 2.0, yaw: 0.3, pitch: 0.45, fov: 45)
            col.interior = RGB(hex: 0xF4F6FA)
            gradient = GradientPalette.named("地形（海から雪）")
        case .gentle:
            r.mapping = .potential
            r.steepness = 1.8
            r.heightScale = 0.25
            r.despike = 0.8
            r.maxSlope = 1.2
            r.topRound = 0.5
            r.shadeSoftness = 0.5
            r.heightTint = 1
            r.specular = 0.3
            r.fog = 0.1
            r.fill = 0                  // 背景の空が明るいので、足さなくてよい
            r.brightness = 1
            r.bgTop = RGB(hex: 0xBFD3EA)
            r.bgBottom = RGB(hex: 0xF1F1EE)
            cam = Camera3D(tx: 0, ty: 0, tz: 0.1, distance: 2.2, yaw: 0.2, pitch: 0.7, fov: 42)
            col.interior = RGB(hex: 0x7A5A3A)
            gradient = GradientPalette.named("地形（海から雪）")
        case .towers:
            r.mapping = .log
            r.columns = true
            r.maxSlope = 0
            r.columnSize = 6
            r.columnGap = 0.35
            r.heightScale = 0.45
            r.specular = 0.5
            cam = Camera3D(tx: 0, ty: 0, tz: 0, distance: 2.4, yaw: 0.4, pitch: 0.75, fov: 45)
        case .night:
            break
        }
        r.setClassic(relief.isClassic)
        r.extend = relief.extend
        r.previous = relief.previous
        colors = col
        relief = r
        reliefCamera = cam
    }

    /// 画面に出す絵の大きさ。iPhone / iPad では計算の量を抑えて、拡大して表示する
    private var displaySize: (Int, Int) {
        RenderBudget.fit(max(16, Int(viewPixelSize.width)), max(16, Int(viewPixelSize.height)),
                         limit: RenderBudget.displayPixels)
    }

    private func startRender() {
        token?.cancel()
        let tk = CancelToken()
        token = tk
        let (w, h) = displaySize
        isRendering = true
        renderProgress = nil
        quickBusy = mode != .buddha
        quickStart = Date()
        let start = Date()
        if mode != .buddha { buddhaSession = nil }
        switch mode {
        case .plane: render2D(tk, w, h, start)
        case .relief: renderRelief(tk, w, h, start)
        case .space: render3D(tk, w, h, start)
        case .buddha: renderBuddha(tk, w, h, start)
        }
    }

    // MARK: - ブッダブロ

    private func buddhaChanged(old: BuddhaSettings) {
        guard mode == .buddha else { return }
        if buddha.sameAccumulation(old) {
            if buddha.targetMillions > old.targetMillions && !isRendering { scheduleRender(); return }
            retoneBuddha()
        } else {
            scheduleRender()
        }
    }

    /// 使う人がグラデーションを選び直した。ブッダブロは、層の色で塗っている間はグラデーションを使わないので、
    /// 選んでも何も変わらないことが無いように切り替える
    func pickGradient(_ g: GradientPalette) {
        gradient = g
        if mode == .buddha, !buddha.gradientOn { buddha.gradientOn = true }
    }

    /// 蓄積はそのままで見た目だけ描き直す
    private func retoneBuddha() {
        guard let sess = buddhaSession else { return }
        let look = buddha, grad = gradient
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let img = sess.image(look: look, gradient: grad)
            DispatchQueue.main.async {
                guard let self, self.buddhaSession === sess else { return }
                self.image = img
            }
        }
    }

    private func renderBuddha(_ tk: CancelToken, _ w: Int, _ h: Int, _ start: Date) {
        var err = ""
        guard let f = FormulaEngine.compiled(settings2D, error: &err) else {
            isRendering = false
            formulaError = err
            return
        }
        let bs = buddha, s2 = settings2D, r = region, first = gradient
        let rw = max(16, Int(Double(w) * bs.resolution)), rh = max(16, Int(Double(h) * bs.resolution))
        guard let sess = BuddhaSession(formula: f, settings: bs, settings2D: s2, region: r, width: rw, height: rh,
                                       seed: UInt32.random(in: 1...UInt32.max)) else {
            isRendering = false
            return
        }
        buddhaSession = sess
        let target = Int64(bs.targetMillions * 1_000_000)
        methodText = sess.methodName
        statusText = T("計算中…")
        renderProgress = 0
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            var batch: Int64 = 200_000
            var lastShow = Date.distantPast, imageCost = 0.0
            while sess.samples < target && !tk.isCancelled {
                let t0 = Date()
                sess.run(min(batch, target - sess.samples), token: tk)
                if tk.isCancelled { break }
                // 1 回分が 0.3 秒ほどになるように調整する。まとめすぎると、
                // 遅い端末で絵も進み具合も長いこと動かなくなる
                let pace = 0.3 / max(1e-3, Date().timeIntervalSince(t0))
                batch = min(8_000_000, max(50_000, Int64(Double(batch) * min(2, pace))))
                // 絵は 0.4 秒おき程度。絵づくりが重い端末では、計算の時間を食わないように間を空ける
                var img: CGImage?
                if Date().timeIntervalSince(lastShow) > max(0.4, imageCost * 12) || sess.samples >= target {
                    let look = DispatchQueue.main.sync { self?.buddha ?? bs }
                    let grad = DispatchQueue.main.sync { self?.gradient } ?? first
                    let t1 = Date()
                    img = sess.image(look: look, gradient: grad)
                    lastShow = Date()
                    imageCost = lastShow.timeIntervalSince(t1)
                }
                // 進み具合は毎回知らせる
                let n = sess.samples
                DispatchQueue.main.async {
                    guard let self, self.isCurrent(tk) else { return }
                    if let img { self.image = img }
                    let el = Date().timeIntervalSince(start), done = min(1, Double(n) / Double(max(1, target)))
                    self.renderProgress = done
                    self.statusText = String(format: T("標本 %.1f / %.0f 百万  %.1f秒"), Double(n) / 1e6, Double(target) / 1e6, el)
                        + (done < 1 && el > 1 ? String(format: T("（残り約 %@）"), Self.timeText(el / done * (1 - done))) : "")
                }
            }
            DispatchQueue.main.async {
                guard let self, self.isCurrent(tk) else { return }
                self.isRendering = false
            }
        }
    }

    /// 標本をさらに追加する
    func addBuddhaSamples() {
        buddha.targetMillions *= 2
    }

    private func render2D(_ tk: CancelToken, _ w: Int, _ h: Int, _ start: Date) {
        var err = ""
        guard let f = FormulaEngine.compiled(settings2D, error: &err) else {
            quickBusy = false
            isRendering = false
            formulaError = err
            return
        }
        // 反復計算が済んでいるなら色だけ塗る（別の表示方式で色を変えて戻ってきたとき）
        if planeMap != nil, planeMapVersion == mapVersion, planeMapDone {
            quickBusy = false
            isRendering = false
            recolor()
            return
        }
        let s = settings2D, r = region, c = colors, lut = gradient.lut(1024), base = baseRegion.scale
        let ver = mapVersion, inputs = currentInputs
        // 別の表示方式の絵が出たままなら、下絵でもよいのですぐに差し替える
        let stale = imageMode != .plane || image == nil
        renderQueue.async { [weak self] in
            // 粗い下絵。本番がすぐ終わるときは出さない（チラつき防止）
            let (qw, qh) = RenderBudget.fit(max(8, w / 4), max(8, h / 4), limit: RenderBudget.quickPixels)
            var pre: CGImage?
            if var m = FormulaEngine.compute(f, settings: s, region: r, baseScale: base, width: qw, height: qh, token: tk, colors: c, quick: true) {
                m.gradScale = Float(qw) / Float(w)
                pre = FormulaEngine.colorize(m, colors: c, lut: lut, token: tk)
            }
            DispatchQueue.main.async {
                guard let self, self.quickDone(tk, pre, showNow: stale), !stale, let pre else { return }
                DispatchQueue.main.asyncAfter(deadline: .now() + 0.2) { [weak self] in
                    guard let self, self.isCurrent(tk), self.isRendering, self.planeMapVersion != ver else { return }
                    self.image = pre
                }
            }
            // まず 1 画素 1 点で全体を表示し、そのあと細かく計算してなめらかに仕上げる（途中経過が見える）
            guard let first = FormulaEngine.compute(f, settings: s, region: r, baseScale: base, width: w, height: h, token: tk, colors: c),
                  let img1 = FormulaEngine.colorize(first, colors: c, lut: lut, token: tk) else { return }
            let it = s.effectiveIter(scale: r.scale, baseScale: base)
            let want = max(1, min(4, s.supersample))
            let el1 = Date().timeIntervalSince(start)
            DispatchQueue.main.async {
                guard let self, self.isCurrent(tk) else { return }
                self.planeMap = first
                self.planeMapVersion = ver
                self.planeMapDone = want == 1
                self.image = img1
                self.methodText = T(PrecisionMode.methodName(first.method)) + String(format: T("（有効桁 約%d桁）・反復 %d 回"), first.digits, it) + (first.gpu ? T("・GPU") : "")
                if want > 1 {
                    self.statusText = String(format: T("%d×%d  %.2f秒（なめらかに仕上げ中…）"), w, h, el1)
                } else {
                    self.isRendering = false
                    self.statusText = String(format: T("%d×%d  %.2f秒"), w, h, el1)
                    self.remember(inputs)
                }
            }
            guard want > 1, !tk.isCancelled else { return }
            guard let full = FormulaEngine.computeAA(f, settings: s, region: r, baseScale: base, width: w, height: h, token: tk, colors: c,
                                                     maxSamples: RenderBudget.aaSamples),
                  let img = FormulaEngine.colorize(full, colors: c, lut: lut, token: tk) else { return }
            let el = Date().timeIntervalSince(start)
            DispatchQueue.main.async {
                guard let self, self.isCurrent(tk) else { return }
                self.planeMap = full
                self.planeMapDone = true
                self.image = img
                self.isRendering = false
                self.statusText = String(format: T("%d×%d  %d×%d点/画素  %.2f秒"), w, h, full.ss, full.ss, el)
                self.remember(inputs)
            }
        }
    }

    private func renderRelief(_ tk: CancelToken, _ w: Int, _ h: Int, _ start: Date) {
        var err = ""
        guard let f = FormulaEngine.compiled(settings2D, error: &err) else {
            quickBusy = false
            isRendering = false
            formulaError = err
            return
        }
        let s = settings2D, r = region, lut = gradient.lut(1024), base = baseRegion.scale, tr = tintRange
        // 高低差では実際の光で陰影が付くので、色の陰影起伏は重ねない
        var c = colors
        c.hillshade = 0
        let rs = relief, cam = reliefCamera
        let (gw, gh) = Self.gridSize(w, h, detail: rs.detail, maxCells: Double(RenderBudget.reliefCells))
        let ver = mapVersion, tver = terrainVersion, inputs = currentInputs
        // 使い回せるもの：地形そのもの／反復計算の結果（平面表示で計算したものでもよい）
        let current = reliefData?.version == tver ? reliefData : nil
        let map = reliefMapVersion == ver ? reliefMap : nil
        let near = map ?? (planeMapVersion == ver ? planeMap : nil)
        let dragging = interacting
        let oldWindow = reliefWindow
        let oldOuter = reliefOuterMaps?.version == ver ? reliefOuterMaps?.maps ?? [] : []
        let (qw, qh) = RenderBudget.fit(w, h, limit: RenderBudget.quickPixels)
        renderQueue.async { [weak self] in
            // ---- 下絵：地形がまだ無ければ粗い地形を作って、小さく描いてすぐに出す
            var data = current
            if data == nil {
                let (cw, ch) = RenderBudget.fit(gw, gh, limit: RenderBudget.quickPixels / 2)
                let m = near?.thinned(to: RenderBudget.quickPixels / 2)
                    ?? FormulaEngine.compute(f, settings: s, region: r, baseScale: base, width: cw, height: ch, token: tk, colors: c, quick: true)
                if let m, let d = Self.buildRelief(map: m, colors: c, lut: lut, settings: rs, region: r,
                                                   tintRange: tr, grid: m.width, outWidth: w, token: tk),
                   Self.addOuter(to: d, formula: f, settings2D: s, baseScale: base, colors: c, lut: lut, settings: rs, tintRange: tr,
                                 outWidth: w, token: tk, quick: true) != nil {
                    d.version = tver
                    d.coarse = true
                    data = d
                }
            }
            if let d = data {
                let near = oldWindow?.base === d ? oldWindow?.data : nil
                let pre = ReliefRenderer.render(d, settings: rs, camera: cam, width: qw, height: qh, token: tk, draft: true, window: near)
                DispatchQueue.main.async {
                    guard let self, self.isCurrent(tk) else { return }
                    self.reliefData = d
                    guard self.quickDone(tk, pre, showNow: true), dragging else { return }
                    self.isRendering = false        // 動かしている間は下絵だけ。止まったら仕上げる
                }
            }
            if dragging || tk.isCancelled { return }

            // ---- 仕上げ：細かい地形を作って、画面の大きさで描く
            if data == nil || data!.coarse || data!.gw != gw || data!.gh != gh {
                var full = map
                if full == nil || full!.width != gw || full!.height != gh {
                    full = FormulaEngine.compute(f, settings: s, region: r, baseScale: base, width: gw, height: gh, token: tk, colors: c)
                }
                guard let m = full,
                      let built = Self.buildRelief(map: m, colors: c, lut: lut, settings: rs, region: r,
                                                   tintRange: tr, grid: gw, outWidth: w, token: tk),
                      let around = Self.addOuter(to: built, formula: f, settings2D: s, baseScale: base, colors: c, lut: lut, settings: rs, tintRange: tr,
                                                 outWidth: w, token: tk, maps: oldOuter) else { return }
                built.version = tver
                data = built
                let mid = ReliefRenderer.render(built, settings: rs, camera: cam, width: max(16, w / 2), height: max(16, h / 2), token: tk, draft: true)
                DispatchQueue.main.async {
                    guard let self, self.isCurrent(tk) else { return }
                    self.reliefMap = m
                    self.reliefMapVersion = ver
                    if !around.isEmpty { self.reliefOuterMaps = (ver, around) }
                    self.reliefData = built
                    if let mid { self.image = mid }
                }
            }
            guard let d = data else { return }
            // カメラが近いときは、見えている所だけをさらに細かく計算する。その間は、いまの地形で描いた絵を見せておく
            var window: ReliefData?
            let plan = ReliefRenderer.planWindows(d, settings: rs, camera: cam, width: w, height: h, maxCells: Double(RenderBudget.reliefCells))
            if !plan.isEmpty {
                if let o = oldWindow, o.base === d, ReliefRenderer.fits(o.data, plan) {
                    window = o.data
                } else {
                    guard let mid = ReliefRenderer.render(d, settings: rs, camera: cam, width: w, height: h, token: tk, draft: true) else { return }
                    DispatchQueue.main.async {
                        guard let self, self.isCurrent(tk) else { return }
                        self.image = mid
                    }
                    window = Self.buildWindows(plan, base: d, formula: f, settings2D: s, baseScale: base, colors: c, lut: lut,
                                              settings: rs, camera: cam, tintRange: tr, outWidth: w, token: tk)
                    if tk.isCancelled { return }
                }
            }
            let fine = window
            guard let img = ReliefRenderer.render(d, settings: rs, camera: cam, width: w, height: h, token: tk, window: fine) else { return }
            let el = Date().timeIntervalSince(start)
            DispatchQueue.main.async {
                guard let self, self.isCurrent(tk) else { return }
                self.reliefWindow = fine.map { (base: d, data: $0) }
                self.image = img
                self.isRendering = false
                if let m = self.reliefMap { self.methodText = T(PrecisionMode.methodName(m.method)) + String(format: T("・地形 %d×%d"), gw, gh) }
                self.statusText = String(format: T("%d×%d  %.2f秒"), w, h, el)
                self.remember(inputs)
            }
        }
    }

    private func render3D(_ tk: CancelToken, _ w: Int, _ h: Int, _ start: Date) {
        guard metalAvailable else {
            quickBusy = false
            isRendering = false
            statusText = T("Metal が利用できません")
            return
        }
        let s = settings3D, cam = camera
        let grad = Renderer3D.gradientData(gradient)
        let inputs = currentInputs, dragging = interacting
        let (pw, ph) = RenderBudget.fit(max(8, w / 3), max(8, h / 3), limit: RenderBudget.quickPixels)
        renderQueue.async { [weak self] in
            guard Renderer3D.shared.isAvailable else {
                DispatchQueue.main.async {
                    guard let self, self.isCurrent(tk) else { return }
                    self.quickBusy = false
                    self.isRendering = false
                    self.statusText = T("Metal が利用できません")
                }
                return
            }
            let pp = Renderer3D.makeParams(camera: cam, settings: s, width: pw, height: ph, aa: 1)
            let pre = Renderer3D.shared.render(params: pp, gradient: grad, width: pw, height: ph, token: tk)
            DispatchQueue.main.async {
                guard let self else { return }
                if let pre, self.isCurrent(tk) { self.lastDepth = (pre.depth, pre.width, pre.height, cam) }
                guard self.quickDone(tk, pre?.image, showNow: true), dragging else { return }
                self.isRendering = false            // 動かしている間は下絵だけ。止まったら仕上げる
            }
            if dragging || tk.isCancelled { return }
            let fp = Renderer3D.makeParams(camera: cam, settings: s, width: w, height: h, aa: s.antialias)
            guard let out = Renderer3D.shared.render(params: fp, gradient: grad, width: w, height: h, token: tk) else { return }
            let el = Date().timeIntervalSince(start)
            DispatchQueue.main.async {
                guard let self, self.isCurrent(tk) else { return }
                self.image = out.image
                self.lastDepth = (out.depth, out.width, out.height, cam)
                self.isRendering = false
                self.methodText = T("GPU レイマーチング")
                self.statusText = String(format: T("%d×%d  %.2f秒"), w, h, el)
                self.remember(inputs)
            }
        }
    }

    var coordinateText: String {
        switch mode {
        case .plane, .relief, .buddha:
            let mag = baseRegion.scale / region.scale
            let shown = 20
            let cx = String(region.cx.prefix(shown + 3)), cy = String(region.cy.prefix(shown + 3))
            return String(format: T("中心 %@, %@\n"), cx, cy) + String(format: T("幅 %.4g   倍率 ×%.4g"), region.scale, mag)
        case .space:
            return String(format: T("注視点 %.5g, %.5g, %.5g\n距離 %.4g  方位 %.1f°  仰角 %.1f°"),
                          camera.tx, camera.ty, camera.tz, camera.distance, camera.yaw * 180 / .pi, camera.pitch * 180 / .pi)
        }
    }

    // MARK: - キーフレーム

    func addKeyframe() {
        switch mode {
        case .plane, .relief, .buddha: keyframes2D.append(region)
        case .space: keyframes3D.append(camera)
        }
    }

    func clearKeyframes() {
        switch mode {
        case .plane, .relief, .buddha: keyframes2D.removeAll()
        case .space: keyframes3D.removeAll()
        }
    }

    /// いま画面に出ている場所で終わる経路にする（全体表示 → 今の表示）
    func makePathToCurrent() {
        switch mode {
        case .plane, .relief, .buddha:
            var wide = region
            wide.scale = max(region.scale, baseRegion.scale)
            keyframes2D = [wide, region]
            statusText = String(format: T("今の表示で終わる経路にしました（×1 → ×%.4g）"),
                                baseRegion.scale / region.scale)
        case .space:
            var wide = camera
            wide.distance = camera.distance * 20
            keyframes3D = [wide, camera]
            statusText = T("今の視点で終わる経路にしました")
        }
    }

    func makeQuickZoom() {
        let f = pow(10, anim.quickZoomExponent)
        switch mode {
        case .plane, .relief, .buddha:
            var deep = region
            deep.scale = region.scale / f
            var wide = region
            wide.scale = baseRegion.scale
            keyframes2D = [wide, deep]
        case .space:
            var deep = camera
            deep.distance = camera.distance / f
            keyframes3D = [camera, deep]
        }
    }

    /// 2D キーフレーム間の補間（画面上で止まって見える不動点を中心に指数ズーム）
    static func interpolate(_ a: Region2D, _ b: Region2D, _ u: Double) -> Region2D {
        let la = log(a.scale), lb = log(b.scale)
        let s = exp(la + (lb - la) * u)
        var w = u
        if abs(lb - la) > 1e-9 {
            let k = b.scale / a.scale
            w = (1 - s / a.scale) / (1 - k)
        }
        var r = Region2D(cx: a.cx, cy: a.cy, scale: s)
        let dg = max(a.digits, b.digits)
        r.cx = BigNum.lerp(a.cx, b.cx, w, digits: dg)
        r.cy = BigNum.lerp(a.cy, b.cy, w, digits: dg)
        return r
    }

    static func interpolate(_ a: Camera3D, _ b: Camera3D, _ u: Double) -> Camera3D {
        let la = log(a.distance), lb = log(b.distance)
        let d = exp(la + (lb - la) * u)
        var w = u
        if abs(b.distance - a.distance) > 1e-12 * max(a.distance, b.distance) { w = (d - a.distance) / (b.distance - a.distance) }
        var dyaw = b.yaw - a.yaw
        while dyaw > .pi { dyaw -= 2 * .pi }
        while dyaw < -.pi { dyaw += 2 * .pi }
        var c = a
        c.target = a.target + (b.target - a.target) * w
        c.distance = d
        c.yaw = a.yaw + dyaw * u
        c.pitch = a.pitch + (b.pitch - a.pitch) * u
        c.fov = exp(log(a.fov) + (log(b.fov) - log(a.fov)) * u)
        return c
    }

    private static func weights2D(_ k: [Region2D], constant: Bool) -> [Double] {
        (0..<(k.count - 1)).map { i in
            guard constant else { return 1 }
            let z = abs(log(k[i + 1].scale / k[i].scale))
            let pan = hypot(BigNum.diff(k[i + 1].cx, k[i].cx), BigNum.diff(k[i + 1].cy, k[i].cy)) / min(k[i].scale, k[i + 1].scale)
            return max(0.25, z + min(pan, 3) * 0.5)
        }
    }

    private static func weights3D(_ k: [Camera3D], constant: Bool) -> [Double] {
        (0..<(k.count - 1)).map { i in
            guard constant else { return 1 }
            return max(0.25, abs(log(k[i + 1].distance / k[i].distance)) + abs(k[i + 1].yaw - k[i].yaw) + abs(k[i + 1].pitch - k[i].pitch))
        }
    }

    private static func locate(_ t: Double, _ weights: [Double]) -> (Int, Double) {
        let total = weights.reduce(0, +)
        var acc = 0.0
        for (i, w) in weights.enumerated() {
            let n = w / total
            if t <= acc + n || i == weights.count - 1 { return (i, min(1, max(0, n > 0 ? (t - acc) / n : 0))) }
            acc += n
        }
        return (max(0, weights.count - 1), 1)
    }

    // MARK: - 書き出し

    func saveStillImage() {
        guard let url = ImageSaver.chooseURL(defaultName: "fractal.png", type: .png) else { return }
        let (w, h) = stillSize.size(view: viewPixelSize)
        let m = mode
        var err = ""
        let f = FormulaEngine.compiled(settings2D, error: &err)
        let s2 = settings2D, r = region, c = colors, lut = gradient.lut(1024), base = baseRegion.scale, tr = tintRange
        let s3 = settings3D, cam = camera, grad = Renderer3D.gradientData(gradient)
        let rs = relief, rcam = reliefCamera
        let (gw, gh) = Self.gridSize(w, h, detail: relief.detail, maxCells: Double(RenderBudget.exportCells))
        let bs = buddha, palette = gradient
        // 画素数に応じて標本を増やす（画面での目標を基準に）
        let bSamples = Int64(bs.targetMillions * 1_000_000 * max(1, Double(w * h) / max(1, Double(viewPixelSize.width * viewPixelSize.height))))
        statusText = T("画像を書き出し中…")
        // 画面側の計算が途中なら止めて、書き出しに全部の力を回す
        let resume = isRendering && m != .buddha
        if resume { stopRendering() }
        let tk = CancelToken()
        SaveCenter.shared.begin(T("画像を書き出し中…"), token: tk)
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            var img: CGImage?
            switch m {
            case .plane:
                if let f, let map = FormulaEngine.computeAA(f, settings: s2, region: r, baseScale: base, width: w, height: h, token: tk, colors: c,
                                                            maxSamples: RenderBudget.exportSamples) {
                    img = FormulaEngine.colorize(map, colors: c, lut: lut, token: tk)
                }
            case .relief:
                tk.stage(0, 0.3)
                if let f, let map = FormulaEngine.compute(f, settings: s2, region: r, baseScale: base, width: gw, height: gh, token: tk, colors: c),
                   let d = Self.buildRelief(map: map, colors: c, lut: lut, settings: rs, region: r,
                                            tintRange: tr, grid: gw, outWidth: w, token: tk),
                   Self.addOuter(to: d, formula: f, settings2D: s2, baseScale: base, colors: c, lut: lut, settings: rs, tintRange: tr,
                                 outWidth: w, token: tk) != nil {
                    tk.stage(0.35, 0.5)
                    var rs2 = rs
                    rs2.supersample = true
                    let win = Self.window(for: d, formula: f, settings2D: s2, baseScale: base, colors: c, lut: lut,
                                          settings: rs2, camera: rcam, tintRange: tr, width: w, height: h, token: tk, maxCells: RenderBudget.exportCells)
                    tk.stage(0.55, 0.98)
                    // 大きい絵は 1 画素が細かいので、2×2 点で足りる
                    img = ReliefRenderer.render(d, settings: rs2, camera: rcam, width: w, height: h, token: tk, window: win, samples: w * h > 4_500_000 ? 2 : 3)
                }
            case .space:
                let p = Renderer3D.makeParams(camera: cam, settings: s3, width: w, height: h, aa: max(2, s3.antialias))
                img = Renderer3D.shared.render(params: p, gradient: grad, width: w, height: h, token: tk)?.image
            case .buddha:
                if let f {
                    img = BuddhaSession.renderBlocking(formula: f, settings: bs, settings2D: s2, region: r, width: w, height: h,
                                                       samples: bSamples, gradient: palette, token: tk)
                }
            }
            let ok = tk.isCancelled ? false : img.map { ImageSaver.savePNG($0, to: url) } ?? false
            DispatchQueue.main.async {
                if resume { self?.scheduleRender() }
                self?.statusText = tk.isCancelled ? T("書き出しを中断しました") : ok ? String(format: T("保存しました: %@ (%d×%d)"), url.lastPathComponent, w, h) : T("保存に失敗しました")
                SaveCenter.shared.finish(ok ? [url] : [], failure: T("保存に失敗しました"))
            }
        }
    }

    func cancelExport() { exportToken?.cancel() }

    // MARK: - ライブラリ（お気に入り）

    /// いまの状態をまるごと取り出す
    func snapshot() -> FractalSnapshot {
        var s = FractalSnapshot()
        s.mode = mode
        s.region = region
        s.baseRegion = baseRegion
        s.settings2D = settings2D
        s.colors = colors
        s.gradient = gradient
        s.relief = relief
        s.relief.previous = nil      // 見比べるためのものなので残さない
        s.reliefCamera = reliefCamera
        s.settings3D = settings3D
        s.camera = camera
        s.buddha = buddha
        s.anim = anim
        s.keyframes2D = keyframes2D
        return s
    }

    /// 保存しておいた状態を呼び戻す
    func apply(_ s: FractalSnapshot) {
        mode = s.mode
        settings2D = s.settings2D
        colors = s.colors
        gradient = s.gradient
        relief = s.relief
        reliefCamera = s.reliefCamera
        settings3D = s.settings3D
        camera = s.camera
        buddha = s.buddha
        if let a = s.anim { anim = a }
        keyframes2D = s.keyframes2D
        baseRegion = s.baseRegion
        history2D.removeAll()
        history3D.removeAll()
        region = s.region
        statusText = T("ライブラリから読み込みました")
        scheduleRender()
    }

    /// 書き出す経路の要約。いま画面に出ているものと違うときは、そのことも返す
    var exportPathNote: (text: String, differs: Bool) {
        guard mode != .space else {
            return (String(format: T("キーフレーム %d 個（3D）"), keyframes3D.count), false)
        }
        guard let first = keyframes2D.first, let last = keyframes2D.last, keyframes2D.count >= 2 else {
            return (T("キーフレームがありません"), false)
        }
        let base = baseRegion.scale
        let text = String(format: T("書き出す経路：×%.3g → ×%.3g（キーフレーム %d 個）"),
                          base / first.scale, base / last.scale, keyframes2D.count)
        // いまの表示が経路の出発点と離れていないか
        let dx = BigNum.diff(region.cx, first.cx), dy = BigNum.diff(region.cy, first.cy)
        let far = (dx * dx + dy * dy).squareRoot() > first.scale * 0.25
        let zoomed = abs(log10(max(1e-300, region.scale) / max(1e-300, first.scale))) > 0.2
        return (text, far || zoomed)
    }

    /// いまの設定で何コマか描いて、書き出し全体の所要時間を見積もる。
    /// 1コマの重さは深さで大きく変わるので、浅い所・中ほど・最深部の3か所を測って平均する
    func estimateExportTime() {
        let use2D = mode != .space
        let count = use2D ? keyframes2D.count : keyframes3D.count
        guard count >= 2 else {
            statusText = T("キーフレームを2つ以上追加してください")
            return
        }
        var a = anim
        if a.draft { a.width = max(160, a.width / 2); a.height = max(90, a.height / 2) }
        let w = max(16, a.width) & ~1, h = max(16, a.height) & ~1
        let total = max(2, Int(a.duration * Double(a.fps)))
        let sub = a.draft ? 1 : max(1, min(8, a.motionBlur))
        let passes = a.direction.isPair ? 2 : 1
        var err = ""
        let f = FormulaEngine.compiled(settings2D, error: &err)
        var s2 = settings2D
        if a.draft { s2.supersample = 1 }
        let c = colors, lut = gradient.lut(1024), base = baseRegion.scale, tr = tintRange
        let kf2 = keyframes2D, kf3 = keyframes3D, m = mode, bs = buddha, palette = gradient
        let rs = relief, s3 = settings3D, grad = Renderer3D.gradientData(gradient)
        let rcam = reliefCamera
        let gw = Int(Double(w) * relief.detail), gh = Int(Double(h) * relief.detail)
        let weights = use2D ? Self.weights2D(kf2, constant: a.constantSpeed) : Self.weights3D(kf3, constant: a.constantSpeed)
        let tk = CancelToken()
        exportToken = tk
        exportProgress = 0
        statusText = T("所要時間を見積もっています…")
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            var times: [Double] = []
            for (i, t) in [0.2, 0.6, 1.0].enumerated() {
                if tk.isCancelled { break }
                let start = Date()
                var (seg, u) = Self.locate(t, weights)
                if a.easing { u = u * u * (3 - 2 * u) }
                switch m {
                case .plane:
                    let r = Self.interpolate(kf2[seg], kf2[seg + 1], u)
                    if let f, let map = FormulaEngine.computeAA(f, settings: s2, region: r, baseScale: base,
                                                                width: w, height: h, token: tk, colors: c) {
                        _ = FormulaEngine.colorize(map, colors: c, lut: lut)
                    }
                case .relief:
                    let r = Self.interpolate(kf2[seg], kf2[seg + 1], u)
                    if let f, let map = FormulaEngine.compute(f, settings: s2, region: r, baseScale: base,
                                                              width: gw, height: gh, token: tk, colors: c),
                       let d = Self.buildRelief(map: map, colors: c, lut: lut, settings: rs, region: r,
                                                tintRange: tr, grid: gw, outWidth: w),
                       Self.addOuter(to: d, formula: f, settings2D: s2, baseScale: base, colors: c, lut: lut, settings: rs, tintRange: tr,
                                     outWidth: w, token: tk) != nil {
                        let win = Self.window(for: d, formula: f, settings2D: s2, baseScale: base, colors: c, lut: lut,
                                              settings: rs, camera: rcam, tintRange: tr, width: w, height: h, token: tk)
                        _ = ReliefRenderer.render(d, settings: rs, camera: rcam, width: w, height: h, token: tk, window: win)
                    }
                case .space:
                    let cam = Self.interpolate(kf3[seg], kf3[seg + 1], u)
                    let pp = Renderer3D.makeParams(camera: cam, settings: s3, width: w, height: h, aa: a.antialias3D)
                    _ = Renderer3D.shared.render(params: pp, gradient: grad, width: w, height: h, token: tk)
                case .buddha:
                    let r = Self.interpolate(kf2[seg], kf2[seg + 1], u)
                    if let f {
                        _ = BuddhaSession.renderBlocking(formula: f, settings: bs, settings2D: s2, region: r,
                                                         width: w, height: h,
                                                         samples: Int64(bs.animMillions * 1_000_000), gradient: palette, token: tk)
                    }
                }
                times.append(Date().timeIntervalSince(start))
                DispatchQueue.main.async { self?.exportProgress = Double(i + 1) / 3 }
            }
            let per = times.isEmpty ? 0 : times.reduce(0, +) / Double(times.count)
            let all = per * Double(total * passes * sub)
            DispatchQueue.main.async {
                guard let self else { return }
                self.exportProgress = nil
                if tk.isCancelled { self.statusText = T("見積もりを中断しました"); return }
                self.statusText = String(format: T("見積もり：全体で約 %@（%d コマ × %d 枚合成%@、1コマあたり平均 %.1f 秒）"),
                                         Self.timeText(all), total, sub,
                                         passes > 1 ? T(" × 2本") : "", per * Double(sub))
            }
        }
    }

    /// 複数のコマを平均して1枚にする（モーションブラー）
    static func blend(_ images: [CGImage]) -> CGImage? {
        guard let first = images.first, images.count > 1 else { return images.first }
        let w = first.width, h = first.height, n = w * h * 4
        var acc = [Float](repeating: 0, count: n)
        var buf = [UInt8](repeating: 0, count: n)
        let info = CGImageAlphaInfo.noneSkipLast.rawValue
        for img in images {
            guard img.width == w, img.height == h else { continue }
            buf.withUnsafeMutableBytes { raw in
                if let ctx = CGContext(data: raw.baseAddress, width: w, height: h, bitsPerComponent: 8,
                                       bytesPerRow: w * 4, space: sRGBSpace, bitmapInfo: info) {
                    ctx.draw(img, in: CGRect(x: 0, y: 0, width: w, height: h))
                }
            }
            for i in 0..<n { acc[i] += Float(buf[i]) }
        }
        let inv = 1 / Float(images.count)
        for i in 0..<n { buf[i] = UInt8(min(255, acc[i] * inv + 0.5)) }
        return buf.withUnsafeMutableBytes { raw -> CGImage? in
            guard let ctx = CGContext(data: raw.baseAddress, width: w, height: h, bitsPerComponent: 8,
                                      bytesPerRow: w * 4, space: sRGBSpace, bitmapInfo: info) else { return nil }
            return ctx.makeImage()
        }
    }

    /// 高精細モード：解像度・1画素あたりの標本数・フレームレート・画質をまとめて設定する
    func applyHighQuality(width: Int, height: Int, supersample: Int, fps: Int, blur: Int, quality: Double,
                          still: ExportSize) {
        anim.width = width
        anim.height = height
        anim.fps = fps
        anim.motionBlur = blur
        anim.quality = quality
        anim.draft = false
        settings2D.supersample = supersample
        stillSize = still
        statusText = String(format: T("高精細モード：%d×%d ／ %dfps ／ %d×%d 標本 ／ ブラー %d ／ 画質 ×%.1f"),
                            width, height, fps, supersample, supersample, blur, quality)
    }

    /// プレビュー用に小さくする（主スレッドの負担を減らす）
    static func downscale(_ img: CGImage, maxWidth: Int) -> CGImage? {
        let w = img.width, h = img.height
        guard w > maxWidth else { return img }
        let nw = maxWidth, nh = max(1, h * maxWidth / w)
        guard let ctx = CGContext(data: nil, width: nw, height: nh, bitsPerComponent: 8, bytesPerRow: 0,
                                  space: sRGBSpace,
                                  bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue) else { return img }
        ctx.interpolationQuality = .medium
        ctx.draw(img, in: CGRect(x: 0, y: 0, width: nw, height: nh))
        return ctx.makeImage() ?? img
    }

    /// 秒数を「1分20秒」のような文字にする
    static func timeText(_ sec: Double) -> String {
        let s = Int(sec.rounded())
        if s < 60 { return String(format: T("%d秒"), s) }
        if s < 3600 { return String(format: T("%d分%d秒"), s / 60, s % 60) }
        return String(format: T("%d時間%d分"), s / 3600, s % 3600 / 60)
    }

    /// ファイル名の拡張子の前に文字を足す（fractal.mp4 → fractal-in.mp4）
    static func suffixed(_ url: URL, _ suffix: String) -> URL {
        let ext = url.pathExtension
        let stem = url.deletingPathExtension().lastPathComponent + suffix
        return url.deletingLastPathComponent().appendingPathComponent(stem).appendingPathExtension(ext)
    }

    // MARK: - 自動生成

    /// 計算式・配色をランダムに選び、集合の内部に落ちない拡大先を自動で探して連続ズームを作る
    func autoGenerate(thenExport: Bool) {
        guard mode != .space else {
            statusText = T("自動生成は平面・高低差・ブッダブロで使えます")
            return
        }
        var chosen: URL?
        if thenExport {
            guard let u = ImageSaver.chooseURL(defaultName: "fractal_auto.mp4", type: .mpeg4Movie) else { return }
            chosen = u
        }
        let outURL = chosen
        let o = autoZoom
        let vw = max(16, anim.width)
        let aspect = Double(vw) / Double(max(16, anim.height))
        let cur = settings2D, c0 = colors, g0 = gradient, r0 = baseRegion
        let tk = CancelToken()
        exportToken = tk
        searchProgress = 0
        statusText = T("拡大先を探しています…")
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            var rng = AutoZoom.makeRNG(seed: o.seed)
            var choice = AutoZoom.randomize(current: cur, colors: c0, gradient: g0, region: r0,
                                            options: o, rng: &rng)
            var err = ""
            guard let f = CompiledFormula(formula: choice.settings.formula, z0: choice.settings.z0, error: &err) else {
                DispatchQueue.main.async {
                    self?.searchProgress = nil
                    self?.statusText = String(format: T("式のエラー: %@"), err)
                }
                return
            }
            if o.randomFormula, choice.settings.julia,
               let jc = AutoZoom.juliaConstant(formula: f, settings: choice.settings, rng: &rng, token: tk) {
                choice.settings.cRe = jc.0
                choice.settings.cIm = jc.1
            }
            // 摂動法が使えない式は4倍精度の限界まで
            var opts = o
            if !f.perturbable { opts.depthExponent = min(o.depthExponent, 26) }

            // --- ニュートン法で核を探し、そこへまっすぐ寄る（参考動画と同じ見え方） ---
            var path: [Region2D] = []
            var note = ""
            if o.useNucleus, let power = NucleusSearch.power(of: choice.settings) {
                DispatchQueue.main.async { self?.statusText = T("核（ミニマンデルブロの中心）を探しています…") }
                // まず境界ぞいを少し降りて、核がありそうな場所まで行く
                var seedOpts = opts
                seedOpts.depthExponent = 3.0
                seedOpts.minibrotLanding = false
                seedOpts.centered = false
                let seed = AutoZoom.findPath(formula: f, settings: choice.settings, start: choice.start,
                                             baseScale: choice.start.scale, aspect: aspect, videoWidth: vw,
                                             options: seedOpts, rng: &rng, token: tk)
                let seedRegion = seed.last ?? choice.start
                let chain = NucleusSearch.chain(power: power, start: choice.start, seed: seedRegion,
                                                depth: opts.depthExponent, maxPeriod: max(100, o.maxPeriod),
                                                rng: &rng, token: tk) { p, text in
                    DispatchQueue.main.async {
                        self?.searchProgress = p
                        self?.statusText = T("核を探しています… ") + text
                    }
                }
                if let last = NucleusSearch.pick(chain, baseScale: choice.start.scale,
                                                 depth: opts.depthExponent, K: max(2, o.landingFill)) {
                    let endScale = max(1e-290, last.scale(K: max(2, o.landingFill)))
                    path = [Region2D(cx: last.cx, cy: last.cy, scale: choice.start.scale),
                            Region2D(cx: last.cx, cy: last.cy, scale: endScale)]
                    // 反復回数は周期で決める（最深部でおよそ 20 周期ぶん。
                    //  少ないと、まだ発散していない点が黒い斑点として残る）
                    let depth = log10(choice.start.scale / endScale)
                    let want = Double(last.period) * max(4, o.iterPerPeriod)
                    choice.settings.autoIter = true
                    choice.settings.maxIter = max(300, min(4_000_000, Int(want / (1 + 0.45 * depth))))
                    note = String(format: T("核：周期 %d ／ 反復 %d（%d 段）"), last.period, Int(want), chain.count)
                }
            }
            if path.isEmpty {
                if o.useNucleus { note = T("核が見つからず境界ぞいの探索に切り替えました") }
                path = AutoZoom.findPath(formula: f, settings: choice.settings, start: choice.start,
                                         baseScale: choice.start.scale, aspect: aspect, videoWidth: vw,
                                         options: opts, rng: &rng, token: tk) { p in
                    DispatchQueue.main.async { self?.searchProgress = p }
                }
            }
            DispatchQueue.main.async {
                guard let self else { return }
                self.searchProgress = nil
                if tk.isCancelled {
                    self.statusText = T("自動生成を中断しました")
                    return
                }
                guard path.count >= 2 else {
                    self.statusText = T("拡大先が見つかりませんでした。もう一度試してください")
                    return
                }
                self.settings2D = choice.settings
                self.colors = choice.colors
                self.gradient = choice.gradient
                self.baseRegion = choice.start
                self.region = path[0]
                self.keyframes2D = path
                self.anim.colorCycle = choice.colorCycle
                if o.fitDuration {
                    // 1秒あたりの拡大率が参考動画くらいになる長さにそろえる
                    let dec = log10(choice.start.scale / (path.last?.scale ?? choice.start.scale))
                    let sec = dec / max(0.05, o.decadesPerSecond)
                    self.anim.duration = min(300, max(6, (sec * 2).rounded() / 2))
                }
                let mag = choice.start.scale / path[path.count - 1].scale
                self.statusText = String(format: T("自動生成：%@ ／ %@ ／ ×%.3g%@"),
                                         choice.formulaName, choice.colorName, mag,
                                         note.isEmpty ? String(format: T("（キーフレーム %d）"), path.count) : " ／ " + note)
                if let outURL { self.exportAnimation(url: outURL) }
            }
        }
    }

    func exportAnimation() { exportAnimation(url: nil) }

    /// 下書き画質で1本書き出して、動きと配色をすぐ確かめる
    func exportDraft() {
        let keep = anim.draft
        anim.draft = true
        exportAnimation(url: nil)
        anim.draft = keep
    }

    func exportAnimation(url given: URL?) {
        let m = mode
        let use2D = m != .space
        let count = use2D ? keyframes2D.count : keyframes3D.count
        guard count >= 2 else {
            statusText = T("キーフレームを2つ以上追加してください")
            return
        }
        var target = given
        if target == nil {
            target = ImageSaver.chooseURL(defaultName: "fractal_zoom.mp4", type: .mpeg4Movie)
        }
        guard let url = target else { return }
        var a = anim
        // 下書き画質：縦横を半分・1画素1点にして、動きだけ先に確かめる
        if a.draft {
            a.width = max(160, a.width / 2)
            a.height = max(90, a.height / 2)
        }
        let w = max(16, a.width) & ~1, h = max(16, a.height) & ~1
        let total = max(2, Int(a.duration * Double(a.fps)))
        let kf2 = keyframes2D, kf3 = keyframes3D
        let weights = use2D ? Self.weights2D(kf2, constant: a.constantSpeed) : Self.weights3D(kf3, constant: a.constantSpeed)
        var err = ""
        let f = FormulaEngine.compiled(settings2D, error: &err)
        var s2 = settings2D
        if a.draft { s2.supersample = 1 }
        let c = colors, lut = gradient.lut(1024), base = baseRegion.scale, tr = tintRange
        let s3 = settings3D, grad = Renderer3D.gradientData(gradient)
        let rs = relief, rcam = reliefCamera
        let (gw, gh) = Self.gridSize(w, h, detail: relief.detail, maxCells: Double(RenderBudget.movieCells))
        let bs = buddha, palette = gradient
        let tk = CancelToken()
        exportToken = tk
        exportProgress = 0
        statusText = T("動画を書き出し中…")
        let started = Date()
        var lastPreview = Date.distantPast
        // 「イン・アウトを2本」のときは -in / -out の2ファイルに書き出す
        let urls: [URL] = a.direction.isPair ? [Self.suffixed(url, "-in"), Self.suffixed(url, "-out")] : [url]
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            do {
                var made: [String] = []
                for (pass, outURL) in urls.enumerated() {
                    if tk.isCancelled { break }
                    let writer = try VideoWriter(url: outURL, width: w, height: h, fps: a.fps,
                                             quality: a.draft ? 0.5 : a.quality, hevc: a.hevc)
                    let backward = a.direction == .outward || (a.direction == .both && pass == 1)
                    let cyc = backward ? -a.colorCycle : a.colorCycle
                    // モーションブラー：1コマを何枚かの時刻で描いて平均する
                    let sub = a.draft ? 1 : max(1, min(8, a.motionBlur))
                    for fr in 0..<total {
                        if tk.isCancelled { break }
                        var layers: [CGImage] = []
                        for k in 0..<sub {
                        if tk.isCancelled { break }
                        let off = sub == 1 ? 0 : (Double(k) + 0.5) / Double(sub) - 0.5
                        let t = AutoZoom.timeline(frameTime: Double(fr) + off, total: total, direction: a.direction,
                                                  pass: pass, dynamics: a.dynamics, pulses: a.pulses)
                        var (seg, u) = Self.locate(t, weights)
                        if a.easing { u = u * u * (3 - 2 * u) }
                        let sec = (Double(fr) + off) / Double(a.fps)
                        var img: CGImage?
                        var cc = c
                        cc.offset += cyc * sec
                        switch m {
                        case .plane:
                            let r = Self.interpolate(kf2[seg], kf2[seg + 1], u)
                            if let f, let map = FormulaEngine.computeAA(f, settings: s2, region: r, baseScale: base, width: w, height: h, token: tk, colors: cc) {
                                img = FormulaEngine.colorize(map, colors: cc, lut: lut)
                            }
                        case .relief:
                            let r = Self.interpolate(kf2[seg], kf2[seg + 1], u)
                            if let f, let map = FormulaEngine.compute(f, settings: s2, region: r, baseScale: base, width: gw, height: gh, token: tk, colors: cc),
                               let d = Self.buildRelief(map: map, colors: cc, lut: lut, settings: rs, region: r,
                                                        tintRange: tr, grid: gw, outWidth: w),
                               Self.addOuter(to: d, formula: f, settings2D: s2, baseScale: base, colors: cc, lut: lut, settings: rs, tintRange: tr,
                                             outWidth: w, token: tk) != nil {
                                let win = a.draft ? nil
                                    : Self.window(for: d, formula: f, settings2D: s2, baseScale: base, colors: cc, lut: lut,
                                                  settings: rs, camera: rcam, tintRange: tr, width: w, height: h, token: tk)
                                img = ReliefRenderer.render(d, settings: rs, camera: rcam, width: w, height: h, token: tk, window: win)
                            }
                        case .space:
                            let cam = Self.interpolate(kf3[seg], kf3[seg + 1], u)
                            var s = s3
                            s.colorOffset += cyc * sec
                            let p = Renderer3D.makeParams(camera: cam, settings: s, width: w, height: h, aa: a.antialias3D)
                            img = Renderer3D.shared.render(params: p, gradient: grad, width: w, height: h, token: tk)?.image
                        case .buddha:
                            let r = Self.interpolate(kf2[seg], kf2[seg + 1], u)
                            if let f {
                                img = BuddhaSession.renderBlocking(formula: f, settings: bs, settings2D: s2, region: r, width: w, height: h,
                                                                   samples: Int64(bs.animMillions * 1_000_000), gradient: palette, token: tk)
                            }
                        }
                        if let img { layers.append(img) }
                        }
                        let img = layers.count > 1 ? Self.blend(layers) : layers.first
                        if let img { writer.append(img, frame: fr) }
                        // プレビューは小さくして 0.25 秒に1回だけ送る
                        var preview: CGImage?
                        let now = Date()
                        if a.showPreview, let img, now.timeIntervalSince(lastPreview) > 0.25 || fr == 0 {
                            lastPreview = now
                            preview = Self.downscale(img, maxWidth: 640)
                        }
                        let doneN = Double(pass * total + fr + 1)
                        let allN = Double(total * urls.count)
                        let prog = doneN / allN
                        let name = urls.count > 1 ? String(format: T("動画 %d/%d を"), pass + 1, urls.count) : T("動画を")
                        let elapsed = Date().timeIntervalSince(started)
                        let left = doneN > 2 ? elapsed / doneN * (allN - doneN) : -1
                        DispatchQueue.main.async {
                            self?.exportProgress = prog
                            if let preview { self?.exportPreview = preview }
                            self?.statusText = name + String(format: T("書き出し中… %d/%d フレーム"), fr + 1, total)
                                + (left >= 0 ? String(format: T("（残り約 %@）"), Self.timeText(left)) : "")
                        }
                    }
                    let done = DispatchSemaphore(value: 0)
                    writer.finish { done.signal() }
                    done.wait()
                    made.append(outURL.lastPathComponent)
                }
                let names = made.joined(separator: " / ")
                let took = Self.timeText(Date().timeIntervalSince(started))
                DispatchQueue.main.async {
                    self?.exportProgress = nil
                    self?.exportPreview = nil
                    self?.statusText = tk.isCancelled ? T("書き出しを中断しました") : String(format: T("動画を書き出しました（%@）: %@"), took, names)
                    if !tk.isCancelled { SaveCenter.share(urls) }
                }
            } catch {
                DispatchQueue.main.async {
                    self?.exportProgress = nil
                    self?.statusText = String(format: T("書き出しエラー: %@"), error.localizedDescription)
                }
            }
        }
    }

    /// GPU と CPU で同じ範囲を計算し、差と所要時間を測る（GPU カーネルの検証用）
    func compareGPU() {
        gpuCompareNote = T("比較中…")
        var err = ""
        guard let f = FormulaEngine.compiled(settings2D, error: &err) else {
            gpuCompareNote = T("式のエラー: ") + err
            return
        }
        let s = settings2D, r = region, base = baseRegion.scale
        let w = 480, h = 320
        renderQueue.async { [weak self] in
            var g = s; g.useGPU = true
            var c = s; c.useGPU = false
            let before = FractalGPU.shared.successCount
            let t0 = Date()
            let mg = FormulaEngine.compute(f, settings: g, region: r, baseScale: base, width: w, height: h, token: nil)
            let tg = Date().timeIntervalSince(t0)
            let used = FractalGPU.shared.successCount > before
            let t1 = Date()
            let mc = FormulaEngine.compute(f, settings: c, region: r, baseScale: base, width: w, height: h, token: nil)
            let tc = Date().timeIntervalSince(t1)
            var note: String
            if !used {
                note = T("この条件では GPU を使えないため CPU で計算しました（摂動法・z^p + c 形・軌道統計なしのときだけ GPU になります）")
            } else if let a = mg, let b = mc {
                let n = min(a.values.count, b.values.count)
                var bad = 0
                var maxd: Float = 0
                for i in 0..<n {
                    let x = a.values[i], y = b.values[i]
                    if (x < 0) != (y < 0) { bad += 1; continue }
                    if x < 0 { continue }
                    let d = abs(x - y)
                    if d > 0.5 { bad += 1 }
                    if d > maxd { maxd = d }
                }
                note = String(format: T("差>0.5 の画素 %d / %d（%.3f%%）最大差 %.2f ／ GPU %.2f秒 CPU %.2f秒"),
                              bad, n, 100 * Double(bad) / Double(max(n, 1)), maxd, tg, tc)
                if tg > 0 { note += String(format: T("（%.1f倍）"), tc / tg) }
            } else {
                note = T("比較できませんでした")
            }
            DispatchQueue.main.async { self?.gpuCompareNote = note }
        }
    }


    /// 地形データを作る。等高線は地形の高さに沿って（色付けの後に）引くので、
    /// texture 側には焼き込まない。線幅は出力解像度に合わせる
    static func buildRelief(map: IterationMap, colors c: ColorSettings, lut: [RGB], settings rs: ReliefSettings,
                            region r: Region2D, tintRange tr: Float, grid gw: Int, outWidth w: Int,
                            token: CancelToken? = nil, base: ReliefData? = nil) -> ReliefData? {
        var cc = c
        cc.contours = 0
        var norm = ColorNorm()
        guard let packed = FormulaEngine.colorizePacked(map, colors: cc, lut: lut, token: token, norm: base?.stats.color,
                                                        used: { norm = $0 }) else { return nil }
        let line = map.lineScale > 1 ? map.lineScale : Float(gw) / Float(max(1, w)) * 1.5
        return ReliefRenderer.build(map: map, packedColors: packed, settings: rs, region: r, lut: lut, tintRange: tr,
                                    contours: c.contours, contourStrength: c.contourStrength,
                                    lineScale: line, token: token, norm: norm, base: base)
    }

    /// まわりの地形を作って d に付ける。使った反復計算の結果を返す（画面いっぱいに描かない設定なら空、止めたら nil）。
    /// maps に同じ範囲・同じ大きさのものがあれば計算を省く
    static func addOuter(to d: ReliefData, formula f: CompiledFormula, settings2D: Settings2D, baseScale: Double,
                         colors c: ColorSettings, lut: [RGB], settings rs: ReliefSettings, tintRange tr: Float,
                         outWidth w: Int, token: CancelToken?, maps: [IterationMap] = [], quick: Bool = false) -> [IterationMap]? {
        d.outer = []
        guard rs.fillsView else { return [] }
        // 反復の上限は全体と同じ（内側と外側の境目を変えないため）
        var s = settings2D
        s.autoIter = false
        s.maxIter = settings2D.effectiveIter(scale: d.region.scale, baseScale: baseScale)
        let aspect = Double(d.gw) / Double(d.gh), cs = 2 / Float(d.gh)
        var used: [IterationMap] = [], layers: [ReliefLayer] = []
        for k in 0..<3 {
            var l = fc_hf_layer()
            // 見えている所はあとで細かくするので、ふだんは粗くてよい
            fc_hf_outer_layout(Int32(d.gw), Int32(d.gh), Double(RenderBudget.outerCells) * (rs.refines ? 0.4 : 0.8), Int32(k), &l)
            let gw = Int(l.gw), gh = Int(l.gh)
            var r = d.region
            r.scale = d.region.scale * (Double(l.cell) * Double(gw) / 2) / aspect
            let made: IterationMap?
            if k < maps.count, maps[k].width == gw, maps[k].height == gh { made = maps[k] } else {
                made = FormulaEngine.compute(f, settings: s, region: r, baseScale: baseScale, width: gw, height: gh,
                                             token: token, colors: c, quick: quick)
            }
            guard var map = made else { return nil }
            let fine = cs / l.cell          // 全体の地形の 1 マスが、こちらの何マスか
            map.gradK = fine
            map.lineScale = max(1.01, Float(1.5 * max(1, rs.detail)) * fine)
            used.append(map)
            // 柱・ぼかし・格子線は、実際の大きさを全体の地形とそろえる
            var q = rs
            q.columnSize = max(1, Int(Float(rs.columnSize) * fine + 0.5))
            q.smoothing = Int(Float(rs.smoothing) * fine + 0.5)
            if rs.wireframe > 0 {
                let step = Int(Float(max(2, d.gw / rs.wireframe)) * fine + 0.5)
                q.wireframe = step >= 2 ? gw / step : 0
            }
            guard let o = buildRelief(map: map, colors: c, lut: lut, settings: q, region: r, tintRange: tr, grid: gw,
                                      outWidth: w, token: token, base: d) else { return nil }
            layers.append(ReliefLayer(o, layout: l))
        }
        d.outer = layers
        ReliefRenderer.finishOuter(d, settings: rs)
        return token?.isCancelled == true ? nil : used
    }

    /// カメラが近いときに、見えている所だけを細かく計算し直した地形を作る。要らなければ nil
    static func window(for d: ReliefData, formula f: CompiledFormula, settings2D s: Settings2D, baseScale: Double,
                       colors c: ColorSettings, lut: [RGB], settings rs: ReliefSettings, camera: Camera3D, tintRange tr: Float,
                       width w: Int, height h: Int, token: CancelToken?, maxCells: Int = RenderBudget.reliefCells) -> ReliefData? {
        let plan = ReliefRenderer.planWindows(d, settings: rs, camera: camera, width: w, height: h, maxCells: Double(maxCells))
        return buildWindows(plan, base: d, formula: f, settings2D: s, baseScale: baseScale, colors: c, lut: lut,
                            settings: rs, camera: camera, tintRange: tr, outWidth: w, token: token)
    }

    /// 奥から順に作り、手前の 1 枚に残りを付けて返す
    static func buildWindows(_ plan: [fc_hf_window], base d: ReliefData, formula f: CompiledFormula, settings2D: Settings2D,
                             baseScale: Double, colors c: ColorSettings, lut: [RGB], settings rs: ReliefSettings, camera: Camera3D,
                             tintRange tr: Float, outWidth w: Int, token: CancelToken?) -> ReliefData? {
        var behind: [ReliefLayer] = []
        for (i, win) in plan.enumerated().reversed() {
            guard let t = buildWindow(win, base: d, behind: behind, formula: f, settings2D: settings2D, baseScale: baseScale, colors: c,
                                      lut: lut, settings: rs, camera: camera, tintRange: tr, outWidth: w, token: token) else { return nil }
            if i == 0 { return t }
            var l = fc_hf_layer()
            l.gw = win.gw
            l.gh = win.gh
            l.x0 = win.x0
            l.z0 = win.z0
            l.cell = win.cell
            behind.insert(ReliefLayer(t, layout: l), at: 0)
        }
        return nil
    }

    private static func buildWindow(_ plan: fc_hf_window, base d: ReliefData, behind: [ReliefLayer], formula f: CompiledFormula, settings2D: Settings2D,
                            baseScale: Double, colors c: ColorSettings, lut: [RGB], settings rs: ReliefSettings, camera: Camera3D,
                            tintRange tr: Float, outWidth w: Int, token: CancelToken?) -> ReliefData? {
        let gw = Int(plan.gw), gh = Int(plan.gh)
        let x0 = Double(plan.x0), z0 = Double(plan.z0), cell = Double(plan.cell)
        let a = ReliefRenderer.worldToComplexOffset(d, x: x0, z: z0)
        let b = ReliefRenderer.worldToComplexOffset(d, x: x0 + cell * Double(gw), z: z0 + cell * Double(gh))
        var r = d.region
        r.scale = b.dx - a.dx
        let dg = r.digits
        r.cx = BigNum.offset(d.region.cx, (a.dx + b.dx) / 2, digits: dg)
        r.cy = BigNum.offset(d.region.cy, (a.dy + b.dy) / 2, digits: dg)
        // 反復の上限は全体と同じにする（内側と外側の境目を変えないため）
        var s = settings2D
        s.autoIter = false
        s.maxIter = settings2D.effectiveIter(scale: d.region.scale, baseScale: baseScale)
        guard var map = FormulaEngine.compute(f, settings: s, region: r, baseScale: baseScale, width: gw, height: gh,
                                              token: token, colors: c) else { return nil }
        map.gradK = 2 / Float(d.gh) / plan.cell
        map.lineScale = Float(1.5 * max(1, rs.detail))
        guard let t = buildRelief(map: map, colors: c, lut: lut, settings: rs, region: r, tintRange: tr, grid: gw,
                                  outWidth: w, token: token, base: d) else { return nil }
        ReliefRenderer.finishWindow(t, plan, base: d, behind: behind, settings: rs, camera: camera)
        return t
    }

}
