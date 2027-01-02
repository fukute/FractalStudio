import SwiftUI

struct FractalView: View {
    @ObservedObject var model: FractalModel
    @ObservedObject private var ui = AppUI.shared
    @ObservedObject private var l10n = L10n.shared

    @State private var showPanel = true
    /// 情報を出しておくか。-1 はまだ選んでいない（広い画面では出し、狭い画面では隠しておく）
    @AppStorage("showsCanvasInfo") private var infoChoice = -1

    var body: some View {
        PanelLayout(panelWidth: 372, contentMinWidth: 420, isOpen: $showPanel) { _ in
            settingsPanel
        } content: { wide in
            canvasArea(wide: wide)
        }
    }

    // ------------------------------------------------------------ 設定パネル
    private var settingsPanel: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 12) {
                Picker("", selection: $model.mode) {
                    ForEach(FractalDimensionMode.allCases) { Text(T($0.rawValue)).tag($0) }
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .frame(maxWidth: 348)

                switch model.mode {
                case .plane:
                    FormulaSection(model: model)
                case .relief:
                    FormulaSection(model: model)
                    ReliefSection(model: model)
                case .space:
                    Space3DSection(model: model)
                case .buddha:
                    FormulaSection(model: model)
                    BuddhaSection(model: model)
                }
                GradientEditor(gradient: Binding(get: { model.gradient }, set: { model.pickGradient($0) }))
                if model.mode != .buddha {
                    ColorSection(model: model)
                }
                ViewSection(model: model)
                AnimationSection(model: model)
                StillExportSection(model: model)
            }
            .padding(12)
            .frame(maxWidth: 356, alignment: .leading)
        }
    }

    // ------------------------------------------------------------ 描画領域
    // 重ねる表示はすべて overlay にして、描画領域の大きさに影響しないようにする
    private func canvasArea(wide: Bool) -> some View {
        FractalCanvas(model: model)
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            // 書き出し中は、できたコマをそのまま重ねて見せる
            .overlay {
                if let p = model.exportPreview {
                    ZStack {
                        Color.black
                        Image(decorative: p, scale: 1)
                            .resizable()
                            .aspectRatio(contentMode: .fit)
                    }
                    .drawingGroup()
                    .allowsHitTesting(false)
                }
            }
            .overlay(alignment: .topLeading) {
                PanelToggleButton(isOpen: $showPanel).padding(8)
            }
            .overlay(alignment: .topTrailing) {
                let showsInfo = infoIsOpen(wide: wide)
                VStack(alignment: .trailing, spacing: 6) {
                    HStack(spacing: 6) {
                        // 情報を隠していても、進み具合だけは見えるようにする
                        if let p = model.progress, !showsInfo.wrappedValue {
                            Text(percentText(p))
                                .font(.caption.monospacedDigit())
                                .foregroundColor(.white)
                                .padding(.horizontal, 6).padding(.vertical, 3)
                                .background(Color.black.opacity(0.55))
                                .cornerRadius(5)
                        }
                        ProgressView()
                            .controlSize(.small)
                            .opacity(model.isRendering ? 1 : 0)
                        if model.mode == .relief {
                            Button {
                                model.relief.isPrevious.toggle()
                            } label: {
                                Text("Prev.Ver")
                                    .font(.caption.bold())
                                    .lineLimit(1)
                                    .frame(width: 64, height: 30)
                                    .background(model.relief.isPrevious ? Color.accentColor : Color.black.opacity(0.55))
                                    .clipShape(RoundedRectangle(cornerRadius: 7))
                                    .foregroundColor(.white)
                            }
                            .buttonStyle(.borderless)
                            .help(T("ひとつ前の版の描き方と見比べます"))
                        }
                        Button {
                            model.undoView()
                        } label: {
                            canvasLabel(T("戻る"), "arrow.uturn.backward", wide: wide)
                        }
                        .disabled(!model.canUndo)
                        .keyboardShortcut("z", modifiers: .command)
                        .help(T("直前の拡大・移動を取り消します（⌘Z）"))
                        Button {
                            ui.showLibrary = true
                        } label: {
                            canvasLabel(T("ライブラリ"), "star", wide: wide)
                        }
                        .help(T("お気に入りの保存と呼び出し（⌘L）"))
                        InfoToggleButton(isOpen: showsInfo)
                    }
                    if showsInfo.wrappedValue {
                        CanvasInfoOverlay(lines: infoLines, status: model.statusText, isBusy: model.isRendering,
                                          progress: model.progress, compact: !wide)
                    }
                }
                .padding(8)
            }
            .overlay(alignment: .bottomTrailing) {
                VStack(alignment: .trailing, spacing: 8) {
                    if model.mode == .relief || model.mode == .space {
                        CameraSliders(model: model)
                    }
                    ZoomBar(model: model)
                }
                .padding(12)
            }
    }

    /// 狭いときは絵を隠さないように、文字を省いて絵記号だけにする
    @ViewBuilder
    private func canvasLabel(_ title: String, _ symbol: String, wide: Bool) -> some View {
        if wide {
            Label(title, systemImage: symbol)
        } else {
            Image(systemName: symbol)
                .font(.system(size: 14, weight: .medium))
                .frame(width: 30, height: 30)
                .background(Color.black.opacity(0.55))
                .clipShape(RoundedRectangle(cornerRadius: 7))
                .foregroundColor(.white)
        }
    }

    // ------------------------------------------------------------ 重ねる情報
    private var infoLines: [CanvasInfoOverlay.InfoLine] {
        var out: [CanvasInfoOverlay.InfoLine] = [.init(text: model.coordinateText)]
        if !model.methodText.isEmpty {
            out.append(.init(text: T("計算方式: ") + model.methodText, color: .cyan))
        }
        out.append(.init(text: helpText, color: .white.opacity(0.75)))
        return out
    }

    private func infoIsOpen(wide: Bool) -> Binding<Bool> {
        Binding(get: { infoChoice < 0 ? wide : infoChoice == 1 }, set: { infoChoice = $0 ? 1 : 0 })
    }

    private var helpText: String {
#if os(iOS)
        // 指での操作
        switch model.mode {
        case .plane, .buddha:
            return T("ダブルタップ: 2倍拡大 / 2本指タップ: 縮小 / 1本指・2本指でなぞる: 移動\nピンチ: 指の位置を中心に拡大縮小 / 長押し(マンデルブロ型): その点のジュリア集合へ")
        case .relief, .space:
            return T("1本指でなぞる: 回転 / 2本指でなぞる: 移動\nピンチ: 指の位置を中心に拡大縮小 / 長押し: その点を回転中心に")
        }
#else
        switch model.mode {
        case .plane:
            return T("ドラッグ: 範囲を選択して拡大 / ダブルクリック: 2倍拡大 / ⇧クリック・右クリック: 縮小\n⌘ドラッグ・右ドラッグ: 移動 / ホイール: ズーム / ⌥クリック(マンデルブロ型): その点のジュリア集合へ")
        case .relief:
            return T("ドラッグ: 範囲を選んで拡大 / ダブルクリック: その点を2倍に拡大 / ⇧ドラッグ: 回転\nホイール: 拡大縮小 / 右ドラッグ: 平行移動 / 右クリック: 縮小 / ⌥クリック: その点を回転中心に")
        case .space:
            return T("ドラッグ: 回転 / ⇧ドラッグ: 範囲を選択して拡大 / ホイール: 前後移動\n右ドラッグ: 平行移動 / ⌥クリック: その点を回転中心に / 右クリック: 引く")
        case .buddha:
            return T("ドラッグ: 範囲を選択して拡大 / ダブルクリック: 2倍拡大 / 右クリック: 縮小 / ⌘ドラッグ: 移動\n標本が増えるにつれて像が細かくなります（拡大時はメトロポリス法で効率よく計算）")
        }
#endif
    }
}

// MARK: - 数式（2D）

private struct FormulaSection: View {
    @ObservedObject var model: FractalModel
    @State private var draft = ""
    @State private var draftZ0 = ""

    private let juliaPresets: [(String, Double, Double)] = [
        (T("デンドライト"), 0, 1), (T("ドゥアディのウサギ"), -0.123, 0.745), (T("サン・マルコの竜"), -0.75, 0.11),
        (T("渦巻き銀河"), -0.8, 0.156), (T("シーホース"), -0.7454, 0.1130), (T("稲妻"), -0.4, 0.6),
        (T("塵"), 0.285, 0.01), (T("羽毛"), -0.70176, -0.3842), (T("渦"), 0.355, 0.355),
    ]

    var body: some View {
        GroupBox(T("複素計算式（手入力）")) {
            VStack(alignment: .leading, spacing: 8) {
                Menu(T("数式のプリセット")) {
                    ForEach(FormulaPreset.all) { p in
                        Button(T(p.name) + "    " + p.formula) {
                            model.applyPreset(p)
                            draft = p.formula
                            draftZ0 = p.z0
                        }
                    }
                }
                Text("zₙ₊₁ =").font(.caption)
                HStack {
                    TextField(T("例: z^2 + c"), text: $draft, onCommit: commit)
                        .textFieldStyle(.roundedBorder)
                        .font(.system(.body, design: .monospaced))
                    Button(T("適用"), action: commit)
                }
                if !model.settings2D.julia {
                    HStack {
                        Text(T("初期値 z₀ =")).font(.caption)
                        TextField("0", text: $draftZ0, onCommit: commit)
                            .textFieldStyle(.roundedBorder)
                            .font(.system(.caption, design: .monospaced))
                    }
                }
                if !model.formulaError.isEmpty {
                    Text("⚠︎ " + model.formulaError).font(.caption).foregroundColor(.red)
                }
                Text(T("使える記号: z, c, zp(1つ前のz), i, pi, e, + − × ÷ ^, sin cos tan sinh cosh tanh exp log sqrt abs arg conj re im fold(=|re|+i|im|)"))
                    .font(.caption2).foregroundColor(.secondary)
                Picker(T("画素の割り当て"), selection: $model.settings2D.julia) {
                    Text(T("c = 画素（マンデルブロ型）")).tag(false)
                    Text(T("z₀ = 画素（ジュリア型）")).tag(true)
                }
                if model.settings2D.julia {
                    ParamRow(label: T("定数 c（実部）"), value: $model.settings2D.cRe, range: -2...2, digits: 8)
                    ParamRow(label: T("定数 c（虚部）"), value: $model.settings2D.cIm, range: -2...2, digits: 8)
                    Menu(T("有名なジュリア集合の c")) {
                        ForEach(juliaPresets, id: \.0) { p in
                            Button(p.0) { model.settings2D.cRe = p.1; model.settings2D.cIm = p.2 }
                        }
                    }
                }
                Picker(T("判定"), selection: $model.settings2D.convergence) {
                    Text(T("発散（|z| が脱出半径を超える）")).tag(false)
                    Text(T("収束（ニュートン法など）")).tag(true)
                }
                if model.settings2D.convergence {
                    ParamRow(label: T("収束の閾値 log₁₀ε"), value: Binding(get: { log10(model.settings2D.epsilon) }, set: { model.settings2D.epsilon = pow(10, $0) }), range: -16 ... -3, digits: 1)
                } else {
                    ParamRow(label: T("脱出半径"), value: $model.settings2D.bailout, range: 2...100000, digits: 0)
                }
                ParamRow(label: T("最大反復回数"), value: intBinding($model.settings2D.maxIter), range: 20...20000, step: 10, digits: 0)
                Toggle(T("拡大するほど反復回数を自動で増やす"), isOn: $model.settings2D.autoIter)
                Picker(T("なめらかさ（平面表示のざらつきを抑える）"), selection: $model.settings2D.supersample) {
                    Text(T("なし（最速）")).tag(1)
                    Text(T("2×2（標準）")).tag(2)
                    Text("3×3").tag(3)
                    Text(T("4×4（最もなめらか）")).tag(4)
                }
                Toggle(T("周期判定で内部の点を早く打ち切る（数倍速い）"), isOn: $model.settings2D.periodicity)
                Toggle(T("GPU で計算する（摂動法の深い拡大で速い）"), isOn: Binding(
                    get: { model.settings2D.useGPU },
                    set: { model.settings2D.useGPU = $0 }))
                    .disabled(!FractalGPU.shared.isAvailable)
                if FractalGPU.shared.isAvailable {
                    HStack {
                        Text(T("GPU が使えるのは摂動法・z^p + c 形・軌道統計を使わない着色のときだけです。それ以外は自動で CPU に戻ります。"))
                            .font(.caption2).foregroundColor(.secondary)
                        Button(T("CPU と結果を比較")) { model.compareGPU() }
                            .font(.caption2)
                    }
                    if let v = FractalGPU.shared.speed {
                        Text(String(format: T("この端末での速さ（100万画素の見込み）：GPU %.0f ミリ秒 ／ CPU %.0f ミリ秒（深い拡大では %.0f ミリ秒）。画素数と拡大率に応じて、速いほうを自動で使います。"),
                                    v.gpuTime(1_000_000) * 1000, v.cpuTime(1_000_000, deep: false) * 1000,
                                    v.cpuTime(1_000_000, deep: true) * 1000))
                            .font(.caption2).foregroundColor(.secondary)
                    }
                    if !model.gpuCompareNote.isEmpty {
                        Text(model.gpuCompareNote).font(.caption2).foregroundColor(.secondary)
                    }
                } else {
                    Text(String(format: T("この環境では GPU 計算を使えません（%@）"), FractalGPU.shared.setupError))
                        .font(.caption2).foregroundColor(.secondary)
                }
                Picker(T("計算精度"), selection: $model.settings2D.precision) {
                    ForEach(PrecisionMode.allCases) { Text(T($0.name)).tag($0) }
                }
                Text(T("深い拡大では「摂動法」で多倍長の参照軌道を使い、荒れずに約10³⁰⁰倍まで拡大できます（多項式・fold・conj を使う式）。sin などを含む式は4倍精度になります。"))
                    .font(.caption2).foregroundColor(.secondary)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .onAppear {
                draft = model.settings2D.formula
                draftZ0 = model.settings2D.z0
            }
        }
    }

    private func commit() {
        var s = model.settings2D
        s.formula = draft
        s.z0 = draftZ0.isEmpty ? "0" : draftZ0
        model.settings2D = s
    }
}

// MARK: - 高低差

private struct ReliefSection: View {
    @ObservedObject var model: FractalModel

    private var lookBinding: Binding<Int> {
        Binding(get: { model.relief.isClassic ? 2 : model.relief.isPrevious ? 1 : 0 }, set: { v in
            var r = model.relief
            r.setClassic(v == 2)
            r.isPrevious = v == 1
            model.relief = r
        })
    }

    var body: some View {
        GroupBox(T("高低差（反復回数を高さに）")) {
            VStack(alignment: .leading, spacing: 8) {
                Menu(T("おすすめのスタイルを適用")) {
                    ForEach(ReliefStyle.allCases) { st in
                        Button(T(st.rawValue)) { model.applyReliefStyle(st) }
                    }
                }
                Picker(T("描き方"), selection: lookBinding) {
                    Text(T("いまの版")).tag(0)
                    Text("Prev.Ver").tag(1)
                    // beta1 の描き方で保存したものを開いたときだけ出す
                    if model.relief.isClassic { Text("beta1").tag(2) }
                }
                .pickerStyle(.segmented)
                Toggle(T("まわりも描いて画面いっぱいにする"), isOn: $model.relief.fillsView)
                ParamRow(label: T("高さ"), value: $model.relief.heightScale, range: 0.01...1.5)
                Picker(T("高さの対応"), selection: $model.relief.mapping) {
                    ForEach(HeightMapping.allCases) { Text(T($0.rawValue)).tag($0) }
                }
                if model.relief.mapping == .potential || model.relief.mapping == .distance || model.relief.mapping == .saturate {
                    ParamRow(label: T("立ち上がりの急さ"), value: $model.relief.steepness, range: 0.3...8)
                }
                Toggle(T("高低を反転"), isOn: $model.relief.invert)
                ParamRow(label: T("集合内部の高さ"), value: $model.relief.interior, range: 0...1)
                Text(T("尖りを抑える")).font(.caption.bold()).padding(.top, 4)
                ParamRow(label: T("針状の突起を消す（中央値）"), value: $model.relief.despike, range: 0...1)
                ParamRow(label: T("傾斜の上限（0=制限なし・小さいほどなだらか）"), value: $model.relief.maxSlope, range: 0...6)
                ParamRow(label: T("頂上を丸める"), value: $model.relief.topRound, range: 0...1)
                ParamRow(label: T("陰影のやわらかさ"), value: $model.relief.shadeSoftness, range: 0...1)
                ParamRow(label: T("なめらかさ（ぼかし）"), value: intBinding($model.relief.smoothing), range: 0...8, step: 1, digits: 0)
                ParamRow(label: T("段々（段丘の数, 0=なし）"), value: intBinding($model.relief.terraces), range: 0...40, step: 1, digits: 0)
                ParamRow(label: T("メッシュ線の本数（ワイヤーフレーム, 0=なし）"), value: intBinding($model.relief.wireframe), range: 0...200, step: 1, digits: 0)
                Toggle(T("柱状にする（ビル群のような表現）"), isOn: $model.relief.columns)
                if model.relief.columns {
                    ParamRow(label: T("柱の太さ（セル）"), value: intBinding($model.relief.columnSize), range: 2...32, step: 1, digits: 0)
                    ParamRow(label: T("柱のすき間"), value: $model.relief.columnGap, range: 0...0.8)
                }
                ParamRow(label: T("高さで色付け"), value: $model.relief.heightTint, range: 0...1)
                ParamRow(label: T("地形の細かさ（画面の画素数に対する倍率）"), value: $model.relief.detail, range: 0.25...3)
                Text(T("細かすぎてちらついて見えるときは下げ、ぼんやりして見えるときは上げます（標準 1）。とがって見えるときは「高さ」か「傾斜の上限」を下げます。"))
                    .font(.caption).foregroundColor(.secondary)
                Divider()
                Text(T("ライティング")).font(.caption.bold())
                ParamRow(label: T("明るさ"), value: $model.relief.brightnessGain, range: 0.5...4)
                ParamRow(label: T("環境光（日の当たらない面の明るさ）"), value: $model.relief.fillLight, range: 0...2)
                ParamRow(label: T("光源の方位(°)"), value: $model.relief.lightAzimuth, range: -180...180, digits: 0)
                ParamRow(label: T("光源の高さ(°)"), value: $model.relief.lightElevation, range: 3...90, digits: 0)
                Toggle(T("影"), isOn: $model.relief.shadows)
                ParamRow(label: T("環境光の遮蔽(AO)"), value: $model.relief.ao, range: 0...1)
                ParamRow(label: T("つや"), value: $model.relief.specular, range: 0...2)
                ParamRow(label: T("つやの鋭さ"), value: $model.relief.shininess, range: 4...200, digits: 0)
                ParamRow(label: T("霧"), value: $model.relief.fog, range: 0...1)
                Toggle(T("水面"), isOn: $model.relief.water)
                if model.relief.water {
                    ParamRow(label: T("水位"), value: $model.relief.waterLevel, range: 0...1)
                }
                HStack {
                    ColorPicker(T("背景(上)"), selection: colorBinding($model.relief.bgTop), supportsOpacity: false)
                    ColorPicker(T("背景(下)"), selection: colorBinding($model.relief.bgBottom), supportsOpacity: false)
                }
                Toggle(T("アンチエイリアス"), isOn: $model.relief.supersample)
                ParamRow(label: T("カメラ距離"), value: $model.reliefCamera.distance, range: 0.05...10)
                ParamRow(label: T("視野角(°)"), value: $model.reliefCamera.fov, range: 10...90, digits: 0)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }
}

// MARK: - 3D

private struct Space3DSection: View {
    @ObservedObject var model: FractalModel

    var body: some View {
        GroupBox(T("立体フラクタル（GPU レイマーチング）")) {
            VStack(alignment: .leading, spacing: 8) {
                if !model.metalAvailable {
                    Text(T("Metal が利用できないため 3D は描画できません")).foregroundColor(.red)
                }
                Picker(T("種類"), selection: Binding(get: { model.settings3D.type }, set: { model.selectType3D($0) })) {
                    ForEach(Fractal3DType.allCases) { Text(T($0.name)).tag($0) }
                }
                typeParams
                ParamRow(label: T("反復回数"), value: intBinding($model.settings3D.maxIter), range: 1...(model.settings3D.type.isRelief ? 1000 : 40), step: 1, digits: 0)
                ParamRow(label: T("最大ステップ数"), value: intBinding($model.settings3D.maxSteps), range: 50...1000, step: 10, digits: 0)
                ParamRow(label: T("精度（ディテール）"), value: $model.settings3D.detail, range: 0.2...4)
                Divider()
                Text(T("ライティング")).font(.caption.bold())
                ParamRow(label: T("光源の方位(°)"), value: $model.settings3D.lightAzimuth, range: -180...180, digits: 0)
                ParamRow(label: T("光源の仰角(°)"), value: $model.settings3D.lightElevation, range: -90...90, digits: 0)
                Toggle(T("光源をカメラに追従"), isOn: $model.settings3D.lightFollowsCamera)
                ParamRow(label: T("鏡面反射"), value: $model.settings3D.specular, range: 0...2)
                ParamRow(label: T("アンビエントオクルージョン"), value: $model.settings3D.ao, range: 0...1)
                Toggle(T("ソフトシャドウ"), isOn: $model.settings3D.shadows)
                ParamRow(label: T("霧"), value: $model.settings3D.fog, range: 0...2)
                Picker(T("アンチエイリアス"), selection: $model.settings3D.antialias) {
                    Text(T("なし")).tag(1)
                    Text("2×2").tag(2)
                    Text("3×3").tag(3)
                }
                HStack {
                    ColorPicker(T("背景(上)"), selection: colorBinding($model.settings3D.bgTop), supportsOpacity: false)
                    ColorPicker(T("背景(下)"), selection: colorBinding($model.settings3D.bgBottom), supportsOpacity: false)
                }
                Divider()
                Text(T("カメラ")).font(.caption.bold())
                ParamRow(label: T("距離"), value: $model.camera.distance, range: 0.0001...20, digits: 6)
                ParamRow(label: T("視野角(°)"), value: $model.camera.fov, range: 5...100, digits: 1)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }

    @ViewBuilder private var typeParams: some View {
        switch model.settings3D.type {
        case .mandelbulb:
            ParamRow(label: T("べき指数"), value: $model.settings3D.power, range: 2...16)
        case .mandelbox:
            ParamRow(label: T("スケール"), value: $model.settings3D.boxScale, range: -3...3)
        case .quaternionJulia:
            ParamRow(label: "c.x", value: $model.settings3D.qx, range: -1.5...1.5)
            ParamRow(label: "c.y", value: $model.settings3D.qy, range: -1.5...1.5)
            ParamRow(label: "c.z", value: $model.settings3D.qz, range: -1.5...1.5)
            ParamRow(label: "c.w", value: $model.settings3D.qw, range: -1.5...1.5)
        case .mandelbrotRelief:
            ParamRow(label: T("高さ"), value: $model.settings3D.heightScale, range: 0.01...1.5)
        case .juliaRelief:
            ParamRow(label: T("高さ"), value: $model.settings3D.heightScale, range: 0.01...1.5)
            ParamRow(label: T("c（実部）"), value: $model.settings3D.reliefRe, range: -2...2, digits: 5)
            ParamRow(label: T("c（虚部）"), value: $model.settings3D.reliefIm, range: -2...2, digits: 5)
        case .menger, .sierpinski:
            EmptyView()
        }
    }
}

// MARK: - 画面上のカメラのスライダ

/// カメラの距離と視野角。絵の右下のアイコンで、いつでも出し入れできる。
/// 設定を開かずに、絵を見ながら変えられるようにする
struct CameraSliders: View {
    @ObservedObject var model: FractalModel
    @AppStorage("showsCameraSliders") private var isOpen = false

    var body: some View {
        HStack(alignment: .bottom, spacing: 6) {
            if isOpen {
                VStack(spacing: 2) {
                    row(T("距離"), String(format: "%.3g", model.cameraDistance)) {
                        Slider(value: Binding(get: { model.distanceSliderValue }, set: { model.distanceSliderValue = $0 }),
                               in: model.distanceSliderRange, onEditingChanged: { model.distanceSliderEditing($0) })
                            .accessibilityLabel(T("カメラの距離"))
                    }
                    row(T("視野角"), String(format: "%.0f°", model.cameraFov)) {
                        Slider(value: Binding(get: { model.fovSliderValue }, set: { model.fovSliderValue = $0 }),
                               in: model.fovSliderRange, onEditingChanged: { model.fovSliderEditing($0) })
                            .accessibilityLabel(T("視野角"))
                    }
                }
                .padding(.horizontal, 10)
                .padding(.vertical, 6)
                .frame(maxWidth: 300)
                .background(.regularMaterial)
                .cornerRadius(8)
            }
            Button {
                withAnimation(.easeOut(duration: 0.15)) { isOpen.toggle() }
            } label: {
                Image(systemName: "camera.aperture")
                    .font(.system(size: 17, weight: .medium))
                    .frame(width: 36, height: 36)
                    .background(isOpen ? Color.accentColor : Color.black.opacity(0.55))
                    .clipShape(RoundedRectangle(cornerRadius: 8))
                    .foregroundColor(.white)
            }
            .buttonStyle(.borderless)
            .accessibilityLabel(T("カメラの距離と視野角"))
            .help(T("カメラの距離と視野角"))
        }
    }

    private func row<S: View>(_ title: String, _ value: String, @ViewBuilder slider: () -> S) -> some View {
        HStack(spacing: 8) {
            Text(title).font(.caption).lineLimit(1).minimumScaleFactor(0.7)
                .frame(width: 46, alignment: .leading)
            slider().frame(minWidth: 60)
            Text(value).font(.caption.monospacedDigit()).lineLimit(1).minimumScaleFactor(0.7)
                .frame(width: 44, alignment: .trailing)
        }
    }
}

// MARK: - 画面上のズーム操作

/// 幅は決め打ちにしない。スライダが残りの幅に合わせて縮むので、
/// iPhone の縦画面のような狭い所でも端が切れない
struct ZoomBar: View {
    @ObservedObject var model: FractalModel

    var body: some View {
        HStack(spacing: 8) {
            Button {
                model.zoomStep(2.0)
            } label: {
                ZoomBarIcon(name: "minus.magnifyingglass")
            }
            .help(T("縮小（1/2）"))
            Slider(value: Binding(get: { model.zoomSliderValue }, set: { model.zoomSliderValue = $0 }),
                   in: model.zoomSliderRange, onEditingChanged: { editing in model.zoomSliderEditing(editing) })
                .frame(minWidth: 60, maxWidth: 220)
                .help(T("拡大率（対数目盛）"))
            Button {
                model.zoomStep(0.5)
            } label: {
                ZoomBarIcon(name: "plus.magnifyingglass")
            }
            .help(T("拡大（2倍）"))
            Text(model.zoomLabel)
                .font(.caption.monospacedDigit())
                .lineLimit(1)
                .minimumScaleFactor(0.7)
                .frame(width: 66, alignment: .trailing)
            Button {
                model.resetView()
            } label: {
                ZoomBarIcon(name: "arrow.counterclockwise")
            }
            .help(T("初期表示に戻す"))
        }
        .buttonStyle(.borderless)
        .padding(.horizontal, 10)
        .padding(.vertical, 6)
        .background(.regularMaterial)
        .cornerRadius(8)
    }
}

// MARK: - ブッダブロ

private struct BuddhaSection: View {
    @ObservedObject var model: FractalModel

    var body: some View {
        GroupBox(T("ブッダブロ（軌道の密度）")) {
            VStack(alignment: .leading, spacing: 8) {
                Text(T("発散する点 c の軌道 z₁, z₂, … が通った場所を数えて濃淡にします（Melinda Green, 1993）。上の数式・ジュリア型の設定がそのまま使われます。"))
                    .font(.caption).foregroundColor(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
                Menu(T("プリセット")) {
                    ForEach(BuddhaPreset.allCases) { p in
                        Button(T(p.rawValue)) { var b = model.buddha; p.apply(&b); model.buddha = b }
                    }
                }
                Toggle(T("ネビュラブロ（反復回数の異なる3層を赤・緑・青に）"), isOn: $model.buddha.nebula)
                if model.buddha.nebula {
                    ParamRow(label: T("赤の層の最大反復"), value: intBinding($model.buddha.maxR), range: 10...50000, step: 10, digits: 0)
                    ParamRow(label: T("緑の層の最大反復"), value: intBinding($model.buddha.maxG), range: 10...50000, step: 10, digits: 0)
                    ParamRow(label: T("青の層の最大反復"), value: intBinding($model.buddha.maxB), range: 10...50000, step: 10, digits: 0)
                    Toggle(T("3 層をグラデーションで着色"), isOn: $model.buddha.gradientOn)
                    if !model.buddha.gradientOn {
                        ColorPicker(T("赤の層の色"), selection: colorBinding($model.buddha.colorR), supportsOpacity: false)
                        ColorPicker(T("緑の層の色"), selection: colorBinding($model.buddha.colorG), supportsOpacity: false)
                        ColorPicker(T("青の層の色"), selection: colorBinding($model.buddha.colorB), supportsOpacity: false)
                    }
                } else {
                    ParamRow(label: T("最大反復"), value: intBinding($model.buddha.maxIter), range: 10...100000, step: 10, digits: 0)
                    Toggle(T("グラデーションで着色"), isOn: $model.buddha.useGradient)
                    if !model.buddha.useGradient {
                        ColorPicker(T("色"), selection: colorBinding($model.buddha.colorR), supportsOpacity: false)
                    }
                }
                ParamRow(label: T("最小反復（短い軌道を除く）"), value: intBinding($model.buddha.minIter), range: 0...1000, step: 1, digits: 0)
                Toggle(T("アンチブッダブロ（発散しない軌道）"), isOn: $model.buddha.anti)
                Picker(T("標本の取り方"), selection: $model.buddha.sampling) {
                    Text(T("自動")).tag(0)
                    Text(T("一様（全体表示向き）")).tag(1)
                    Text(T("メトロポリス法（拡大向き）")).tag(2)
                }
                ParamRow(label: T("目標の標本数（百万）"), value: $model.buddha.targetMillions, range: 1...2000, digits: 0)
                ParamRow(label: T("解像度の倍率"), value: $model.buddha.resolution, range: 0.5...2, step: 0.25)
                Button(T("標本を追加（2倍に）")) { model.addBuddhaSamples() }
                Divider()
                ParamRow(label: T("明るさ"), value: $model.buddha.exposure, range: 0.1...5)
                ParamRow(label: T("コントラスト（ガンマ）"), value: $model.buddha.gamma, range: 0.15...1.5)
                ParamRow(label: T("もやを消す強さ"), value: $model.buddha.blackPoint, range: 0...4)
                ColorPicker(T("背景色"), selection: colorBinding($model.buddha.background), supportsOpacity: false)
                ParamRow(label: T("動画1コマの標本数（百万）"), value: $model.buddha.animMillions, range: 0.5...200, digits: 1)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }
}

// MARK: - 色

private struct ColorSection: View {
    /// 等高線をオフにしたときに、本数を覚えておく
    @State private var lastContours = 12
    @ObservedObject var model: FractalModel

    var body: some View {
        GroupBox(T("配色")) {
            VStack(alignment: .leading, spacing: 8) {
                if model.mode != .space {
                    ParamRow(label: T("色の密度（周期）"), value: $model.colors.density, range: 0.05...10)
                    ParamRow(label: T("色のずらし"), value: $model.colors.offset, range: 0...1)
                    Picker(T("反復回数→色の対応"), selection: $model.colors.mapping) {
                        ForEach(ColorMapping.allCases) { Text(T($0.rawValue)).tag($0) }
                    }
                    ParamRow(label: T("陰影起伏（ヒルシェード）の強さ"), value: $model.colors.hillshade, range: 0...1.5)
                    ParamRow(label: T("陰影の光の方向(°)"), value: $model.colors.slopeAngle, range: -180...180, digits: 0)
                    Toggle(T("なめらかな面に等高線を入れる"), isOn: Binding(
                        get: { model.colors.contours > 0 },
                        set: { on in
                            if on {
                                model.colors.contours = max(1, lastContours)
                            } else {
                                lastContours = max(1, model.colors.contours)
                                model.colors.contours = 0
                            }
                        }))
                    if model.colors.contours > 0 {
                        ParamRow(label: T("等高線の本数"), value: intBinding($model.colors.contours), range: 1...30, step: 1, digits: 0)
                        ParamRow(label: T("等高線の濃さ"), value: $model.colors.contourStrength, range: 0...1)
                    }
                    ParamRow(label: T("ざらつきの抑制"), value: $model.colors.grain, range: 0...1)
                    DisclosureGroup(T("仕上げ（明るさ・コントラスト・彩度）")) {
                        VStack(alignment: .leading, spacing: 6) {
                            ParamRow(label: T("明るさ"), value: $model.colors.exposure, range: -1...1)
                            ParamRow(label: T("コントラスト"), value: $model.colors.contrast, range: -1...1)
                            ParamRow(label: T("彩度"), value: $model.colors.saturation, range: -1...1)
                            ParamRow(label: T("ガンマ"), value: $model.colors.gamma, range: 0.3...3)
                            ParamRow(label: T("光沢の強さ"), value: $model.colors.specular, range: 0...1.5)
                            ParamRow(label: T("光沢の鋭さ"), value: $model.colors.shininess, range: 2...120, digits: 0)
                            Toggle(T("階調の段差を散らす（バンディング低減）"), isOn: $model.colors.dither)
                        }
                    }
                    Picker(T("着色方式"), selection: $model.colors.method) {
                        ForEach(ColorMethod.allCases) { Text(T($0.name)).tag($0) }
                    }
                    Text(model.colors.method.help)
                        .font(.caption).foregroundColor(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                    if model.colors.method.usesTrap {
                        ParamRow(label: T("トラップ中心 X"), value: $model.colors.trapX, range: -2...2)
                        ParamRow(label: T("トラップ中心 Y"), value: $model.colors.trapY, range: -2...2)
                        if model.colors.method == .ringTrap {
                            ParamRow(label: T("円の半径"), value: $model.colors.trapRadius, range: 0.01...3)
                        }
                    }
                    if model.colors.method.isPattern {
                        ParamRow(label: T("模様の細かさ（分割数）"), value: intBinding($model.colors.patternCells), range: 1...8, step: 1, digits: 0)
                        if model.colors.method == .stainedGlass {
                            ParamRow(label: T("縁取りの太さ"), value: $model.colors.patternLine, range: 0.5...4)
                        } else {
                            ParamRow(label: T("模様の大きさ"), value: $model.colors.patternSize, range: 0.3...1.2)
                        }
                        if model.colors.method == .flowers {
                            ParamRow(label: T("花びらの数"), value: intBinding($model.colors.petals), range: 3...12, step: 1, digits: 0)
                        }
                        Text(T("脱出半径は 1000 以上にすると模様がきれいにそろいます。色は「ステンドグラス」「宝石箱」「紫の花園」などの配色がおすすめです。"))
                            .font(.caption).foregroundColor(.secondary)
                            .fixedSize(horizontal: false, vertical: true)
                    }
                    if model.colors.method == .stripe {
                        ParamRow(label: T("縞の密度"), value: $model.colors.stripeDensity, range: 1...20, step: 1, digits: 0)
                    }
                    if model.colors.method == .slope {
                        ParamRow(label: T("陰影の強さ"), value: $model.colors.slopeStrength, range: 0.1...5)
                        ParamRow(label: T("光の方向(°)"), value: $model.colors.slopeAngle, range: -180...180, digits: 0)
                    }
                    if model.colors.method.canColorInterior {
                        Toggle(T("集合の内部も同じ方式で塗る"), isOn: $model.colors.interiorByMethod)
                    }
                    ColorPicker(T("集合内部の色"), selection: colorBinding($model.colors.interior), supportsOpacity: false)
                } else {
                    ParamRow(label: T("色の密度"), value: $model.settings3D.colorDensity, range: 0.05...10)
                    ParamRow(label: T("色のずらし"), value: $model.settings3D.colorOffset, range: 0...1)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }
}

// MARK: - 表示範囲

private struct ViewSection: View {
    @ObservedObject var model: FractalModel

    var body: some View {
        GroupBox(T("表示範囲")) {
            VStack(alignment: .leading, spacing: 6) {
                if model.mode != .space {
                    BigNumberField(label: T("中心 X"), value: $model.region.cx)
                    BigNumberField(label: T("中心 Y"), value: $model.region.cy)
                    NumberField(label: T("幅"), value: $model.region.scale)
                } else {
                    NumberField(label: T("注視 X"), value: $model.camera.tx)
                    NumberField(label: T("注視 Y"), value: $model.camera.ty)
                    NumberField(label: T("注視 Z"), value: $model.camera.tz)
                }
                HStack {
                    Button(T("初期表示に戻す")) { model.resetView() }
                    Button(T("一つ前に戻る")) { model.undoView() }.disabled(!model.canUndo)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }
}

// MARK: - アニメーション

private struct AnimationSection: View {
    @ObservedObject var model: FractalModel

    var body: some View {
        GroupBox(T("連続ズーム・アニメーション")) {
            VStack(alignment: .leading, spacing: 8) {
                autoSection
                Divider()
                Toggle(T("範囲選択するたびにキーフレームを追加"), isOn: $model.autoKeyframe)
                HStack {
                    Button(T("現在の表示を追加")) { model.addKeyframe() }
                    Button(T("全削除")) { model.clearKeyframes() }
                }
                keyframeList
                Divider()
                ParamRow(label: T("クイックズーム倍率 10^n"), value: $model.anim.quickZoomExponent, range: 1...13, step: 0.5, digits: 1)
                HStack {
                    Button(T("今の表示で終わる経路にする")) { model.makePathToCurrent() }
                    Button(T("現在の中心へさらに深く")) { model.makeQuickZoom() }
                }
                Divider()
                ParamRow(label: T("動画の長さ(秒)"), value: $model.anim.duration, range: 1...120, digits: 1)
                Picker(T("フレームレート"), selection: $model.anim.fps) {
                    Text("24 fps").tag(24)
                    Text("30 fps").tag(30)
                    Text("60 fps").tag(60)
                }
                HStack {
                    Text(T("サイズ")).font(.caption)
                    TextField(T("幅"), value: $model.anim.width, format: .number.grouping(.never))
                        .textFieldStyle(.roundedBorder).frame(width: 70)
                    Text("×")
                    TextField(T("高さ"), value: $model.anim.height, format: .number.grouping(.never))
                        .textFieldStyle(.roundedBorder).frame(width: 70)
                    Menu(T("定型")) {
                        Button("1280×720") { model.anim.width = 1280; model.anim.height = 720 }
                        Button("1920×1080") { model.anim.width = 1920; model.anim.height = 1080 }
                        Button("3840×2160") { model.anim.width = 3840; model.anim.height = 2160 }
                        Button("1080×1080") { model.anim.width = 1080; model.anim.height = 1080 }
                    }
                }
                HStack {
                    Menu(T("高精細モード")) {
                        Button(T("1080p30 ／ 2×2 ／ ブラー2　（標準の約4.5倍の時間）")) {
                            model.applyHighQuality(width: 1920, height: 1080, supersample: 2, fps: 30, blur: 2, quality: 2, still: .fhd)
                        }
                        Button(T("1080p60 ／ 2×2 ／ ブラー2　（約9倍）")) {
                            model.applyHighQuality(width: 1920, height: 1080, supersample: 2, fps: 60, blur: 2, quality: 2.5, still: .fhd)
                        }
                        Button(T("1440p30 ／ 3×3 ／ ブラー2　（約18倍）")) {
                            model.applyHighQuality(width: 2560, height: 1440, supersample: 3, fps: 30, blur: 2, quality: 2.5, still: .qhd)
                        }
                        Button(T("4K30 ／ 2×2 ／ ブラー2　（約18倍）")) {
                            model.applyHighQuality(width: 3840, height: 2160, supersample: 2, fps: 30, blur: 2, quality: 3, still: .uhd)
                        }
                        Button(T("4K60 ／ 3×3 ／ ブラー2　（約80倍・数日かかります）")) {
                            model.applyHighQuality(width: 3840, height: 2160, supersample: 3, fps: 60, blur: 2, quality: 4, still: .uhd)
                        }
                        Divider()
                        Button(T("標準に戻す（720p30 ／ 2×2 ／ ブラー無し）")) {
                            model.applyHighQuality(width: 1280, height: 720, supersample: 2, fps: 30, blur: 1, quality: 1, still: .fhd)
                        }
                    }
                    Button(T("所要時間を見積もる")) { model.estimateExportTime() }
                }
                Stepper(String(format: T("モーションブラー（1コマの合成枚数） %d"), model.anim.motionBlur), value: $model.anim.motionBlur, in: 1...8)
                ParamRow(label: T("画質（ビットレート倍率）"), value: $model.anim.quality, range: 0.3...4, digits: 1)
                Toggle(T("H.265（HEVC）で書き出す"), isOn: $model.anim.hevc)
                Toggle(T("下書き画質で速く書き出す（縦横半分・1画素1点）"), isOn: $model.anim.draft)
                Toggle(T("書き出し中にコマを画面に出す"), isOn: $model.anim.showPreview)
                Picker(T("進み方"), selection: $model.anim.direction) {
                    ForEach(ZoomDirection.allCases) { d in Text(T(d.rawValue)).tag(d) }
                }
                ParamRow(label: T("緩急（速度の波の強さ）"), value: $model.anim.dynamics, range: 0...0.9)
                Stepper(String(format: T("波の回数 %d"), model.anim.pulses), value: $model.anim.pulses, in: 0...8)
                Toggle(T("ズーム速度を一定にする"), isOn: $model.anim.constantSpeed)
                Toggle(T("キーフレームごとに加減速"), isOn: $model.anim.easing)
                ParamRow(label: T("色の回転(周/秒)"), value: $model.anim.colorCycle, range: -1...1)
                if model.mode == .space {
                    Picker(T("アンチエイリアス"), selection: $model.anim.antialias3D) {
                        Text(T("なし")).tag(1)
                        Text("2×2").tag(2)
                    }
                }
                if let p = model.exportProgress {
                    ProgressBar(value: p)
                    Button(T("中断")) { model.cancelExport() }
                } else {
                    // 何を書き出すのかを必ず目に入るところに出す
                    let note = model.exportPathNote
                    VStack(alignment: .leading, spacing: 4) {
                        Text(note.text).font(.caption.monospacedDigit())
                        if note.differs {
                            HStack(spacing: 6) {
                                Image(systemName: "exclamationmark.triangle.fill").foregroundColor(.orange)
                                Text(T("いま画面に出ている場所とは別の経路です")).font(.caption).foregroundColor(.orange)
                                Button(T("今の表示で終わる経路にする")) { model.makePathToCurrent() }
                                    .buttonStyle(.borderless)
                            }
                        }
                    }
                    HStack {
                        Button {
                            model.exportDraft()
                        } label: {
                            Label(T("試写（下書き画質・約8分の1の時間）"), systemImage: "eye")
                        }
                        Button {
                            model.exportAnimation()
                        } label: {
                            Label(T("MP4 動画を書き出す"), systemImage: "film")
                        }
                        .buttonStyle(.borderedProminent)
                    }
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }

    /// 動画1コマあたりの拡大率（大きすぎると目で追えない）
    private var perFrameZoom: Double {
        let frames = max(2.0, model.anim.duration * Double(model.anim.fps)) - 1
        let f = model.anim.direction == .roundTrip ? frames / 2 : frames
        return pow(10, model.autoZoom.depthExponent / max(1, f))
    }

    private var speedNote: String {
        let z = perFrameZoom
        let perSec = pow(z, Double(model.anim.fps))
        // 参考にした深いズーム動画は毎秒 ×1.25〜1.6（1秒あたり 0.1〜0.2 桁）ほど
        let judge = perSec > 4 ? T("速すぎます（長さを延ばすか深さを下げてください）")
            : (perSec > 2.2 ? T("やや速めです") : (perSec < 1.15 ? T("ゆっくりです") : T("参考動画に近い速さです")))
        return String(format: T("1コマあたり ×%.3f（毎秒 ×%.2f）／ %@"), z, perSec, judge)
    }

    /// ランダムな式・配色と自動で探した拡大先で動画を作る
    @ViewBuilder private var autoSection: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text(T("自動生成")).font(.caption.bold())
            ParamRow(label: T("拡大の深さ 10^n 倍"), value: $model.autoZoom.depthExponent, range: 2...40, step: 0.5, digits: 1)
            Toggle(T("計算式をランダムに選ぶ"), isOn: $model.autoZoom.randomFormula)
            Toggle(T("配色・着色方式をランダムに選ぶ"), isOn: $model.autoZoom.randomColor)
            if model.autoZoom.randomColor {
                Toggle(T("なめらかな面に等高線を入れる（動きが見やすい）"), isOn: $model.autoZoom.useContours)
            }
            Toggle(T("ニュートン法で核を探す（中心から放射状に開く）"), isOn: $model.autoZoom.useNucleus)
            if model.autoZoom.useNucleus {
                Stepper(String(format: T("周期の上限 %d"), model.autoZoom.maxPeriod), value: $model.autoZoom.maxPeriod, in: 500...400000, step: 2500)
                ParamRow(label: T("着地（ミニ集合が画面の1/n）"), value: $model.autoZoom.landingFill, range: 3...40, digits: 1)
                Text(T("周期が大きいほど1コマの計算が重くなります（反復回数は周期の8倍）。"))
                    .font(.caption2).foregroundColor(.secondary).fixedSize(horizontal: false, vertical: true)
            } else {
                Toggle(T("最後はミニマンデルブロのきわに着地"), isOn: $model.autoZoom.minibrotLanding)
                Toggle(T("中心を固定してまっすぐ寄る（試験中）"), isOn: $model.autoZoom.centered)
            }
            Toggle(T("深さに合う長さに動画をそろえる"), isOn: $model.autoZoom.fitDuration)
            if model.autoZoom.fitDuration {
                ParamRow(label: T("1秒あたりの拡大（桁）"), value: $model.autoZoom.decadesPerSecond, range: 0.05...0.8, digits: 2)
            }
            HStack {
                Text(T("乱数の種（0 で毎回ちがう）")).font(.caption)
                TextField("0", value: $model.autoZoom.seed, format: .number.grouping(.never))
                    .textFieldStyle(.roundedBorder).frame(width: 70)
            }
            ParamRow(label: T("経路のなめらかさ（1段の拡大率）"), value: $model.autoZoom.stepFactor, range: 1.6...6, digits: 2)
            if let p = model.searchProgress {
                ProgressBar(value: p)
                Button(T("中断")) { model.cancelExport() }
            } else if model.exportProgress == nil {
                HStack {
                    Button(T("自動生成")) { model.autoGenerate(thenExport: false) }
                    Button(T("自動生成して書き出す")) { model.autoGenerate(thenExport: true) }
                        .buttonStyle(.borderedProminent)
                }
            }
            ParamRow(label: T("反復回数＝周期の何倍"), value: $model.autoZoom.iterPerPeriod, range: 6...60, digits: 0)
            Text(speedNote)
                .font(.caption2).foregroundColor(perFrameZoom > 1.15 ? .orange : .secondary)
            Text(T("集合の内部に入らないように境界ぞいを追いかけて拡大先を探します。深さと画面サイズを上げるほど書き出しに時間がかかります。"))
                .font(.caption2).foregroundColor(.secondary)
                .fixedSize(horizontal: false, vertical: true)
        }
    }

    @ViewBuilder private var keyframeList: some View {
        if model.mode != .space {
            if model.keyframes2D.isEmpty {
                Text(T("キーフレームなし（2つ以上必要）")).font(.caption).foregroundColor(.secondary)
            }
            if model.keyframes2D.count > 8 {
                // 自動生成では数十個になるので一覧は畳む
                HStack {
                    Text(String(format: T("キーフレーム %d 個（最大 ×%.3g）"), model.keyframes2D.count,
                                model.baseRegion.scale / (model.keyframes2D.last?.scale ?? 1)))
                        .font(.caption.monospacedDigit())
                    Spacer()
                    Button(T("先頭")) { model.region = model.keyframes2D[0] }.buttonStyle(.borderless)
                    Button(T("最深部")) { if let r = model.keyframes2D.last { model.region = r } }.buttonStyle(.borderless)
                }
            }
            ForEach(model.keyframes2D.count > 8 ? [] : Array(model.keyframes2D.enumerated()), id: \.offset) { i, r in
                HStack {
                    Text(String(format: "%d: ×%.3g", i + 1, model.baseRegion.scale / r.scale))
                        .font(.caption.monospacedDigit())
                    Spacer()
                    Button(T("表示")) { model.region = r }.buttonStyle(.borderless)
                    Button {
                        model.keyframes2D.remove(at: i)
                    } label: { Image(systemName: "trash") }
                    .buttonStyle(.borderless)
                }
            }
        } else {
            if model.keyframes3D.isEmpty {
                Text(T("キーフレームなし（2つ以上必要）")).font(.caption).foregroundColor(.secondary)
            }
            ForEach(Array(model.keyframes3D.enumerated()), id: \.offset) { i, c in
                HStack {
                    Text(String(format: T("%d: 距離 %.4g"), i + 1, c.distance)).font(.caption.monospacedDigit())
                    Spacer()
                    Button(T("表示")) { model.camera = c }.buttonStyle(.borderless)
                    Button {
                        model.keyframes3D.remove(at: i)
                    } label: { Image(systemName: "trash") }
                    .buttonStyle(.borderless)
                }
            }
        }
    }
}

// MARK: - 静止画

private struct StillExportSection: View {
    @ObservedObject var model: FractalModel
    @ObservedObject private var saving = SaveCenter.shared

    var body: some View {
        GroupBox(T("静止画の保存")) {
            VStack(alignment: .leading, spacing: 8) {
                Picker(T("サイズ"), selection: $model.stillSize) {
                    ForEach(ExportSize.allCases) { Text(T($0.rawValue)).tag($0) }
                }
                Button {
                    model.saveStillImage()
                } label: {
                    Label(T("PNG で保存"), systemImage: "square.and.arrow.down")
                }
                .disabled(saving.busy)
                if saving.busy {
                    ProgressBar(value: saving.progress ?? 0)
                    Button(T("中断")) { saving.cancel() }
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }
}

/// 任意桁の10進文字列を編集する欄
private struct BigNumberField: View {
    let label: String
    @Binding var value: String
    @State private var text = ""
    var body: some View {
        HStack {
            Text(label).font(.caption).frame(width: 44, alignment: .leading)
            TextField("", text: $text, onCommit: {
                let t = text.trimmingCharacters(in: .whitespaces)
                if Double(t) != nil || t.allSatisfy({ "0123456789.-+eE".contains($0) }) { value = t }
            })
            .textFieldStyle(.roundedBorder)
            .font(.caption.monospacedDigit())
        }
        .onAppear { text = value }
        .onChange(of: value) { v in text = v }
    }
}
