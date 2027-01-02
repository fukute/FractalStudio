import Foundation
import CoreGraphics
import simd

enum FractalDimensionMode: String, CaseIterable, Identifiable, Codable {
    case plane = "平面 2D"
    case relief = "高低差 3D"
    case space = "立体 3D"
    case buddha = "ブッダブロ"
    var id: String { rawValue }
    /// 複素平面の表示範囲で操作するモード
    var is2DRegion: Bool { self != .space }
}

/// ブッダブロ（Buddhabrot）の設定
struct BuddhaSettings: Equatable, Codable {
    /// 3層（ネビュラブロ）か単層か
    var nebula: Bool = true
    var maxR: Int = 5000
    var maxG: Int = 500
    var maxB: Int = 50
    var minIter: Int = 20
    var maxIter: Int = 2000
    /// 発散しない軌道を描く（アンチブッダブロ）
    var anti: Bool = false
    /// 0 自動, 1 一様, 2 メトロポリス法
    var sampling: Int = 0
    /// 目標の標本数（百万）
    var targetMillions: Double = 60
    /// 解像度の倍率（大きいほど細かいが標本が多く必要）
    var resolution: Double = 1.0
    // ---- 見た目（再計算なしで変えられる）----
    var exposure: Double = 1.0
    var gamma: Double = 0.55
    var blackPoint: Double = 1.0
    var colorR: RGB = RGB(hex: 0xFF4019)
    var colorG: RGB = RGB(hex: 0x33E64D)
    var colorB: RGB = RGB(hex: 0x2659FF)
    var background: RGB = RGB(hex: 0x000000)
    /// 単層をグラデーションで塗る
    var useGradient: Bool = false
    /// 3層をグラデーションで塗る。前に保存したライブラリには無い項目なので、省けるようにしておく
    var layerGradient: Bool?
    /// いまの層の数で、グラデーションを使うか
    var gradientOn: Bool {
        get { nebula ? layerGradient ?? false : useGradient }
        set { if nebula { layerGradient = newValue } else { useGradient = newValue } }
    }
    /// 動画1コマあたりの標本数（百万）
    var animMillions: Double = 6

    /// 蓄積をやり直す必要がある設定が同じか
    func sameAccumulation(_ o: BuddhaSettings) -> Bool {
        nebula == o.nebula && maxR == o.maxR && maxG == o.maxG && maxB == o.maxB && minIter == o.minIter &&
        maxIter == o.maxIter && anti == o.anti && sampling == o.sampling && resolution == o.resolution
    }
}

enum BuddhaPreset: String, CaseIterable, Identifiable, Codable {
    case nebulabrot = "ネビュラブロ（3色・標準）"
    case classic = "ブッダブロ（単色）"
    case anti = "アンチブッダブロ"
    case fire = "炎の色（グラデーション）"
    var id: String { rawValue }

    func apply(_ s: inout BuddhaSettings) {
        var n = BuddhaSettings()
        n.targetMillions = s.targetMillions
        n.resolution = s.resolution
        switch self {
        case .nebulabrot: break
        case .classic:
            n.nebula = false; n.maxIter = 2000; n.minIter = 20
            n.colorR = RGB(hex: 0xFFFFFF)
        case .anti:
            n.nebula = false; n.anti = true; n.maxIter = 500; n.minIter = 0
            n.colorR = RGB(hex: 0xE8F0FF); n.gamma = 0.6
        case .fire:
            n.nebula = false; n.maxIter = 1000; n.minIter = 10; n.useGradient = true; n.gamma = 0.5
        }
        s = n
    }
}

/// 複素平面上の表示領域。中心は任意桁の10進文字列、scale = 横幅
struct Region2D: Equatable, Codable, Hashable {
    var cx: String
    var cy: String
    var scale: Double

    init(cx: String, cy: String, scale: Double) {
        self.cx = cx
        self.cy = cy
        self.scale = scale
    }
    init(_ x: Double, _ y: Double, _ scale: Double) {
        self.cx = String(x)
        self.cy = String(y)
        self.scale = scale
    }
    var cxDouble: Double { Double(cx) ?? 0 }
    var cyDouble: Double { Double(cy) ?? 0 }
    /// 中心座標の表示・計算に必要な桁数
    var digits: Int { max(24, Int(-log10(max(scale, 1e-300))) + 24) }
}

enum PrecisionMode: Int, CaseIterable, Identifiable, Codable {
    case auto = 0, double = 1, doubleDouble = 2, perturbation = 3
    var id: Int { rawValue }
    var name: String {
        switch self {
        case .auto: return "自動（拡大率に応じて切替）"
        case .double: return "倍精度（高速・約10¹³倍まで）"
        case .doubleDouble: return "4倍精度（約10²⁸倍まで）"
        case .perturbation: return "摂動法＋多倍長（約10³⁰⁰倍まで）"
        }
    }
    static func methodName(_ m: Int) -> String {
        switch m {
        case 1: return "倍精度"
        case 2: return "4倍精度"
        case 3: return "摂動法"
        default: return "-"
        }
    }
}

/// 数式で定義する2Dフラクタルの設定
struct Settings2D: Equatable, Codable {
    var formula: String = "z^2 + c"
    var z0: String = "0"
    var julia: Bool = false
    var cRe: Double = -0.8
    var cIm: Double = 0.156
    var convergence: Bool = false
    var bailout: Double = 1000
    var epsilon: Double = 1e-10
    var maxIter: Int = 500
    var autoIter: Bool = true
    var precision: PrecisionMode = .auto
    /// なめらかさ（1画素を n×n 点で計算して平均。ざらつきを抑える）
    var supersample: Int = 2
    /// 内部の点を周期で早く打ち切る（絵は変わらず数倍速い）
    var periodicity: Bool = true
    /// GPU（Metal）で摂動法を計算する。古い保存データにこの項目が無いため省略可
    var gpu: Bool? = nil
    /// GPU を使うか（未設定なら使う）
    var useGPU: Bool {
        get { gpu ?? true }
        set { gpu = newValue }
    }

    /// 拡大率に応じた実際の反復回数
    func effectiveIter(scale: Double, baseScale: Double) -> Int {
        guard autoIter else { return maxIter }
        let mag = max(1, baseScale / max(scale, 1e-300))
        let k = 1 + 0.45 * max(0, log10(mag))
        return min(2_000_000, Int(Double(maxIter) * k))
    }
}

struct FormulaPreset: Identifiable {
    let name: String
    let formula: String
    let z0: String
    let julia: Bool
    let c: (Double, Double)
    let convergence: Bool
    let bailout: Double
    let region: Region2D
    let maxIter: Int
    var id: String { name }

    static let all: [FormulaPreset] = [
        FormulaPreset(name: "マンデルブロ集合", formula: "z^2 + c", z0: "0", julia: false, c: (0, 0), convergence: false, bailout: 1000, region: Region2D(-0.6, 0, 3.6), maxIter: 500),
        FormulaPreset(name: "ジュリア集合", formula: "z^2 + c", z0: "0", julia: true, c: (-0.8, 0.156), convergence: false, bailout: 1000, region: Region2D(0, 0, 3.6), maxIter: 500),
        FormulaPreset(name: "バーニングシップ", formula: "fold(z)^2 + conj(c)", z0: "0", julia: false, c: (0, 0), convergence: false, bailout: 1000, region: Region2D(-0.45, 0.5, 3.6), maxIter: 500),
        FormulaPreset(name: "トリコーン（マンデルバー）", formula: "conj(z)^2 + c", z0: "0", julia: false, c: (0, 0), convergence: false, bailout: 1000, region: Region2D(-0.3, 0, 4), maxIter: 500),
        FormulaPreset(name: "マルチブロ 3次", formula: "z^3 + c", z0: "0", julia: false, c: (0, 0), convergence: false, bailout: 1000, region: Region2D(0, 0, 3.2), maxIter: 500),
        FormulaPreset(name: "マルチブロ 5次", formula: "z^5 + c", z0: "0", julia: false, c: (0, 0), convergence: false, bailout: 1000, region: Region2D(0, 0, 3.0), maxIter: 500),
        FormulaPreset(name: "ケルティック", formula: "fold(re(z^2)) + i*im(z^2) + c", z0: "0", julia: false, c: (0, 0), convergence: false, bailout: 1000, region: Region2D(-0.5, 0, 3.6), maxIter: 500),
        FormulaPreset(name: "フェニックス", formula: "z^2 + c - 0.5*zp", z0: "0", julia: true, c: (0.5667, 0), convergence: false, bailout: 1000, region: Region2D(0, 0, 3.2), maxIter: 500),
        FormulaPreset(name: "ニュートン法 (z³−1)", formula: "z - (z^3 - 1)/(3z^2)", z0: "0", julia: true, c: (0, 0), convergence: true, bailout: 1e10, region: Region2D(0, 0, 3.2), maxIter: 80),
        FormulaPreset(name: "ノヴァ", formula: "z - (z^3 - 1)/(3z^2) + c", z0: "1", julia: false, c: (0, 0), convergence: true, bailout: 1e10, region: Region2D(-0.4, 0, 3.0), maxIter: 120),
        FormulaPreset(name: "ロジスティック (λ)", formula: "c*z*(1 - z)", z0: "0.5", julia: false, c: (0, 0), convergence: false, bailout: 100, region: Region2D(1, 0, 6), maxIter: 400),
        FormulaPreset(name: "マグネット I", formula: "((z^2 + c - 1)/(2z + c - 2))^2", z0: "0", julia: false, c: (0, 0), convergence: false, bailout: 100, region: Region2D(1.5, 0, 6), maxIter: 300),
        FormulaPreset(name: "正弦フラクタル sin(z)·c", formula: "sin(z)*c", z0: "c", julia: false, c: (0, 0), convergence: false, bailout: 50, region: Region2D(0, 0, 8), maxIter: 200),
        FormulaPreset(name: "指数 exp(z)+c", formula: "exp(z) + c", z0: "0", julia: false, c: (0, 0), convergence: false, bailout: 50, region: Region2D(-1.5, 0, 6), maxIter: 200),
        FormulaPreset(name: "z² + c/z（ジュリア型）", formula: "z^2 + c/z", z0: "0", julia: true, c: (-0.06, 0), convergence: false, bailout: 100, region: Region2D(0, 0, 3.2), maxIter: 300),
    ]
}

enum ColorMapping: String, CaseIterable, Identifiable, Codable {
    case linear = "線形"
    case sqrt = "平方根"
    case log = "対数"
    var id: String { rawValue }
}

/// 着色方式（Ultra Fractal・Wikibooks・mrob.com 等で紹介されている代表的な手法）
enum ColorMethod: Int, CaseIterable, Identifiable, Codable {
    case smooth = 0, banded, histogram, distance, slope
    case pointTrap, stalks, ringTrap, gaussianTrap
    case stripe, tia, curvature, expSmooth
    case binary, fieldLines, orbitLength
    case stainedGlass, flowers, spheres
    var id: Int { rawValue }
    /// セルごとに模様を描く方式
    var isPattern: Bool { self == .stainedGlass || self == .flowers || self == .spheres }

    var name: String {
        switch self {
        case .smooth: return "平滑化反復回数（標準）"
        case .banded: return "反復回数の帯（等高線）"
        case .histogram: return "ヒストグラム均等化"
        case .distance: return "距離推定（境界線を強調）"
        case .slope: return "スロープ（陰影で立体感）"
        case .pointTrap: return "オービットトラップ：点"
        case .stalks: return "ピックオーバーの茎（十字トラップ）"
        case .ringTrap: return "オービットトラップ：円環"
        case .gaussianTrap: return "ガウス整数トラップ"
        case .stripe: return "ストライプ平均"
        case .tia: return "三角不等式平均 (TIA)"
        case .curvature: return "曲率平均"
        case .expSmooth: return "指数平滑化"
        case .binary: return "二値分解"
        case .fieldLines: return "外角（フィールドライン）"
        case .orbitLength: return "軌道の総移動距離"
        case .stainedGlass: return "模様：ステンドグラス（黒い縁取り）"
        case .flowers: return "模様：花"
        case .spheres: return "模様：球（ビーズ）"
        }
    }

    var help: String {
        switch self {
        case .smooth: return "脱出までの反復回数を連続値にして色を付けます。"
        case .banded: return "反復回数を整数のまま使い、等高線のような帯にします。"
        case .histogram: return "画面内の反復回数の分布を均等にして、色が偏らないようにします。"
        case .distance: return "境界までの距離を推定し、細い糸状の部分を浮かび上がらせます。"
        case .slope: return "反復回数を高さとみなして光を当て、浮き彫りのような陰影を付けます。"
        case .pointTrap: return "軌道がトラップの点にどれだけ近づいたかで色を付けます。内部も着色されます。"
        case .stalks: return "軌道が縦横の線に近づく度合い。茎や触手のような模様が出ます。"
        case .ringTrap: return "軌道と円との最短距離で着色します。"
        case .gaussianTrap: return "軌道と最も近い格子点（ガウス整数）との距離で着色します。"
        case .stripe: return "偏角の正弦の平均。流れるような縞模様（Härkönen, 2007）。脱出半径を大きく（1e4 以上）すると滑らかです。"
        case .tia: return "三角不等式平均（Kerry Mitchell）。炎のような模様が外側に広がります。"
        case .curvature: return "軌道の曲がり具合の平均（Damien M. Jones）。"
        case .expSmooth: return "exp(-|z|) の総和。発散・収束の両方の式で滑らかな色になります。"
        case .binary: return "脱出時の z の虚部の符号で色を分けます。外角の2進数の桁が見えます。"
        case .fieldLines: return "脱出時の z の偏角で着色し、電気力線のような放射状の線を描きます。"
        case .orbitLength: return "軌道が動いた距離の合計で着色します。内部も着色できます。"
        case .stainedGlass: return "反復回数の帯と脱出時の偏角でできるマス目を1枚ずつ別の色で塗り、黒い線で縁取ります。マス目が画素より細かい所は通常の色になります。"
        case .flowers: return "マス目の1つ1つに花を描きます。花は渦に沿って並び、境界に近づくほど小さくなります。"
        case .spheres: return "マス目の1つ1つに、光の当たった球を描きます。"
        }
    }

    /// C コアに渡す軌道統計の番号
    var orbitStat: Int32 {
        switch self {
        case .pointTrap: return 1
        case .stalks: return 2
        case .ringTrap: return 3
        case .gaussianTrap: return 4
        case .stripe: return 5
        case .tia: return 6
        case .curvature: return 7
        case .expSmooth: return 8
        case .binary: return 9
        case .fieldLines, .stainedGlass, .flowers, .spheres: return 10
        case .orbitLength: return 11
        default: return 0
        }
    }
    var usesTrap: Bool { self == .pointTrap || self == .stalks || self == .ringTrap }
    /// 内部（集合の中）も同じ方式で塗れるもの
    var canColorInterior: Bool {
        switch self {
        case .pointTrap, .stalks, .ringTrap, .gaussianTrap, .expSmooth, .orbitLength, .stripe, .tia, .curvature: return true
        default: return false
        }
    }
}

struct ColorSettings: Equatable, Codable {
    var density: Double = 0.6
    var offset: Double = 0.0
    var mapping: ColorMapping = .log
    /// 陰影起伏（ヒルシェード）の強さ。色の階調を高さとみなして斜めから光を当てる
    var hillshade: Double = 0.6
    /// 等高線の本数（色1周あたり、0 = なし）
    var contours: Int = 0
    // ---- 仕上げ（画像全体にかける調整）----
    /// 明るさ（-1〜1）
    var exposure: Double = 0
    /// コントラスト（-1〜1）
    var contrast: Double = 0
    /// 彩度（-1〜1）
    var saturation: Double = 0
    /// ガンマ（1 でそのまま。小さいほど明るい側が伸びる）
    var gamma: Double = 1
    /// 階調の段差（バンディング）を散らす
    var dither: Bool = true
    /// 光沢の強さ（陰影起伏と一緒に効く）
    var specular: Double = 0.35
    /// 光沢の鋭さ（大きいほど小さく鋭い）
    var shininess: Double = 30
    /// 等高線の濃さ（0=見えない、1=真っ黒）
    var contourStrength: Double = 0.5
    /// ざらつきの抑制（色の変化が画素より細かい所をなめらかにする）
    var grain: Double = 0.7
    var interior: RGB = .black
    var method: ColorMethod = .smooth
    var trapX: Double = 0
    var trapY: Double = 0
    var trapRadius: Double = 0.5
    var stripeDensity: Double = 5
    /// 模様の細かさ（偏角方向の分割数）
    var patternCells: Int = 1
    var petals: Int = 6
    /// 縁取りの線の太さ
    var patternLine: Double = 1.0
    /// 花・球の大きさ（マス目に対する割合）
    var patternSize: Double = 0.9
    var interiorByMethod: Bool = true
    var slopeStrength: Double = 1.0
    var slopeAngle: Double = 135

    /// 反復計算をやり直す必要がある設定（軌道統計に関係するもの）
    var orbitKey: [Double] {
        let m = method
        var k: [Double] = [Double(m.orbitStat)]
        if m.usesTrap { k += [trapX, trapY, trapRadius] }
        if m == .stripe { k.append(stripeDensity) }
        return k
    }
}

// MARK: - 高低差（2D→3D）

enum HeightMapping: String, CaseIterable, Identifiable, Codable {
    case linear = "線形"
    case log = "対数"
    case sqrt = "平方根"
    case saturate = "飽和（なだらか）"
    case potential = "ポテンシャル（Map 44 風）"
    case distance = "距離推定（境界が崖になる）"
    var id: String { rawValue }
}

/// 高低差のおすすめ設定
enum ReliefStyle: String, CaseIterable, Identifiable, Codable {
    case map44 = "Map 44 風（銀と赤・光沢）"
    case mountain = "山岳地形"
    case gentle = "なだらかな丘（尖りを抑える）"
    case towers = "高層ビル群（柱状）"
    case night = "夜景（標準）"
    var id: String { rawValue }
}

struct ReliefSettings: Equatable, Codable {
    var heightScale: Double = 0.08
    var mapping: HeightMapping = .potential
    var steepness: Double = 2.2
    var invert: Bool = false
    var interior: Double = 1.0
    var smoothing: Int = 0
    /// 尖りの抑制（中央値フィルタ）0..1
    var despike: Double = 0
    /// 傾斜の上限（0 = 制限なし）。小さいほど急な針が低くなる
    var maxSlope: Double = 2
    /// 頂上を丸める 0..1
    var topRound: Double = 0
    /// 陰影のやわらかさ 0..1（法線を広い範囲から求める）
    var shadeSoftness: Double = 0
    /// メッシュ（ワイヤーフレーム）の線の本数（横方向、0 = なし）
    var wireframe: Int = 0
    var columns: Bool = false
    var columnSize: Int = 4
    var terraces: Int = 0
    /// 地形グリッドの細かさ（画面の画素数に対する倍率）
    var detail: Double = 1.0
    var heightTint: Double = 0
    var lightAzimuth: Double = 135
    var lightElevation: Double = 38
    var shadows: Bool = true
    var ao: Double = 0.7
    var specular: Double = 0.5
    var shininess: Double = 40
    var fog: Double = 0.08
    var water: Bool = false
    var waterLevel: Double = 0.1
    var supersample: Bool = true
    var bgTop: RGB = RGB(hex: 0x1C2436)
    var bgBottom: RGB = RGB(hex: 0x05070C)
    var columnGap: Double = 0.35
    /// beta1 の描き方（近づいても細かくしない）。
    /// 前に保存したライブラリには無い項目なので、省けるようにしておく（省けないとライブラリ全体が読めなくなる）
    var classic: Bool?
    var isClassic: Bool { classic == true }

    /// ひとつ前の版の描き方で描く（Prev.Ver ボタンで見比べるためのもの。ライブラリには保存しない）。
    /// 描き方を変えたときは、これがオンのときに前の版と同じになるように、分かれ目を入れ替える。
    /// いまは iOS ビルド 6：奥の細い突起の高さを抑えていない（ReliefRenderer の capThinPeaks）
    var previous: Bool?
    var isPrevious: Bool {
        get { previous == true }
        set { previous = newValue ? true : nil }
    }

    /// まわりも描いて画面いっぱいにする（省いてあればオン）
    var extend: Bool?
    var fillsView: Bool {
        get { extend != false }
        set { extend = newValue ? nil : false }
    }

    /// 環境光（日の当たらない面を照らす）と、明るさ（1 でそのまま。暗い所ほど強く持ち上げる）。
    /// 前に保存したライブラリには無い項目で、そのときは保存したときの明るさのままにする
    var fill: Double? = 0.6
    var brightness: Double? = 1.5
    var fillLight: Double {
        get { fill ?? 0 }
        set { fill = newValue }
    }
    var brightnessGain: Double {
        get { brightness ?? 1 }
        set { brightness = newValue }
    }

    /// beta1 の描き方に切り替える・戻す。初期値のままの項目は、その版の初期値に合わせる
    mutating func setClassic(_ on: Bool) {
        guard on != isClassic else { return }
        classic = on ? true : nil
        let keys: [WritableKeyPath<ReliefSettings, Double>] = [\.heightScale, \.maxSlope, \.detail, \.fillLight, \.brightnessGain, \.specular]
        let now: [Double] = [0.08, 2, 1, 0.6, 1.5, 0.5], beta1: [Double] = [0.35, 0, 2, 0, 1, 0.35]
        func same(_ a: Double, _ b: Double) -> Bool { abs(a - b) < 1e-9 }
        if on {
            var memo: [Double] = []
            for (i, k) in keys.enumerated() {
                memo.append(self[keyPath: k])
                if same(self[keyPath: k], now[i]) { self[keyPath: k] = beta1[i] }
                memo.append(self[keyPath: k])
            }
            beforeClassic = memo
            return
        }
        for (i, k) in keys.enumerated() {
            if let m = beforeClassic, m.count == 12 {       // 切り替えたあとに変えていない項目は、元の値に戻す
                if same(self[keyPath: k], m[i * 2 + 1]) { self[keyPath: k] = m[i * 2] }
            } else if same(self[keyPath: k], beta1[i]) {
                self[keyPath: k] = now[i]
            }
        }
        beforeClassic = nil
    }
    /// beta1 に切り替える前の値と、切り替えた直後の値（戻すとき用）
    var beforeClassic: [Double]?

    /// 見えている所だけを細かく計算し直すか。柱・格子線は 1 マスの大きさに意味があるので、細かくしない
    var refines: Bool { !isClassic && !columns && wireframe <= 0 }
}

// MARK: - 3D

enum Fractal3DType: Int, CaseIterable, Identifiable, Codable {
    case mandelbulb = 0, quaternionJulia, mandelbox, menger, sierpinski, mandelbrotRelief, juliaRelief
    var id: Int { rawValue }
    /// レリーフは「高低差 (2D→3D)」モードに移ったので一覧からは除く
    static var allCases: [Fractal3DType] { [.mandelbulb, .quaternionJulia, .mandelbox, .menger, .sierpinski] }

    var name: String {
        switch self {
        case .mandelbulb: return "マンデルバルブ（3Dマンデルブロ）"
        case .quaternionJulia: return "四元数ジュリア集合（3Dジュリア）"
        case .mandelbox: return "マンデルボックス"
        case .menger: return "メンガーのスポンジ"
        case .sierpinski: return "シェルピンスキー四面体"
        case .mandelbrotRelief: return "マンデルブロ・レリーフ（地形化）"
        case .juliaRelief: return "ジュリア・レリーフ（地形化）"
        }
    }

    var isRelief: Bool { self == .mandelbrotRelief || self == .juliaRelief }

    var defaultIter: Int {
        switch self {
        case .mandelbulb: return 10
        case .quaternionJulia: return 12
        case .mandelbox: return 14
        case .menger: return 6
        case .sierpinski: return 14
        case .mandelbrotRelief, .juliaRelief: return 150
        }
    }

    var defaultCamera: Camera3D {
        switch self {
        case .mandelbulb: return Camera3D(tx: 0, ty: 0, tz: 0, distance: 2.8, yaw: 0.6, pitch: 0.35, fov: 40)
        case .quaternionJulia: return Camera3D(tx: 0, ty: 0, tz: 0, distance: 3.2, yaw: 0.5, pitch: 0.3, fov: 40)
        case .mandelbox: return Camera3D(tx: 0, ty: 0, tz: 0, distance: 7, yaw: 0.6, pitch: 0.4, fov: 45)
        case .menger: return Camera3D(tx: 0, ty: 0, tz: 0, distance: 3.6, yaw: 0.7, pitch: 0.45, fov: 40)
        case .sierpinski: return Camera3D(tx: 0, ty: 0, tz: 0, distance: 3.8, yaw: 0.3, pitch: 0.35, fov: 40)
        case .mandelbrotRelief: return Camera3D(tx: -0.6, ty: 0, tz: 0, distance: 3.0, yaw: 0.0, pitch: 0.7, fov: 45)
        case .juliaRelief: return Camera3D(tx: 0, ty: 0, tz: 0, distance: 2.8, yaw: 0.3, pitch: 0.75, fov: 45)
        }
    }
}

/// 注視点を中心に回るオービットカメラ
struct Camera3D: Equatable, Codable, Hashable {
    var tx: Double
    var ty: Double
    var tz: Double
    var distance: Double
    var yaw: Double
    var pitch: Double
    var fov: Double

    var target: SIMD3<Double> {
        get { SIMD3(tx, ty, tz) }
        set { tx = newValue.x; ty = newValue.y; tz = newValue.z }
    }

    var position: SIMD3<Double> {
        let cp = cos(pitch), sp = sin(pitch)
        let off = SIMD3<Double>(cp * sin(yaw), sp, cp * cos(yaw)) * distance
        return target + off
    }

    func basis() -> (pos: SIMD3<Double>, fwd: SIMD3<Double>, right: SIMD3<Double>, up: SIMD3<Double>) {
        let pos = position
        let fwd = simd_normalize(target - pos)
        var right = simd_cross(fwd, SIMD3<Double>(0, 1, 0))
        if simd_length(right) < 1e-9 { right = SIMD3<Double>(1, 0, 0) }
        right = simd_normalize(right)
        let up = simd_cross(right, fwd)
        return (pos, fwd, right, up)
    }

    /// 正規化画面座標（左上0,0〜右下1,1）のレイ方向
    func rayDirection(u: Double, v: Double, aspect: Double) -> SIMD3<Double> {
        let b = basis()
        let th = tan(fov * .pi / 360)
        let d = b.fwd + (2 * u - 1) * aspect * th * b.right + (1 - 2 * v) * th * b.up
        return simd_normalize(d)
    }
}

struct Settings3D: Equatable, Codable {
    var type: Fractal3DType = .mandelbulb
    var power: Double = 8
    var boxScale: Double = -1.5
    var qx: Double = -0.2
    var qy: Double = 0.6
    var qz: Double = 0.2
    var qw: Double = 0.2
    var reliefRe: Double = -0.8
    var reliefIm: Double = 0.156
    var heightScale: Double = 0.25
    var maxIter: Int = 10
    var maxSteps: Int = 220
    var detail: Double = 2.0
    var colorDensity: Double = 2.0
    var colorOffset: Double = 0.0
    var lightAzimuth: Double = 40
    var lightElevation: Double = 40
    var lightFollowsCamera: Bool = true
    var specular: Double = 0.6
    var ao: Double = 0.8
    var shadows: Bool = true
    var fog: Double = 0.15
    var antialias: Int = 1
    var bgTop: RGB = RGB(hex: 0x2A3550)
    var bgBottom: RGB = RGB(hex: 0x06080E)

    var boundRadius: Double {
        switch type {
        case .mandelbulb: return 1.35
        case .quaternionJulia: return 2.0
        case .mandelbox:
            let s = abs(boxScale)
            if s <= 1.05 { return 12 }
            return min(14, max(2.5, 2 * (s + 1) / (s - 1)))
        case .menger: return 1.8
        case .sierpinski: return 1.9
        case .mandelbrotRelief, .juliaRelief: return 100
        }
    }
}

/// Metal シェーダと同一レイアウト（全て16バイト境界）
struct Params3D {
    var camPos = SIMD4<Float>(repeating: 0)
    var camFwd = SIMD4<Float>(repeating: 0)
    var camRight = SIMD4<Float>(repeating: 0)
    var camUp = SIMD4<Float>(repeating: 0)      // w = tan(fov/2)
    var juliaC = SIMD4<Float>(repeating: 0)
    var lightDir = SIMD4<Float>(repeating: 0)   // w = specular
    var bgTop = SIMD4<Float>(repeating: 0)
    var bgBottom = SIMD4<Float>(repeating: 0)
    var misc = SIMD4<Float>(repeating: 0)       // power, boxScale, heightScale, colorDensity
    var misc2 = SIMD4<Float>(repeating: 0)      // colorOffset, ao, shadows, fog
    var misc3 = SIMD4<Float>(repeating: 0)      // detail, maxDist, boundRadius, camDistance
    var ip = SIMD4<Int32>(repeating: 0)         // type, maxIter, maxSteps, width
    var ip2 = SIMD4<Int32>(repeating: 0)        // height, aa, yOffset, gradientCount
    var ip3 = SIMD4<Int32>(repeating: 0)        // rowsInStrip
}

struct AnimationSettings: Equatable, Codable {
    var duration: Double = 12
    var fps: Int = 30
    var width: Int = 1280
    var height: Int = 720
    var constantSpeed: Bool = true
    var easing: Bool = false
    var colorCycle: Double = 0
    var antialias3D: Int = 1
    var quickZoomExponent: Double = 6
    /// 動画の進み方（イン／アウト／往復／2本）
    var direction: ZoomDirection = .inward
    /// 緩急の強さ（0 で一定の速さ、大きいほど速度が波打つ）
    var dynamics: Double = 0.45
    /// 緩急の波の回数
    var pulses: Int = 3
    /// 下書き画質（縦横半分・1画素1点）で速く書き出す
    var draft: Bool = false
    /// 書き出し中にコマを画面に出す
    var showPreview: Bool = true
    /// 画質（ビットレートの倍率）。細かい模様がつぶれるときは上げる
    var quality: Double = 1
    /// H.265（HEVC）で書き出す
    var hevc: Bool = false
    /// 1コマを何枚の時刻で描いて平均するか（モーションブラー。1 で無し）
    var motionBlur: Int = 1
}

enum ExportSize: String, CaseIterable, Identifiable, Codable {
    case view = "表示サイズ"
    case hd = "1280×720"
    case fhd = "1920×1080"
    case qhd = "2560×1440"
    case uhd = "3840×2160"
    case square = "2048×2048"
    case square4k = "4096×4096"
    var id: String { rawValue }

    func size(view: CGSize) -> (Int, Int) {
        switch self {
        case .view: return (max(16, Int(view.width)), max(16, Int(view.height)))
        case .hd: return (1280, 720)
        case .fhd: return (1920, 1080)
        case .qhd: return (2560, 1440)
        case .uhd: return (3840, 2160)
        case .square: return (2048, 2048)
        case .square4k: return (4096, 4096)
        }
    }
}
