import SwiftUI

struct NatureView: View {
    @ObservedObject var model: NatureModel
    @ObservedObject private var ui = AppUI.shared

    var body: some View {
        // 左右の幅を固定して、パラメータ操作で画像の領域が変わらないようにする
        HStack(spacing: 0) {
            presetList
                .frame(width: 240)
            Divider()
            imageArea
                .frame(minWidth: 450, maxWidth: .infinity, maxHeight: .infinity)
            Divider()
            ScrollView {
                NatureParamPanel(model: model).padding(10)
                    .frame(width: 330, alignment: .leading)
            }
            .frame(width: 346)
        }
    }

    private var presetList: some View {
        VStack(spacing: 0) {
            HStack(spacing: 6) {
                TextField("検索（例：山、雲、桜）", text: $model.search)
                    .textFieldStyle(.roundedBorder)
                Button {
                    ui.showLibrary = true
                } label: {
                    Image(systemName: "star")
                }
                .help("ライブラリ：お気に入りの保存と呼び出し（⌘L）")
            }
            .padding(8)
            List(selection: $model.selectedID) {
                ForEach(NatureCatalog.categories, id: \.self) { cat in
                    let items = model.filteredPresets(in: cat)
                    if !items.isEmpty {
                        Section(cat) {
                            ForEach(items) { p in
                                Text(p.name).tag(Optional(p.id))
                            }
                        }
                    }
                }
            }
            .listStyle(.sidebar)
            Text("全 \(NatureCatalog.all.count) 種類")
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
                            Image(systemName: "minus.magnifyingglass").frame(width: 18, height: 18)
                        }
                        Slider(value: $model.viewZoom, in: 1...8).frame(width: 180)
                        Button { model.viewZoom = min(8, model.viewZoom * 1.5) } label: {
                            Image(systemName: "plus.magnifyingglass").frame(width: 18, height: 18)
                        }
                        Text(String(format: "×%.1f", model.viewZoom)).font(.caption.monospacedDigit()).frame(width: 40)
                        Button { model.viewZoom = 1 } label: {
                            Image(systemName: "arrow.counterclockwise").frame(width: 18, height: 18)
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
                HStack {
                    Text(model.status)
                        .font(.caption.monospacedDigit())
                        .foregroundColor(.white)
                        .padding(6)
                        .background(Color.black.opacity(0.5))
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

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            if let p = model.preset {
                Text(p.name).font(.title3.bold())
                Text(p.category).font(.caption).foregroundColor(.secondary)
                HStack {
                    Button("おまかせ") { model.randomize() }
                    Button("別の形（シード）") { model.randomSeed() }
                    Button("初期値") { model.resetParams() }
                }
                GroupBox("形・次元・大きさ") {
                    VStack(alignment: .leading, spacing: 6) {
                        ForEach(model.specs) { s in
                            ParamRow(label: s.label, value: model.binding(s), range: s.range,
                                     step: s.isInteger ? 1 : nil, digits: s.isInteger ? 0 : 3)
                        }
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
                GroupBox("色（自然界の配色）") {
                    VStack(alignment: .leading, spacing: 6) {
                        let labels = NatureCatalog.paletteLabels(p.engine)
                        LazyVGrid(columns: [GridItem(.adaptive(minimum: 120), alignment: .leading)], spacing: 4) {
                            ForEach(0..<model.palette.count, id: \.self) { i in
                                ColorPicker(i < labels.count ? labels[i] : "追加色\(i + 1 - labels.count)",
                                            selection: model.paletteBinding(i), supportsOpacity: false)
                                    .font(.caption)
                            }
                        }
                        HStack {
                            Button("色を追加") { model.addColor() }
                            Button("追加した色を削除") { model.removeColor() }
                                .disabled(model.palette.count <= (model.preset?.paletteRGB.count ?? 0))
                        }
                        .font(.caption)
                        ForEach(NatureCatalog.commonSpecs.filter { !["seed", "oneOverF", "fluctuation"].contains($0.key) }) { s in
                            ParamRow(label: s.label, value: model.binding(s), range: s.range, digits: 2)
                        }
                        Button("色を初期値に戻す") { model.resetColors() }
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
                GroupBox("ゆらぎ（1/f）") {
                    VStack(alignment: .leading, spacing: 6) {
                        Toggle("1/f ゆらぎを使う", isOn: Binding(get: { (model.values["oneOverF"] ?? 1) > 0.5 },
                                                              set: { model.values["oneOverF"] = $0 ? 1 : 0 }))
                        if let fs = NatureCatalog.commonSpecs.first(where: { $0.key == "fluctuation" }) {
                            ParamRow(label: fs.label, value: model.binding(fs), range: fs.range, digits: 2)
                                .disabled((model.values["oneOverF"] ?? 1) < 0.5)
                        }
                        Text("枝分かれの角度・長さ・本数、葉の大きさ、川の蛇行などのばらつきを、自然界に多い 1/f ゆらぎ（ピンクノイズ）にします。オフにすると従来の一様な乱数になります。")
                            .font(.caption).foregroundColor(.secondary)
                            .fixedSize(horizontal: false, vertical: true)
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
                GroupBox("乱数") {
                    if let seed = NatureCatalog.commonSpecs.first(where: { $0.key == "seed" }) {
                        ParamRow(label: seed.label, value: model.binding(seed), range: seed.range, step: 1, digits: 0)
                    }
                }
                GroupBox("出力") {
                    VStack(alignment: .leading, spacing: 6) {
                        HStack {
                            TextField("幅", value: $model.outputWidth, format: .number.grouping(.never))
                                .textFieldStyle(.roundedBorder).frame(width: 70)
                            Text("×")
                            TextField("高さ", value: $model.outputHeight, format: .number.grouping(.never))
                                .textFieldStyle(.roundedBorder).frame(width: 70)
                            Menu("定型") {
                                Button("1600×1200") { setSize(1600, 1200) }
                                Button("1920×1080") { setSize(1920, 1080) }
                                Button("2048×2048") { setSize(2048, 2048) }
                                Button("3840×2160") { setSize(3840, 2160) }
                                Button("1080×1350（縦）") { setSize(1080, 1350) }
                            }
                        }
                        Button {
                            model.save()
                        } label: {
                            Label("高解像度で PNG 保存", systemImage: "square.and.arrow.down")
                        }
                        .buttonStyle(.borderedProminent)
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
            } else {
                Text("左の一覧から種類を選んでください").foregroundColor(.secondary)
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
