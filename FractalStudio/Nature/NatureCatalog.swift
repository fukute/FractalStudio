import Foundation
import CoreGraphics

struct ParamSpec: Identifiable, Decodable {
    let key: String
    let label: String
    let min: Double
    let max: Double
    let def: Double
    let int: Bool
    var id: String { key }
    var range: ClosedRange<Double> { min...max }
    var isInteger: Bool { int }
    var defaultValue: Double { def }
}

struct NatureEngineInfo: Decodable {
    let specs: [ParamSpec]
    let palette: [String]
}

struct NaturePreset: Identifiable, Decodable {
    let id: String
    let name: String
    let category: String
    let engine: String
    let mode: Int
    let values: [String: Double]
    let palette: [String]

    var paletteRGB: [RGB] {
        palette.map { s in
            let h = UInt32(s.trimmingCharacters(in: CharacterSet(charactersIn: "#")), radix: 16) ?? 0
            return RGB(hex: h)
        }
    }
}

private struct CatalogFile: Decodable {
    let common: [ParamSpec]
    let engines: [String: NatureEngineInfo]
    let categories: [String]
    let presets: [NaturePreset]
}

/// 自然物のプリセット一覧（NatureCatalog.json から読み込み）
enum NatureCatalog {
    private static let file: CatalogFile = {
        guard let url = Bundle.main.url(forResource: "NatureCatalog", withExtension: "json"),
              let data = try? Data(contentsOf: url),
              let f = try? JSONDecoder().decode(CatalogFile.self, from: data) else {
            return CatalogFile(common: [], engines: [:], categories: [], presets: [])
        }
        return f
    }()

    static var all: [NaturePreset] { file.presets }
    static var categories: [String] { file.categories }
    static var commonSpecs: [ParamSpec] { file.common }
    static let byID: [String: NaturePreset] = {
        var d: [String: NaturePreset] = [:]
        for p in file.presets { d[p.id] = p }
        return d
    }()

    static func specs(_ engine: String) -> [ParamSpec] { file.engines[engine]?.specs ?? [] }
    static func paletteLabels(_ engine: String) -> [String] { file.engines[engine]?.palette ?? [] }

    static func defaults(for p: NaturePreset) -> [String: Double] {
        var v: [String: Double] = [:]
        for s in specs(p.engine) + commonSpecs { v[s.key] = s.def }
        for (k, val) in p.values { v[k] = val }
        return v
    }
}

/// C コアの自然物レンダラ呼び出し
enum NatureRenderer {
    static func render(preset: NaturePreset, values: [String: Double], palette: [RGB],
                       width: Int, height: Int, token: CancelToken?) -> CGImage? {
        let hue = Float(values["hue"] ?? 0)
        let sat = Float(values["saturation"] ?? 1)
        let bri = Float(values["brightness"] ?? 1)
        let pal = palette.map { $0.adjusted(hueShift: hue, saturation: sat, brightness: bri) }
        var flat: [Float] = []
        for c in pal { flat += [c.r, c.g, c.b] }
        // 追加した色の数を C コアに伝える（元の色の役割は変えず、追加分は色の変化に使う）
        var values = values
        values["extraColors"] = Double(max(0, palette.count - preset.paletteRGB.count))
        let keys = Array(values.keys)
        let vals = keys.map { values[$0] ?? 0 }
        let cKeys = keys.map { strdup($0) }
        defer { cKeys.forEach { free($0) } }
        let keyPtrs: [UnsafePointer<CChar>?] = cKeys.map { UnsafePointer($0) }
        var out = [UInt32](repeating: 0xFF00_0000, count: width * height)
        let ok = keyPtrs.withUnsafeBufferPointer { kp in
            vals.withUnsafeBufferPointer { vp in
                flat.withUnsafeBufferPointer { pp in
                    out.withUnsafeMutableBufferPointer { op in
                        fc_nature_render(preset.engine, Int32(preset.mode), Int32(keys.count), kp.baseAddress, vp.baseAddress,
                                         Int32(pal.count), pp.baseAddress, Int32(width), Int32(height), op.baseAddress, token?.cPointer)
                    }
                }
            }
        }
        if ok == 0 { return nil }
        if let token, token.isCancelled { return nil }
        return makeCGImage(out, width, height)
    }
}
