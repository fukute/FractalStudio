import SwiftUI

struct ColorStop: Identifiable, Hashable, Codable {
    var id = UUID()
    var position: Double
    var color: RGB
}

/// 複数色の周期グラデーション（最後の色→最初の色へつながる）
struct GradientPalette: Hashable, Codable {
    var name: String
    var stops: [ColorStop]

    init(name: String, hexes: [UInt32]) {
        self.name = name
        let n = max(1, hexes.count)
        self.stops = hexes.enumerated().map { i, h in
            ColorStop(position: Double(i) / Double(n), color: RGB(hex: h))
        }
    }

    init(name: String, stops: [ColorStop]) {
        self.name = name
        self.stops = stops
    }

    /// 位置を指定した色 (位置, 16進カラー)
    init(name: String, pairs: [(Double, UInt32)]) {
        self.name = name
        self.stops = pairs.map { ColorStop(position: $0.0, color: RGB(hex: $0.1)) }
    }

    static func named(_ name: String) -> GradientPalette {
        presets.first { $0.name == name } ?? presets[0]
    }

    var sortedStops: [ColorStop] { stops.sorted { $0.position < $1.position } }

    /// n 段階のルックアップテーブル
    func lut(_ n: Int) -> [RGB] {
        let s = sortedStops
        guard let first = s.first, let last = s.last else { return [RGB](repeating: .black, count: n) }
        if s.count == 1 { return [RGB](repeating: first.color, count: n) }
        var out = [RGB]()
        out.reserveCapacity(n)
        for i in 0..<n {
            let t = Double(i) / Double(n)
            var a = last, b = first
            var ta = last.position - 1, tb = first.position
            var found = false
            for k in 0..<s.count where s[k].position > t {
                b = s[k]
                tb = s[k].position
                if k > 0 {
                    a = s[k - 1]
                    ta = s[k - 1].position
                } else {
                    a = last
                    ta = last.position - 1
                }
                found = true
                break
            }
            if !found {
                a = last
                ta = last.position
                b = first
                tb = first.position + 1
            }
            let u = tb - ta > 1e-9 ? (t - ta) / (tb - ta) : 0
            out.append(a.color.mix(b.color, Float(u)))
        }
        return out
    }

    func reversed() -> GradientPalette {
        GradientPalette(name: name, stops: stops.map { ColorStop(position: 1 - $0.position, color: $0.color) })
    }

    static func random() -> GradientPalette {
        var rng = SplitMix64(seed: UInt64.random(in: 0...UInt64.max))
        let base = rng.float()
        let n = 4 + rng.int(3)
        var hexStops: [ColorStop] = []
        for i in 0..<n {
            let h = base + Float(i) * rng.range(0.05, 0.25)
            let s = rng.range(0.3, 1.0)
            let v: Float = i % 2 == 0 ? rng.range(0.05, 0.4) : rng.range(0.7, 1.0)
            hexStops.append(ColorStop(position: Double(i) / Double(n), color: RGB(h: h, s: s, v: v)))
        }
        return GradientPalette(name: "ランダム", stops: hexStops)
    }

    static let presets: [GradientPalette] = [
        GradientPalette(name: "クラシック（青と金）", hexes: [0x000764, 0x206BCB, 0xEDFFFF, 0xFFAA00, 0x000200]),
        GradientPalette(name: "炎", hexes: [0x000000, 0x5A0000, 0xC81E00, 0xFF8C00, 0xFFE650, 0xFFFFE0]),
        GradientPalette(name: "海", hexes: [0x001030, 0x004070, 0x0090B0, 0x7FE0E0, 0xF0FFFF, 0x0060A0]),
        GradientPalette(name: "虹", hexes: [0xFF0000, 0xFF8000, 0xFFFF00, 0x00C000, 0x00A0FF, 0x4000FF, 0xC000FF]),
        GradientPalette(name: "夕焼け", hexes: [0x1A0533, 0x6B1D5C, 0xD4405A, 0xF78C3F, 0xFFD580, 0x3A1050]),
        GradientPalette(name: "森", hexes: [0x0B2E13, 0x2E6B2B, 0x7FB04A, 0xD9E58C, 0x6B4E2E]),
        GradientPalette(name: "氷", hexes: [0x0A1A3A, 0x3A6EA5, 0xA8D8F0, 0xFFFFFF, 0x6FA8DC]),
        GradientPalette(name: "ネオン", hexes: [0x0D0221, 0xFF00A0, 0x00F0FF, 0xFFF000, 0x7A00FF]),
        GradientPalette(name: "大地", hexes: [0x2B1B0E, 0x7A5230, 0xC9A66B, 0x8FA35A, 0x3E5C3A, 0xE8DCC0]),
        GradientPalette(name: "グレースケール", hexes: [0x000000, 0xFFFFFF]),
        GradientPalette(name: "溶岩", hexes: [0x000000, 0x400000, 0xB00000, 0xFF5000, 0xFFD000, 0x300000]),
        GradientPalette(name: "オーロラ", hexes: [0x001018, 0x00704A, 0x30FF90, 0x80C0FF, 0x5000A0]),
        GradientPalette(name: "黄金", hexes: [0x1A1000, 0x806000, 0xFFD700, 0xFFF5C0, 0xA07000]),
        GradientPalette(name: "紫陽花", hexes: [0x2A1B5C, 0x5B6FD6, 0xB48CE6, 0xF0D8F0, 0x4A90C0]),
        GradientPalette(name: "サイケデリック", hexes: [0xFF0080, 0xFFFF00, 0x00FFFF, 0xFF00FF, 0x00FF00, 0x0000FF]),
        GradientPalette(name: "紅葉", hexes: [0x3B0A00, 0xA0300A, 0xE07020, 0xF0C040, 0x8A5A20]),
        GradientPalette(name: "桜", hexes: [0x3A1C2A, 0xB05A7A, 0xF4B6C8, 0xFFF0F4, 0x6A8A4A]),
        GradientPalette(name: "深海", hexes: [0x000005, 0x001A33, 0x00506E, 0x30A0B0, 0x002030]),
        // ---- 追加 ----
        GradientPalette(name: "Map 44（銀と赤）", pairs: [(0, 0xF0F0F0), (0.55, 0xA8A8A8), (0.8, 0x5A5A5A), (0.86, 0x7A0D08), (0.99, 0xD8301F)]),
        GradientPalette(name: "地形（海から雪）", pairs: [(0, 0xC8B98A), (0.08, 0x5E8C3A), (0.35, 0x3F6B2A), (0.6, 0x7A6A55), (0.8, 0x9A9590), (0.92, 0xF4F6FA), (0.99, 0xFFFFFF)]),
        GradientPalette(name: "銅（コッパー）", hexes: [0x1A0A05, 0x7A3B1A, 0xD98C4A, 0xFFE0B0, 0x5A2A10]),
        GradientPalette(name: "ベルベット（紫紺）", hexes: [0x0A0010, 0x3A0A5A, 0x8A2BE2, 0xE0B0FF, 0x200040]),
        GradientPalette(name: "電光", hexes: [0x000010, 0x0020FF, 0x00E0FF, 0xFFFFFF, 0x2000A0]),
        GradientPalette(name: "パステル", hexes: [0xFFD1DC, 0xFFF5BA, 0xC1F0C1, 0xB5D8FF, 0xE0C8FF]),
        GradientPalette(name: "セピア", hexes: [0x2B1B0E, 0x704214, 0xC8A27A, 0xF5E6C8, 0x4A3020]),
        GradientPalette(name: "翡翠", hexes: [0x001A12, 0x0B6E4F, 0x6FD3A8, 0xE8FFF4, 0x0A3D2C]),
        GradientPalette(name: "白黒の縞（ゼブラ）", hexes: [0x000000, 0xFFFFFF, 0x000000, 0xFFFFFF]),
        GradientPalette(name: "ワイン", hexes: [0x1A0008, 0x6B0F2A, 0xB83250, 0xF2B5C0, 0x3A0010]),
        GradientPalette(name: "宇宙", hexes: [0x000008, 0x1B0B3A, 0x6A1B9A, 0xF06292, 0xFFD180, 0x0D47A1]),
        GradientPalette(name: "マグマ（科学可視化）", hexes: [0x000004, 0x3B0F70, 0x8C2981, 0xDE4968, 0xFE9F6D, 0xFCFDBF]),
        GradientPalette(name: "ヴィリディス（科学可視化）", hexes: [0x440154, 0x3B528B, 0x21918C, 0x5EC962, 0xFDE725]),
        GradientPalette(name: "真珠", hexes: [0x2A2A35, 0x9A9AB0, 0xF4F0FF, 0xD8C8E8, 0x6A6A80]),
        // ---- サンプル画像をもとにした多彩な配色 ----
        GradientPalette(name: "桜貝（ピンクとクリーム）", hexes: [0xF6F0D8, 0xE8B8D0, 0xC878A8, 0xB8D8C8, 0xFFF8E8, 0xD8A0C0, 0xA8C8B8]),
        GradientPalette(name: "黄金の彫刻", hexes: [0x1A0F05, 0x5A3A10, 0xB08030, 0xF0D890, 0xFFF6D8, 0xC09040, 0x3A2408]),
        GradientPalette(name: "紫の花園", hexes: [0x101830, 0x3A5890, 0x9060C8, 0xE0A0F0, 0xF8F0C0, 0x6080B0, 0x402868]),
        GradientPalette(name: "紺と氷", hexes: [0x02041C, 0x0A1460, 0x4060B0, 0xC8D8F0, 0xFFFFFF, 0x7088C0, 0x200818]),
        GradientPalette(name: "琥珀と苔", hexes: [0x1A0C04, 0x8A4A10, 0xE89020, 0xF0E040, 0x90A820, 0xC8A070, 0x4A2A10]),
        GradientPalette(name: "灰緑の石", hexes: [0x38423E, 0x70807A, 0xA8B8A8, 0xD8E0D0, 0x8898A0, 0x506058]),
        GradientPalette(name: "宝石箱", hexes: [0xD01020, 0xF0D020, 0x30B060, 0x40C8E0, 0xF8F8F0, 0xE860A0, 0x101010, 0xF08020]),
        GradientPalette(name: "ステンドグラス", hexes: [0xE01818, 0xF07010, 0xF8D010, 0x60C020, 0x10A0A0, 0x2050D0, 0x8030C0, 0xE02080]),
        GradientPalette(name: "青磁（ティール）", hexes: [0x06222A, 0x1A5A66, 0x4A9AA0, 0xA8D8D8, 0xF0FFFF, 0x6AB0B8, 0x10343C]),
        GradientPalette(name: "青と白の渦", hexes: [0x0A1450, 0x2848B0, 0x88A8E8, 0xFFFFFF, 0xD8D0A0, 0x4868C8, 0x101C60]),
        GradientPalette(name: "熱帯（赤・緑・紫）", hexes: [0xD81838, 0xF07820, 0xE8E020, 0x30C030, 0x20B0C0, 0x7030C0, 0xE02890]),
        GradientPalette(name: "白地に虹", hexes: [0xF8F8FC, 0xE0E4F0, 0xF0A0B0, 0xF8D890, 0xA0D8B0, 0x90B8F0, 0xC8A0E0, 0xFFFFFF]),
        GradientPalette(name: "古代の金細工", hexes: [0x18140C, 0x6A5020, 0xD0A040, 0xF8E8B0, 0x9A9A90, 0x505048, 0xB07828]),
        GradientPalette(name: "紫と青と若草", hexes: [0x4010A0, 0x9030E0, 0x3060F0, 0x30C0E0, 0x90D020, 0xE8E040, 0xC040D0]),
        GradientPalette(name: "黄土とオリーブ", hexes: [0x4A5A30, 0xA09040, 0xF0D060, 0xFFF0A0, 0xD08030, 0xA03020, 0x607080]),
        GradientPalette(name: "青と金の羽", hexes: [0x081040, 0x2040C0, 0x70A0F8, 0xD0E0FF, 0xB08040, 0xF0D080, 0x503010]),
        GradientPalette(name: "炎と海", hexes: [0x200808, 0xC03010, 0xF89030, 0xFFF0D0, 0x40C0F0, 0x1050B0, 0x081838]),
        GradientPalette(name: "虹（フル）", hexes: [0xFF0000, 0xFF8000, 0xFFFF00, 0x00D000, 0x00D0D0, 0x0040FF, 0x8000FF, 0xFF00C0]),
        GradientPalette(name: "ロイヤルブルー", hexes: [0x0010D0, 0x3050F0, 0x90A8FF, 0xFFFFFF, 0x30C040, 0xF0D020, 0xD02020]),
        GradientPalette(name: "象牙と黒", hexes: [0x0A0A08, 0x4A3418, 0xC89850, 0xFFF4D8, 0xB8D8D0, 0x282418]),
        GradientPalette(name: "朱と黒と空色", hexes: [0x080408, 0x8A1010, 0xF04828, 0xFFE8D0, 0x88C8E8, 0x303878, 0xC02020]),
        GradientPalette(name: "紅白と水色", hexes: [0x400808, 0xD01818, 0xFFFFFF, 0x40E0F0, 0x102848, 0xF06040, 0xFFE8E0]),
        GradientPalette(name: "灰にネオン", hexes: [0x404448, 0x70787C, 0xA0A8A8, 0xF020C0, 0x30E060, 0xF0E020, 0x20C0F0, 0x585C60]),
    ]
}

/// グラデーションのプレビューバー
struct GradientBar: View {
    let palette: GradientPalette
    var body: some View {
        let s = palette.sortedStops
        var gs = s.map { Gradient.Stop(color: $0.color.color, location: $0.position) }
        if let first = s.first {
            gs.append(Gradient.Stop(color: first.color.color, location: 1))
        }
        return RoundedRectangle(cornerRadius: 4)
            .fill(LinearGradient(gradient: Gradient(stops: gs), startPoint: .leading, endPoint: .trailing))
            .overlay(RoundedRectangle(cornerRadius: 4).stroke(Color.secondary.opacity(0.5)))
    }
}

/// グラデーション編集 UI
struct GradientEditor: View {
    @Binding var gradient: GradientPalette

    var body: some View {
        GroupBox("カラーグラデーション") {
            VStack(alignment: .leading, spacing: 6) {
                Menu {
                    ForEach(GradientPalette.presets, id: \.name) { p in
                        Button(T(p.name)) { gradient = p }
                    }
                } label: {
                    Text(T("プリセット: ") + T(gradient.name))
                }
                GradientBar(palette: gradient).frame(height: 22)
                ForEach($gradient.stops) { $stop in
                    HStack(spacing: 6) {
                        ColorPicker("", selection: colorBinding($stop.color), supportsOpacity: false)
                            .labelsHidden()
                        Slider(value: $stop.position, in: 0...0.999)
                        Text(String(format: "%.2f", stop.position))
                            .font(.caption.monospacedDigit())
                            .frame(width: 34)
                        Button {
                            let id = stop.id
                            gradient.stops.removeAll { $0.id == id }
                        } label: {
                            Image(systemName: "minus.circle")
                        }
                        .buttonStyle(.borderless)
                        .disabled(gradient.stops.count <= 2)
                    }
                }
                HStack {
                    Button("色を追加") { addStop() }
                    Button("逆順") { gradient = gradient.reversed() }
                    Button("ランダム") { gradient = GradientPalette.random() }
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }

    private func addStop() {
        let s = gradient.sortedStops
        var pos = 0.5
        var col = RGB.white
        if s.count >= 2 {
            // 最も広い区間の中間に追加
            var best = 0.0
            for i in 0..<s.count {
                let a = s[i].position
                let b = i + 1 < s.count ? s[i + 1].position : s[0].position + 1
                if b - a > best {
                    best = b - a
                    pos = (a + (b - a) / 2).truncatingRemainder(dividingBy: 1)
                    col = s[i].color.mix(i + 1 < s.count ? s[i + 1].color : s[0].color, 0.5)
                }
            }
        }
        gradient.stops.append(ColorStop(position: pos, color: col))
    }
}
