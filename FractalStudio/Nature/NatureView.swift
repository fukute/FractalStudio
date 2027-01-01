import SwiftUI

struct NatureView: View {
    @ObservedObject var model: NatureModel
    @ObservedObject private var ui = AppUI.shared
    @ObservedObject private var l10n = L10n.shared

    @State private var showPanel = true

    var body: some View {
        layout
            // このタブを初めて開いたときに描き始める（起動直後の計算を取り合わない）
            .onAppear { model.activate() }
    }

    private var layout: some View {
        // 広いときは「一覧・画像・パラメータ」の 3 列。
        // 狭いときは一覧とパラメータをまとめて引き出しに入れ、画像を広く使う
        PanelLayout(panelWidth: 310, contentMinWidth: 740, isOpen: $showPanel) { wide in
            if wide {
                presetList
            } else {
                VStack(spacing: 0) {
                    presetList
                        .frame(maxHeight: 300)
                    Divider()
                    ScrollView {
                        NatureParamPanel(model: model).padding(10)
                    }
                }
            }
        } content: { wide in
            HStack(spacing: 0) {
                imageArea
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                if wide {
                    Divider()
                    ScrollView {
                        NatureParamPanel(model: model).padding(10)
                            .frame(width: 330, alignment: .leading)
                    }
                    .frame(width: 346)
                }
            }
        }
    }

    private var presetList: some View {
        VStack(spacing: 0) {
            HStack(spacing: 6) {
                TextField(T("検索（例：山、雲、桜）"), text: $model.search)
                    .textFieldStyle(.roundedBorder)
                Button {
                    ui.showLibrary = true
                } label: {
                    Image(systemName: "star")
                }
                .help(T("ライブラリ：お気に入りの保存と呼び出し（⌘L）"))
            }
            .padding(8)
            List(selection: $model.selectedID) {
                ForEach(NatureCatalog.categories, id: \.self) { cat in
                    let items = model.filteredPresets(in: cat)
                    if !items.isEmpty {
                        Section(T(cat)) {
                            ForEach(items) { p in
                                Text(T(p.name)).tag(Optional(p.id))
                            }
                        }
                    }
                }
            }
            .listStyle(.sidebar)
            Text(String(format: T("全 %d 種類"), NatureCatalog.all.count))
                .font(.caption)
                .foregroundColor(.secondary)
                .padding(6)
        }
    }

    private var imageArea: some View {
        ZStack {
            Color(white: 0.12)
            if let img = model.image {
                GeometryReader { geo in
                    let iw = CGFloat(img.width), ih = CGFloat(img.height)
                    let fit = min((geo.size.width - 20) / iw, (geo.size.height - 20) / ih)
                    let w = iw * fit * model.viewZoom, h = ih * fit * model.viewZoom
                    ScrollView([.horizontal, .vertical]) {
                        Image(decorative: img, scale: 1)
                            .resizable()
                            .interpolation(.high)
                            .frame(width: w, height: h)
                            .padding(10)
                            .frame(minWidth: geo.size.width, minHeight: geo.size.height)
                    }
                }
            }
            VStack {
                Spacer()
                HStack {
                    Spacer()
                    HStack(spacing: 8) {
                        Button { model.viewZoom = max(1, model.viewZoom / 1.5) } label: {
                            ZoomBarIcon(name: "minus.magnifyingglass")
                        }
                        Slider(value: $model.viewZoom, in: 1...8).frame(minWidth: 60, maxWidth: 180)
                        Button { model.viewZoom = min(8, model.viewZoom * 1.5) } label: {
                            ZoomBarIcon(name: "plus.magnifyingglass")
                        }
                        Text(String(format: "×%.1f", model.viewZoom)).font(.caption.monospacedDigit()).frame(width: 40)
                        Button { model.viewZoom = 1 } label: {
                            ZoomBarIcon(name: "arrow.counterclockwise")
                        }
                    }
                    .buttonStyle(.borderless)
                    .padding(.horizontal, 10).padding(.vertical, 6)
                    .background(.regularMaterial)
                    .cornerRadius(8)
                    .padding(12)
                }
            }
            VStack {
                HStack(spacing: 8) {
                    // 設定の引き出しを開け閉めする。狭い画面では一覧とパラメータがここに入る
                    PanelToggleButton(isOpen: $showPanel)
                    Text(model.status)
                        .font(.caption.monospacedDigit())
                        .foregroundColor(.white)
                        .lineLimit(2)
                        .padding(6)
                        .background(Color.black.opacity(0.55))
                        .cornerRadius(5)
                    Spacer()
                    if model.isRendering { ProgressView().controlSize(.small) }
                }
                Spacer()
            }
            .padding(10)
        }
    }
}

private struct NatureParamPanel: View {
    @ObservedObject var model: NatureModel
    @ObservedObject private var saving = SaveCenter.shared

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            if let p = model.preset {
                Text(T(p.name)).font(.title3.bold())
                Text(T(p.category)).font(.caption).foregroundColor(.secondary)
                HStack {
                    Button(T("おまかせ")) { model.randomize() }
                    Button(T("別の形（シード）")) { model.randomSeed() }
                    Button(T("初期値")) { model.resetParams() }
                }
                GroupBox(T("形・次元・大きさ")) {
                    VStack(alignment: .leading, spacing: 6) {
                        ForEach(model.specs) { s in
                            ParamRow(label: T(s.label), value: model.binding(s), range: s.range,
                                     step: s.isInteger ? 1 : nil, digits: s.isInteger ? 0 : 3)
                        }
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
                GroupBox(T("色（自然界の配色）")) {
                    VStack(alignment: .leading, spacing: 6) {
                        let labels = NatureCatalog.paletteLabels(p.engine)
                        LazyVGrid(columns: [GridItem(.adaptive(minimum: 120), alignment: .leading)], spacing: 4) {
                            ForEach(0..<model.palette.count, id: \.self) { i in
                                ColorPicker(i < labels.count ? T(labels[i]) : String(format: T("追加色%d"), i + 1 - labels.count),
                                            selection: model.paletteBinding(i), supportsOpacity: false)
                                    .font(.caption)
                            }
                        }
                        HStack {
                            Button(T("色を追加")) { model.addColor() }
                            Button(T("追加した色を削除")) { model.removeColor() }
                                .disabled(model.palette.count <= (model.preset?.paletteRGB.count ?? 0))
                        }
                        .font(.caption)
                        ForEach(NatureCatalog.commonSpecs.filter { !["seed", "oneOverF", "fluctuation"].contains($0.key) }) { s in
                            ParamRow(label: T(s.label), value: model.binding(s), range: s.range, digits: 2)
                        }
                        Button(T("色を初期値に戻す")) { model.resetColors() }
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
                GroupBox(T("ゆらぎ（1/f）")) {
                    VStack(alignment: .leading, spacing: 6) {
                        Toggle(T("1/f ゆらぎを使う"), isOn: Binding(get: { (model.values["oneOverF"] ?? 1) > 0.5 },
                                                              set: { model.values["oneOverF"] = $0 ? 1 : 0 }))
                        if let fs = NatureCatalog.commonSpecs.first(where: { $0.key == "fluctuation" }) {
                            ParamRow(label: T(fs.label), value: model.binding(fs), range: fs.range, digits: 2)
                                .disabled((model.values["oneOverF"] ?? 1) < 0.5)
                        }
                        Text(T("枝分かれの角度・長さ・本数、葉の大きさ、川の蛇行などのばらつきを、自然界に多い 1/f ゆらぎ（ピンクノイズ）にします。オフにすると従来の一様な乱数になります。"))
                            .font(.caption).foregroundColor(.secondary)
                            .fixedSize(horizontal: false, vertical: true)
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
                GroupBox(T("乱数")) {
                    if let seed = NatureCatalog.commonSpecs.first(where: { $0.key == "seed" }) {
                        ParamRow(label: T(seed.label), value: model.binding(seed), range: seed.range, step: 1, digits: 0)
                    }
                }
                GroupBox(T("出力")) {
                    VStack(alignment: .leading, spacing: 6) {
                        HStack {
                            TextField(T("幅"), value: $model.outputWidth, format: .number.grouping(.never))
                                .textFieldStyle(.roundedBorder).frame(width: 70)
                            Text("×")
                            TextField(T("高さ"), value: $model.outputHeight, format: .number.grouping(.never))
                                .textFieldStyle(.roundedBorder).frame(width: 70)
                            Menu(T("定型")) {
                                Button("1600×1200") { setSize(1600, 1200) }
                                Button("1920×1080") { setSize(1920, 1080) }
                                Button("2048×2048") { setSize(2048, 2048) }
                                Button("3840×2160") { setSize(3840, 2160) }
                                Button(T("1080×1350（縦）")) { setSize(1080, 1350) }
                            }
                        }
                        Button {
                            model.save()
                        } label: {
                            Label(T("高解像度で PNG 保存"), systemImage: "square.and.arrow.down")
                        }
                        .buttonStyle(.borderedProminent)
                        .disabled(saving.busy)
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
            } else {
                Text(T("左の一覧から種類を選んでください")).foregroundColor(.secondary)
            }
        }
        .onChange(of: model.outputWidth) { _ in model.outputSizeChanged() }
        .onChange(of: model.outputHeight) { _ in model.outputSizeChanged() }
    }

    private func setSize(_ w: Int, _ h: Int) {
        model.outputWidth = w
        model.outputHeight = h
    }
}
