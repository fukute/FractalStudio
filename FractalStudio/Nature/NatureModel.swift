import SwiftUI
import UniformTypeIdentifiers

final class NatureModel: ObservableObject {
    @Published var selectedID: String? = NatureCatalog.all.first?.id {
        didSet { if selectedID != oldValue { loadPreset() } }
    }
    @Published var values: [String: Double] = [:] {
        didSet { if values != oldValue { schedule() } }
    }
    @Published var palette: [RGB] = [] {
        didSet { if palette != oldValue { schedule() } }
    }
    @Published var outputWidth = 1600
    @Published var outputHeight = 1200
    @Published var image: CGImage?
    @Published var isRendering = false
    @Published var status = ""
    @Published var search = ""
    /// 表示倍率（拡大時はプレビューの解像度も上げる）
    @Published var viewZoom: Double = 1 {
        didSet {
            let need = Self.previewMax(viewZoom)
            if need > lastPreviewMax + 1 { schedule() }
        }
    }
    private var lastPreviewMax: Double = 900
    static func previewMax(_ z: Double) -> Double { min(3200, 900 * max(1, z)) }

    private var token: CancelToken?
    private var work: DispatchWorkItem?
    private let queue = DispatchQueue(label: "nature.render", qos: .userInitiated)

    /// 自然物のタブを開いたか。開くまでは計算しない。
    /// 起動直後に重い地形を描き始めると、最初に見えているフラクタルの表示が遅くなる
    private var active = false

    init() {
        loadPreset()
    }

    func activate() {
        guard !active else { return }
        active = true
        schedule()
    }

    var preset: NaturePreset? {
        guard let id = selectedID else { return nil }
        return NatureCatalog.byID[id]
    }

    var specs: [ParamSpec] {
        guard let p = preset else { return [] }
        return NatureCatalog.specs(p.engine)
    }

    func filteredPresets(in category: String) -> [NaturePreset] {
        NatureCatalog.all.filter { p in
            p.category == category
                && (search.isEmpty
                    || p.name.localizedCaseInsensitiveContains(search)
                    // 英語表示のときは訳した名前でも引けるようにする
                    || T(p.name).localizedCaseInsensitiveContains(search))
        }
    }

    func loadPreset() {
        guard let p = preset else { return }
        values = NatureCatalog.defaults(for: p)
        palette = p.paletteRGB
        schedule()
    }

    func resetParams() {
        guard let p = preset else { return }
        let seed = values["seed"]
        var v = NatureCatalog.defaults(for: p)
        if let seed { v["seed"] = seed }
        values = v
    }

    func resetColors() {
        guard let p = preset else { return }
        palette = p.paletteRGB
        values["hue"] = 0
        values["saturation"] = 1
        values["brightness"] = 1
    }

    /// パレットに色を追加（最後の2色の中間を少しずらした色）。グラデーションで描く種類では色数が増え、
    /// 1つ1つの色のばらつきにも使われます
    func addColor() {
        guard let last = palette.last else { return }
        let prev = palette.count > 1 ? palette[palette.count - 2] : last
        let mid = prev.mix(last, 0.5)
        // はっきり違いが分かる色（色相を大きくずらす）。追加後に色の欄で好きな色に変えられます
        let shift: Float = (palette.count % 2 == 0 ? 1 : -1) * Float.random(in: 35...70)
        palette.append(mid.adjusted(hueShift: shift, saturation: 1.2, brightness: 1.05))
    }

    func removeColor() {
        guard let p = preset, palette.count > p.paletteRGB.count else { return }
        palette.removeLast()
    }

    func randomSeed() {
        values["seed"] = Double(Int.random(in: 0...99999))
    }

    /// パラメータを既定値の周辺でランダムに変化させる
    func randomize() {
        guard let p = preset else { return }
        let def = NatureCatalog.defaults(for: p)
        var v = values
        for s in specs {
            let base = def[s.key] ?? s.defaultValue
            let span = s.range.upperBound - s.range.lowerBound
            var x = base + Double.random(in: -0.18...0.18) * span
            x = min(max(x, s.range.lowerBound), s.range.upperBound)
            if s.isInteger { x = x.rounded() }
            v[s.key] = x
        }
        v["seed"] = Double(Int.random(in: 0...99999))
        values = v
    }

    func binding(_ s: ParamSpec) -> Binding<Double> {
        Binding(get: { self.values[s.key] ?? s.defaultValue },
                set: { self.values[s.key] = s.isInteger ? $0.rounded() : $0 })
    }

    func paletteBinding(_ i: Int) -> Binding<Color> {
        Binding(get: { i < self.palette.count ? self.palette[i].color : .black },
                set: { if i < self.palette.count { self.palette[i] = RGB(color: $0) } })
    }

    /// プレビューは出力と同じ縦横比で最大 900px
    private var previewSize: (Int, Int) {
        let w = max(16, outputWidth), h = max(16, outputHeight)
        let s = min(1.0, Self.previewMax(viewZoom) / Double(max(w, h)))
        return (max(16, Int(Double(w) * s)), max(16, Int(Double(h) * s)))
    }

    func outputSizeChanged() { schedule() }

    func schedule() {
        guard active else { return }
        work?.cancel()
        let item = DispatchWorkItem { [weak self] in self?.render() }
        work = item
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.15, execute: item)
    }

    private func render() {
        guard let p = preset else { return }
        token?.cancel()
        let tk = CancelToken()
        token = tk
        let (w, h) = previewSize
        lastPreviewMax = Self.previewMax(viewZoom)
        let v = values, pal = palette
        isRendering = true
        status = T("計算中…")
        let start = Date()
        queue.async { [weak self] in
            let img = NatureRenderer.render(preset: p, values: v, palette: pal, width: w, height: h, token: tk)
            let el = Date().timeIntervalSince(start)
            DispatchQueue.main.async {
                guard let self, self.token === tk else { return }
                if let img { self.image = img }
                self.isRendering = false
                self.status = String(format: T("プレビュー %d×%d  %.2f秒"), w, h, el)
            }
        }
    }

    func save() {
        guard let p = preset else { return }
        guard let url = ImageSaver.chooseURL(defaultName: "\(p.name).png", type: .png) else { return }
        let w = max(16, outputWidth), h = max(16, outputHeight)
        let v = values, pal = palette
        status = String(format: T("高解像度で生成中… %d×%d"), w, h)
        isRendering = true
        let tk = CancelToken()
        SaveCenter.shared.begin(status, token: tk)
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let img = NatureRenderer.render(preset: p, values: v, palette: pal, width: w, height: h, token: tk)
            let ok = tk.isCancelled ? false : img.map { ImageSaver.savePNG($0, to: url) } ?? false
            DispatchQueue.main.async {
                self?.isRendering = false
                self?.status = tk.isCancelled ? T("書き出しを中断しました") : ok ? String(format: T("保存しました: %@"), url.lastPathComponent) : T("保存に失敗しました")
                SaveCenter.shared.finish(ok ? [url] : [], failure: T("保存に失敗しました"))
            }
        }
    }
}
